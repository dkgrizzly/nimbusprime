/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus — Clean-Room 80-bit IEEE-754 Intel 8087 Coprocessor Engine
 * Executes ESC (0xD8..0xDF) instructions intercepted by Next186_CPU on Hazard3 RV32IC.
 * Pure integer 80-bit extended-precision arithmetic (no libgcc soft-float dependency).
 * Every write back to Nimbus DDR2 RAM invalidates touched L1 cache dwords via NMB_MMU_INV. */

#include "regs.h"

/* Freestanding memcpy for GCC struct copies */
void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0u; i < n; ++i) d[i] = s[i];
    return dst;
}

/* Floating-point class */
enum { FCLS_ZERO = 0, FCLS_NORM = 1, FCLS_INF = 2, FCLS_NAN = 3 };

typedef struct {
    uint64_t sig;   /* Explicit integer bit at bit 63 for FCLS_NORM */
    int32_t  exp;   /* Unbiased exponent (-16382..+16383 for normals) */
    uint8_t  sign;  /* 0 = positive, 1 = negative */
    uint8_t  cls;   /* FCLS_* */
} f80_t;

/* 8087 Register File & State */
static f80_t    g_st[8];
static uint8_t  g_top;
static uint16_t g_cw;
static uint16_t g_sw;
static uint16_t g_tw;
static uint32_t g_last_ip;   /* 20-bit linear CS:IP of last FP instruction */
static uint32_t g_last_dp;   /* 20-bit linear operand address */
static uint16_t g_last_op;   /* 11-bit opcode {op[2:0], modrm[7:0]} */

/* Exact 80-bit constants (explicit bit 63 set) */
static const f80_t K_ZERO  = { 0x0000000000000000ULL, 0,  0, FCLS_ZERO };
static const f80_t K_ONE   = { 0x8000000000000000ULL, 0,  0, FCLS_NORM };
static const f80_t K_TWO   = { 0x8000000000000000ULL, 1,  0, FCLS_NORM };
static const f80_t K_PI    = { 0xC90FDAA22168C235ULL, 1,  0, FCLS_NORM };
static const f80_t K_PI2   = { 0xC90FDAA22168C235ULL, 0,  0, FCLS_NORM };
static const f80_t K_PI4   = { 0xC90FDAA22168C235ULL, -1, 0, FCLS_NORM };
static const f80_t K_L2T   = { 0xD49A784BCD1B8AFEULL, 1,  0, FCLS_NORM }; /* log2(10) */
static const f80_t K_L2E   = { 0xB8AA3B295C17F0BCULL, 0,  0, FCLS_NORM }; /* log2(e)  */
static const f80_t K_LG2   = { 0x9A209A84FBCFF799ULL, -2, 0, FCLS_NORM }; /* log10(2) */
static const f80_t K_LN2   = { 0xB17217F7D1CF79ACULL, -1, 0, FCLS_NORM }; /* ln(2)    */
static const f80_t K_SQRT2 = { 0xB504F333F9DE6484ULL, 0,  0, FCLS_NORM }; /* sqrt(2)  */
static const f80_t K_TANPI8= { 0xD413CCCFE7799211ULL, -2, 0, FCLS_NORM }; /* sqrt(2)-1 */
static const f80_t K_QNAN  = { 0xC000000000000000ULL, 16384, 1, FCLS_NAN };

/* Status Word condition code helpers */
#define SW_IE  (1u << 0)
#define SW_ZE  (1u << 2)
#define SW_OE  (1u << 3)
#define SW_UE  (1u << 4)
#define SW_PE  (1u << 5)
#define SW_SF  (1u << 6)
#define SW_C0  (1u << 8)
#define SW_C1  (1u << 9)
#define SW_C2  (1u << 10)
#define SW_C3  (1u << 14)

static void set_cc(uint32_t c3, uint32_t c2, uint32_t c1, uint32_t c0)
{
    g_sw &= (uint16_t)~(SW_C3 | SW_C2 | SW_C1 | SW_C0);
    if (c3) g_sw |= SW_C3;
    if (c2) g_sw |= SW_C2;
    if (c1) g_sw |= SW_C1;
    if (c0) g_sw |= SW_C0;
}

static void sync_sw_top(void)
{
    g_sw = (uint16_t)((g_sw & ~0x3800u) | ((uint16_t)(g_top & 7u) << 11));
}

static uint8_t st_phys(uint8_t i) { return (uint8_t)((g_top + i) & 7u); }

static void update_tag(uint8_t p)
{
    uint16_t tag = 0u; /* Valid */
    if (g_st[p].cls == FCLS_ZERO) tag = 1u;
    else if (g_st[p].cls == FCLS_INF || g_st[p].cls == FCLS_NAN) tag = 2u;
    g_tw = (uint16_t)((g_tw & ~(3u << (p * 2u))) | (tag << (p * 2u)));
}

static void set_tag_empty(uint8_t p)
{
    g_tw |= (uint16_t)(3u << (p * 2u));
}

static void fpu_push(f80_t v)
{
    g_top = (uint8_t)((g_top - 1u) & 7u);
    g_st[g_top] = v;
    update_tag(g_top);
    sync_sw_top();
}

static f80_t fpu_pop(void)
{
    f80_t v = g_st[g_top];
    set_tag_empty(g_top);
    g_top = (uint8_t)((g_top + 1u) & 7u);
    sync_sw_top();
    return v;
}

/* Port $0080 translation matching rtl/nimbus/nimbus_mmu_mem.v */
static uint32_t nmb_phys_addr(uint32_t lin20, uint8_t mcu80, uint8_t *is_rom)
{
    lin20 &= 0xFFFFFu;
    if (lin20 >= 0xF0000u) {
        if (is_rom) *is_rom = 1u;
        return lin20 - 0xF0000u;
    }
    if (is_rom) *is_rom = 0u;
    switch (mcu80 & 0x1Fu) {
        case 0x07u:
            if (lin20 < 0x20000u) return lin20;
            if (lin20 < 0x40000u) return 0x080000u + (lin20 - 0x20000u);
            return 0xFFFFFFFFu;
        case 0x0Fu:
            return lin20 ^ 0x80000u;
        case 0x17u:
            if (lin20 < 0x80000u) return 0x080000u + lin20;
            return g_pn.ram_1536k ? (0x100000u + (lin20 - 0x80000u)) : 0xFFFFFFFFu;
        default:
            return lin20;
    }
}

static uint8_t read_nmb_byte(uint32_t lin20, uint8_t mcu80)
{
    uint8_t is_rom = 0u;
    uint32_t phys = nmb_phys_addr(lin20, mcu80, &is_rom);
    if (phys == 0xFFFFFFFFu) return 0xFFu;
#ifdef TARGET_G1
    uint32_t addr = (is_rom ? NMB_BIOS_DDR : DDR2_NIMBUS_RAM) + phys;
#else
    uint32_t addr = (is_rom ? NMB_ROM_BASE : DDR2_NIMBUS_RAM) + phys;
#endif
    uint32_t w = REG32(addr & ~3u);
    return (uint8_t)((w >> ((addr & 3u) << 3)) & 0xFFu);
}

static void write_nmb_byte_raw(uint32_t lin20, uint8_t mcu80, uint8_t val)
{
    uint8_t is_rom = 0u;
    uint32_t phys = nmb_phys_addr(lin20, mcu80, &is_rom);
    if (is_rom || phys == 0xFFFFFFFFu) return;
    uint32_t addr = DDR2_NIMBUS_RAM + phys;
    uint32_t w = REG32(addr & ~3u);
    uint32_t sh = (addr & 3u) << 3;
    w = (w & ~(0xFFu << sh)) | ((uint32_t)val << sh);
    REG32(addr & ~3u) = w;
}

static void fpu_mem_read(uint32_t lin20, uint8_t mcu80, uint8_t *dst, uint32_t len)
{
    for (uint32_t i = 0u; i < len; ++i)
        dst[i] = read_nmb_byte(lin20 + i, mcu80);
}

static void fpu_mem_write(uint32_t lin20, uint8_t mcu80, const uint8_t *src, uint32_t len)
{
    uint32_t last_idx = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < len; ++i) {
        uint32_t a = (lin20 + i) & 0xFFFFFu;
        write_nmb_byte_raw(a, mcu80, src[i]);
        uint8_t is_rom = 0u;
        uint32_t phys = nmb_phys_addr(a, mcu80, &is_rom);
        if (!is_rom && phys != 0xFFFFFFFFu) {
            uint32_t idx = (phys >> 2) & 0xFFFu;
            if (idx != last_idx) {
                /* Invalidate touched 32-bit dword in nimbus_mmu_mem L1 cache */
                NMB_MMU_INV = idx;
                last_idx = idx;
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * 64x64 -> 128-bit unsigned multiply & 128/64 -> 64-bit unsigned divide
 * ------------------------------------------------------------------------- */
static void u64_mul(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
    uint32_t a0 = (uint32_t)a, a1 = (uint32_t)(a >> 32);
    uint32_t b0 = (uint32_t)b, b1 = (uint32_t)(b >> 32);
    uint64_t p00 = (uint64_t)a0 * b0;
    uint64_t p01 = (uint64_t)a0 * b1;
    uint64_t p10 = (uint64_t)a1 * b0;
    uint64_t p11 = (uint64_t)a1 * b1;
    uint64_t mid = (p00 >> 32) + (uint32_t)p01 + (uint32_t)p10;
    *lo = (p00 & 0xFFFFFFFFULL) | (mid << 32);
    *hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

/* Compute (num_hi:0) / den (assumes num_hi < den, den bit 63 set) -> 64-bit quotient + sticky */
static uint64_t u64_div_frac(uint64_t num, uint64_t den, uint64_t *rem_out)
{
    uint64_t q = 0u;
    uint64_t r = num;
    for (int i = 63; i >= 0; --i) {
        uint64_t carry = r >> 63;
        r <<= 1;
        if (carry || r >= den) {
            r -= den;
            q |= (1ULL << i);
        }
    }
    if (rem_out) *rem_out = r;
    return q;
}

static uint8_t clz64(uint64_t v)
{
    uint8_t n = 0u;
    if (v == 0u) return 64u;
    if ((v >> 32) == 0u) { n += 32u; v <<= 32; }
    if ((v >> 48) == 0u) { n += 16u; v <<= 16; }
    if ((v >> 56) == 0u) { n += 8u;  v <<= 8;  }
    if ((v >> 60) == 0u) { n += 4u;  v <<= 4;  }
    if ((v >> 62) == 0u) { n += 2u;  v <<= 2;  }
    if ((v >> 63) == 0u) { n += 1u; }
    return n;
}

static f80_t f80_norm(uint8_t sign, int32_t exp, uint64_t sig)
{
    f80_t r;
    if (sig == 0u) {
        r = K_ZERO; r.sign = sign;
        return r;
    }
    uint8_t lz = clz64(sig);
    sig <<= lz;
    exp -= lz;
    if (exp > 16383) {
        r.sig = 0x8000000000000000ULL; r.exp = 16384; r.sign = sign; r.cls = FCLS_INF;
        g_sw |= SW_OE;
        return r;
    }
    if (exp < -16382) {
        r = K_ZERO; r.sign = sign;
        g_sw |= SW_UE;
        return r;
    }
    r.sig = sig; r.exp = exp; r.sign = sign; r.cls = FCLS_NORM;
    return r;
}

/* -------------------------------------------------------------------------
 * Core Arithmetic (Add, Sub, Mul, Div, Sqrt, Cmp, RndInt, FPREM, FSCALE)
 * ------------------------------------------------------------------------- */
static f80_t f80_add(f80_t a, f80_t b)
{
    if (a.cls == FCLS_NAN) return a;
    if (b.cls == FCLS_NAN) return b;
    if (a.cls == FCLS_INF) {
        if (b.cls == FCLS_INF && a.sign != b.sign) { g_sw |= SW_IE; return K_QNAN; }
        return a;
    }
    if (b.cls == FCLS_INF) return b;
    if (a.cls == FCLS_ZERO) return b;
    if (b.cls == FCLS_ZERO) return a;

    /* Ensure |a| >= |b| */
    if (a.exp < b.exp || (a.exp == b.exp && a.sig < b.sig)) {
        f80_t t = a; a = b; b = t;
    }
    int32_t diff = a.exp - b.exp;
    uint64_t bsig = (diff >= 64) ? 0u : (b.sig >> diff);
    uint64_t guard = (diff > 0 && diff <= 64) ? (b.sig << (64 - diff)) : 0u;

    if (a.sign == b.sign) {
        uint64_t sum = a.sig + bsig;
        uint8_t carry = (sum < a.sig) ? 1u : 0u;
        if (carry) {
            uint64_t lsb = sum & 1u;
            sum = (sum >> 1) | (1ULL << 63);
            a.exp++;
            if (lsb && (guard != 0u || (sum & 1u))) sum++;
        } else if (guard >= (1ULL << 63)) {
            if (guard > (1ULL << 63) || (sum & 1u)) {
                sum++;
                if (sum == 0u) { sum = 1ULL << 63; a.exp++; }
            }
        }
        return f80_norm(a.sign, a.exp, sum);
    } else {
        uint64_t d = a.sig - bsig;
        if (guard != 0u) {
            d--;
            if (guard < (1ULL << 63)) d++;
        }
        return f80_norm(a.sign, a.exp, d);
    }
}

static f80_t f80_sub(f80_t a, f80_t b)
{
    if (b.cls != FCLS_NAN) b.sign ^= 1u;
    return f80_add(a, b);
}

static f80_t f80_mul(f80_t a, f80_t b)
{
    uint8_t s = a.sign ^ b.sign;
    if (a.cls == FCLS_NAN || b.cls == FCLS_NAN) return K_QNAN;
    if ((a.cls == FCLS_INF && b.cls == FCLS_ZERO) || (a.cls == FCLS_ZERO && b.cls == FCLS_INF)) {
        g_sw |= SW_IE; return K_QNAN;
    }
    if (a.cls == FCLS_INF || b.cls == FCLS_INF) {
        f80_t r = { 0x8000000000000000ULL, 16384, s, FCLS_INF }; return r;
    }
    if (a.cls == FCLS_ZERO || b.cls == FCLS_ZERO) {
        f80_t r = K_ZERO; r.sign = s; return r;
    }
    uint64_t hi, lo;
    u64_mul(a.sig, b.sig, &hi, &lo);
    int32_t exp = a.exp + b.exp + 1;
    if ((hi & (1ULL << 63)) == 0u) {
        hi = (hi << 1) | (lo >> 63);
        lo <<= 1;
        exp--;
    }
    if (lo > (1ULL << 63) || (lo == (1ULL << 63) && (hi & 1u))) {
        hi++;
        if (hi == 0u) { hi = 1ULL << 63; exp++; }
    }
    return f80_norm(s, exp, hi);
}

static f80_t f80_div(f80_t a, f80_t b)
{
    uint8_t s = a.sign ^ b.sign;
    if (a.cls == FCLS_NAN || b.cls == FCLS_NAN) return K_QNAN;
    if ((a.cls == FCLS_ZERO && b.cls == FCLS_ZERO) || (a.cls == FCLS_INF && b.cls == FCLS_INF)) {
        g_sw |= SW_IE; return K_QNAN;
    }
    if (b.cls == FCLS_ZERO) {
        g_sw |= SW_ZE;
        f80_t r = { 0x8000000000000000ULL, 16384, s, FCLS_INF }; return r;
    }
    if (a.cls == FCLS_ZERO || b.cls == FCLS_INF) {
        f80_t r = K_ZERO; r.sign = s; return r;
    }
    if (a.cls == FCLS_INF) {
        f80_t r = { 0x8000000000000000ULL, 16384, s, FCLS_INF }; return r;
    }
    uint64_t num = a.sig;
    uint64_t den = b.sig;
    int32_t exp = a.exp - b.exp;
    uint64_t q, rem;
    if (num >= den) {
        num -= den;
        q = (1ULL << 63) | (u64_div_frac(num, den, &rem) >> 1);
    } else {
        exp--;
        q = u64_div_frac(num, den, &rem);
    }
    return f80_norm(s, exp, q);
}

static f80_t f80_sqrt(f80_t a)
{
    if (a.cls == FCLS_NAN) return a;
    if (a.cls == FCLS_ZERO) return a;
    if (a.sign) { g_sw |= SW_IE; return K_QNAN; }
    if (a.cls == FCLS_INF) return a;

    /* Initial guess: 2^(exp/2), then 5 Newton-Raphson iterations x = 0.5*(x + a/x) */
    f80_t x = { a.sig, a.exp >> 1, 0, FCLS_NORM };
    for (int i = 0; i < 6; ++i) {
        f80_t q = f80_div(a, x);
        x = f80_add(x, q);
        x.exp -= 1;
    }
    return x;
}

static void f80_cmp(f80_t a, f80_t b)
{
    if (a.cls == FCLS_NAN || b.cls == FCLS_NAN) { set_cc(1u, 1u, 0u, 1u); return; }
    if (a.cls == FCLS_ZERO && b.cls == FCLS_ZERO) { set_cc(1u, 0u, 0u, 0u); return; }
    if (a.sign != b.sign) {
        set_cc(0u, 0u, 0u, a.sign ? 1u : 0u);
        return;
    }
    int mag = 0;
    if (a.cls == FCLS_INF && b.cls == FCLS_INF) mag = 0;
    else if (a.cls == FCLS_INF) mag = 1;
    else if (b.cls == FCLS_INF) mag = -1;
    else if (a.cls == FCLS_ZERO) mag = -1;
    else if (b.cls == FCLS_ZERO) mag = 1;
    else if (a.exp != b.exp) mag = (a.exp > b.exp) ? 1 : -1;
    else if (a.sig != b.sig) mag = (a.sig > b.sig) ? 1 : -1;

    if (mag == 0) set_cc(1u, 0u, 0u, 0u);
    else if ((mag > 0 && !a.sign) || (mag < 0 && a.sign)) set_cc(0u, 0u, 0u, 0u); /* a > b */
    else set_cc(0u, 0u, 0u, 1u); /* a < b */
}

static f80_t f80_rndint(f80_t a)
{
    if (a.cls != FCLS_NORM) return a;
    if (a.exp >= 63) return a;
    uint32_t rc = (g_cw >> 10) & 3u;
    if (a.exp < 0) {
        int up = 0;
        if (rc == 0u) up = (a.exp == -1 && a.sig > (1ULL << 63));
        else if (rc == 1u) up = a.sign;
        else if (rc == 2u) up = !a.sign;
        if (up) { f80_t r = K_ONE; r.sign = a.sign; return r; }
        f80_t r = K_ZERO; r.sign = a.sign; return r;
    }
    uint8_t frac_bits = (uint8_t)(63 - a.exp);
    uint64_t mask = (1ULL << frac_bits) - 1u;
    uint64_t frac = a.sig & mask;
    uint64_t sig  = a.sig & ~mask;
    uint64_t half = 1ULL << (frac_bits - 1u);
    int inc = 0;
    if (frac != 0u) {
        if (rc == 0u) inc = (frac > half) || (frac == half && ((sig >> frac_bits) & 1u));
        else if (rc == 1u) inc = a.sign;
        else if (rc == 2u) inc = !a.sign;
    }
    if (inc) {
        sig += (1ULL << frac_bits);
        if (sig == 0u) { sig = 1ULL << 63; a.exp++; }
    }
    return f80_norm(a.sign, a.exp, sig);
}

static f80_t f80_from_i64(int64_t v)
{
    if (v == 0) return K_ZERO;
    uint8_t s = (v < 0) ? 1u : 0u;
    uint64_t u = s ? (uint64_t)(-(v + 1)) + 1u : (uint64_t)v;
    return f80_norm(s, 63, u);
}

static int64_t f80_to_i64(f80_t a)
{
    a = f80_rndint(a);
    if (a.cls == FCLS_ZERO) return 0;
    if (a.cls != FCLS_NORM || a.exp >= 63) {
        g_sw |= SW_IE;
        return (int64_t)0x8000000000000000ULL;
    }
    uint64_t u = a.sig >> (63 - a.exp);
    return a.sign ? -(int64_t)u : (int64_t)u;
}

/* -------------------------------------------------------------------------
 * IEEE-754 Format Conversions (f32, f64, f80, m80bcd)
 * ------------------------------------------------------------------------- */
static f80_t f80_from_f32(uint32_t bits)
{
    uint8_t s = (uint8_t)(bits >> 31);
    int32_t e = (int32_t)((bits >> 23) & 0xFFu);
    uint32_t m = bits & 0x7FFFFFu;
    if (e == 0 && m == 0) { f80_t r = K_ZERO; r.sign = s; return r; }
    if (e == 0xFF) {
        f80_t r = { 0x8000000000000000ULL | ((uint64_t)m << 40), 16384, s, m ? FCLS_NAN : FCLS_INF };
        return r;
    }
    if (e == 0) return f80_norm(s, -126, (uint64_t)m << 41);
    return f80_norm(s, e - 127, (1ULL << 63) | ((uint64_t)m << 40));
}

static uint32_t f80_to_f32(f80_t a)
{
    uint32_t s = (uint32_t)a.sign << 31;
    if (a.cls == FCLS_ZERO) return s;
    if (a.cls == FCLS_INF)  return s | 0x7F800000u;
    if (a.cls == FCLS_NAN)  return s | 0x7FC00000u;
    int32_t e = a.exp + 127;
    if (e >= 255) { g_sw |= SW_OE; return s | 0x7F800000u; }
    if (e <= 0)   { g_sw |= SW_UE; return s; }
    uint32_t m = (uint32_t)((a.sig >> 40) & 0x7FFFFFu);
    uint64_t rem = a.sig & ((1ULL << 40) - 1u);
    if (rem > (1ULL << 39) || (rem == (1ULL << 39) && (m & 1u))) {
        m++;
        if (m >= (1u << 23)) { m = 0u; e++; if (e >= 255) return s | 0x7F800000u; }
    }
    return s | ((uint32_t)e << 23) | m;
}

static f80_t f80_from_f64(uint64_t bits)
{
    uint8_t s = (uint8_t)(bits >> 63);
    int32_t e = (int32_t)((bits >> 52) & 0x7FFu);
    uint64_t m = bits & 0xFFFFFFFFFFFFFULL;
    if (e == 0 && m == 0) { f80_t r = K_ZERO; r.sign = s; return r; }
    if (e == 0x7FF) {
        f80_t r = { 0x8000000000000000ULL | (m << 11), 16384, s, m ? FCLS_NAN : FCLS_INF };
        return r;
    }
    if (e == 0) return f80_norm(s, -1022, m << 12);
    return f80_norm(s, e - 1023, (1ULL << 63) | (m << 11));
}

static uint64_t f80_to_f64(f80_t a)
{
    uint64_t s = (uint64_t)a.sign << 63;
    if (a.cls == FCLS_ZERO) return s;
    if (a.cls == FCLS_INF)  return s | 0x7FF0000000000000ULL;
    if (a.cls == FCLS_NAN)  return s | 0x7FF8000000000000ULL;
    int32_t e = a.exp + 1023;
    if (e >= 2047) { g_sw |= SW_OE; return s | 0x7FF0000000000000ULL; }
    if (e <= 0)    { g_sw |= SW_UE; return s; }
    uint64_t m = (a.sig >> 11) & 0xFFFFFFFFFFFFFULL;
    uint64_t rem = a.sig & 0x7FFu;
    if (rem > 0x400u || (rem == 0x400u && (m & 1u))) {
        m++;
        if (m >= (1ULL << 52)) { m = 0u; e++; if (e >= 2047) return s | 0x7FF0000000000000ULL; }
    }
    return s | ((uint64_t)e << 52) | m;
}

static f80_t f80_unpack(const uint8_t b[10])
{
    uint64_t sig = 0u;
    for (int i = 7; i >= 0; --i) sig = (sig << 8) | b[i];
    uint16_t se = (uint16_t)b[8] | ((uint16_t)b[9] << 8);
    uint8_t s = (uint8_t)(se >> 15);
    uint16_t e = se & 0x7FFFu;
    if (e == 0 && sig == 0) { f80_t r = K_ZERO; r.sign = s; return r; }
    if (e == 0x7FFF) {
        f80_t r = { sig, 16384, s, ((sig & 0x7FFFFFFFFFFFFFFFULL) != 0u) ? FCLS_NAN : FCLS_INF };
        return r;
    }
    if (e == 0) return f80_norm(s, -16382, sig);
    return f80_norm(s, (int32_t)e - 16383, sig);
}

static void f80_pack(f80_t a, uint8_t b[10])
{
    uint64_t sig = a.sig;
    uint16_t e = 0u;
    if (a.cls == FCLS_ZERO) { sig = 0u; e = 0u; }
    else if (a.cls == FCLS_INF) { sig = 0x8000000000000000ULL; e = 0x7FFFu; }
    else if (a.cls == FCLS_NAN) { sig = 0xC000000000000000ULL; e = 0x7FFFu; }
    else e = (uint16_t)(a.exp + 16383);
    for (int i = 0; i < 8; ++i) b[i] = (uint8_t)(sig >> (i * 8));
    uint16_t se = (uint16_t)(((uint16_t)a.sign << 15) | e);
    b[8] = (uint8_t)(se & 0xFFu);
    b[9] = (uint8_t)(se >> 8);
}

static f80_t f80_from_bcd(const uint8_t b[10])
{
    uint64_t v = 0u;
    for (int i = 8; i >= 0; --i) {
        v = v * 10u + ((b[i] >> 4) & 0xFu);
        v = v * 10u + (b[i] & 0xFu);
    }
    f80_t r = f80_norm((b[9] & 0x80u) ? 1u : 0u, 63, v);
    return r;
}

static void f80_to_bcd(f80_t a, uint8_t b[10])
{
    int64_t v = f80_to_i64(a);
    uint8_t neg = (v < 0) ? 1u : 0u;
    uint64_t u = neg ? (uint64_t)(-(v + 1)) + 1u : (uint64_t)v;
    for (int i = 0; i < 9; ++i) {
        uint8_t lo = (uint8_t)(u % 10u); u /= 10u;
        uint8_t hi = (uint8_t)(u % 10u); u /= 10u;
        b[i] = (uint8_t)((hi << 4) | lo);
    }
    b[9] = neg ? 0x80u : 0x00u;
}

/* -------------------------------------------------------------------------
 * High-Precision Transcendental Kernels (80-bit Polynomial Series)
 * ------------------------------------------------------------------------- */
/* 2^x - 1 for |x| <= 0.5 using exp(x*ln2) - 1 Taylor series (14 terms) */
static f80_t f80_f2xm1(f80_t x)
{
    if (x.cls == FCLS_ZERO || x.cls == FCLS_NAN) return x;
    f80_t t = f80_mul(x, K_LN2);
    f80_t term = t;
    f80_t sum  = t;
    for (int n = 2; n <= 16; ++n) {
        term = f80_div(f80_mul(term, t), f80_from_i64(n));
        sum  = f80_add(sum, term);
        if (term.cls == FCLS_ZERO || term.exp < -66) break;
    }
    return sum;
}

/* ln(1+u) via 2 * atanh(u/(u+2)) for fast convergence */
static f80_t f80_ln1p(f80_t u)
{
    if (u.cls == FCLS_ZERO) return u;
    f80_t z = f80_div(u, f80_add(u, K_TWO));
    f80_t z2 = f80_mul(z, z);
    f80_t term = z;
    f80_t sum  = z;
    for (int n = 3; n <= 35; n += 2) {
        term = f80_mul(term, z2);
        f80_t add = f80_div(term, f80_from_i64(n));
        sum = f80_add(sum, add);
        if (add.cls == FCLS_ZERO || add.exp < -66) break;
    }
    if (sum.cls == FCLS_NORM) sum.exp += 1;
    return sum;
}

/* log2(x) for x > 0 */
static f80_t f80_log2(f80_t x)
{
    if (x.cls == FCLS_ZERO) { f80_t r = { 0x8000000000000000ULL, 16384, 1, FCLS_INF }; g_sw |= SW_ZE; return r; }
    if (x.sign) { g_sw |= SW_IE; return K_QNAN; }
    if (x.cls == FCLS_INF) return x;
    int32_t k = x.exp;
    x.exp = 0; /* x in [1, 2) */
    if (f80_add(x, K_ZERO).exp == 0 && x.sig > K_SQRT2.sig) {
        x.exp = -1;
        k++;
    }
    f80_t u = f80_sub(x, K_ONE);
    f80_t l2 = f80_mul(f80_ln1p(u), K_L2E);
    return f80_add(f80_from_i64(k), l2);
}

/* atan(z) for 0 <= z <= tan(pi/8) */
static f80_t f80_atan_small(f80_t z)
{
    f80_t z2 = f80_mul(z, z);
    f80_t term = z;
    f80_t sum  = z;
    for (int n = 3; n <= 35; n += 2) {
        term = f80_mul(term, z2);
        term.sign ^= 1u;
        f80_t add = f80_div(term, f80_from_i64(n));
        sum = f80_add(sum, add);
        if (add.cls == FCLS_ZERO || add.exp < -66) break;
    }
    return sum;
}

/* atan2(y, x) */
static f80_t f80_atan2(f80_t y, f80_t x)
{
    uint8_t ys = y.sign, xs = x.sign;
    if (y.cls == FCLS_ZERO) return xs ? K_PI : K_ZERO;
    y.sign = 0; x.sign = 0;
    f80_t r;
    if (x.cls == FCLS_ZERO) {
        r = K_PI2;
    } else {
        int swap = (y.exp > x.exp || (y.exp == x.exp && y.sig > x.sig));
        f80_t z = swap ? f80_div(x, y) : f80_div(y, x);
        if (z.cls == FCLS_NORM && (z.exp > K_TANPI8.exp || (z.exp == K_TANPI8.exp && z.sig > K_TANPI8.sig))) {
            f80_t zred = f80_div(f80_sub(z, K_ONE), f80_add(z, K_ONE));
            r = f80_add(K_PI4, f80_atan_small(zred));
        } else {
            r = f80_atan_small(z);
        }
        if (swap) r = f80_sub(K_PI2, r);
        if (xs)   r = f80_sub(K_PI, r);
    }
    r.sign = ys;
    return r;
}

/* tan(x) via sin/cos Taylor series */
static f80_t f80_tan(f80_t x)
{
    f80_t x2 = f80_mul(x, x);
    f80_t s = x, st = x;
    f80_t c = K_ONE, ct = K_ONE;
    for (int n = 1; n <= 16; ++n) {
        ct = f80_div(f80_mul(ct, x2), f80_from_i64((2 * n - 1) * (2 * n)));
        ct.sign ^= 1u;
        c = f80_add(c, ct);
        st = f80_div(f80_mul(st, x2), f80_from_i64((2 * n) * (2 * n + 1)));
        st.sign ^= 1u;
        s = f80_add(s, st);
        if (st.exp < -66 && ct.exp < -66) break;
    }
    return f80_div(s, c);
}

/* Load/store helpers for integer memory operands */
static f80_t load_mem_op(uint8_t op, uint8_t reg, uint32_t ea, uint8_t mcu80)
{
    uint8_t b[10];
    if (op == 0xD8u || op == 0xD9u) {
        fpu_mem_read(ea, mcu80, b, 4u);
        uint32_t v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
        return f80_from_f32(v);
    }
    if (op == 0xDCu || op == 0xDDu) {
        fpu_mem_read(ea, mcu80, b, 8u);
        uint64_t v = 0u;
        for (int i = 7; i >= 0; --i) v = (v << 8) | b[i];
        return f80_from_f64(v);
    }
    if (op == 0xDAu || op == 0xDBu) {
        if (op == 0xDBu && reg == 5u) {
            fpu_mem_read(ea, mcu80, b, 10u);
            return f80_unpack(b);
        }
        fpu_mem_read(ea, mcu80, b, 4u);
        int32_t v = (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24));
        return f80_from_i64(v);
    }
    /* DE / DF */
    if (op == 0xDFu && reg == 4u) {
        fpu_mem_read(ea, mcu80, b, 10u);
        return f80_from_bcd(b);
    }
    if (op == 0xDFu && reg == 5u) {
        fpu_mem_read(ea, mcu80, b, 8u);
        uint64_t v = 0u;
        for (int i = 7; i >= 0; --i) v = (v << 8) | b[i];
        return f80_from_i64((int64_t)v);
    }
    fpu_mem_read(ea, mcu80, b, 2u);
    int16_t v = (int16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
    return f80_from_i64(v);
}

static void save_env(uint32_t ea, uint8_t mcu80)
{
    uint8_t b[14];
    b[0] = (uint8_t)g_cw; b[1] = (uint8_t)(g_cw >> 8);
    b[2] = (uint8_t)g_sw; b[3] = (uint8_t)(g_sw >> 8);
    b[4] = (uint8_t)g_tw; b[5] = (uint8_t)(g_tw >> 8);
    b[6] = (uint8_t)g_last_ip; b[7] = (uint8_t)(g_last_ip >> 8);
    b[8] = (uint8_t)(g_last_op & 0xFFu);
    b[9] = (uint8_t)(((g_last_ip >> 16) & 0xFu) << 4) | (uint8_t)((g_last_op >> 8) & 0x7u);
    b[10] = (uint8_t)g_last_dp; b[11] = (uint8_t)(g_last_dp >> 8);
    b[12] = 0u; b[13] = (uint8_t)(((g_last_dp >> 16) & 0xFu) << 4);
    fpu_mem_write(ea, mcu80, b, 14u);
}

static void load_env(uint32_t ea, uint8_t mcu80)
{
    uint8_t b[14];
    fpu_mem_read(ea, mcu80, b, 14u);
    g_cw = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
    g_sw = (uint16_t)b[2] | ((uint16_t)b[3] << 8);
    g_tw = (uint16_t)b[4] | ((uint16_t)b[5] << 8);
    g_top = (uint8_t)((g_sw >> 11) & 7u);
}

static f80_t alu_op(uint8_t reg, f80_t dst, f80_t src, int *is_cmp, int *do_pop)
{
    *is_cmp = 0;
    *do_pop = 0;
    switch (reg) {
        case 0: return f80_add(dst, src);
        case 1: return f80_mul(dst, src);
        case 2: f80_cmp(dst, src); *is_cmp = 1; return dst;
        case 3: f80_cmp(dst, src); *is_cmp = 1; *do_pop = 1; return dst;
        case 4: return f80_sub(dst, src);
        case 5: return f80_sub(src, dst);
        case 6: return f80_div(dst, src);
        case 7: return f80_div(src, dst);
    }
    return dst;
}

void fpu8087_init(void)
{
    g_cw      = 0x03FFu; /* All 6 exceptions masked, 64-bit precision, round nearest */
    g_sw      = 0x0000u;
    g_tw      = 0xFFFFu; /* All 8 stack slots empty */
    g_top     = 0u;
    g_last_ip = 0u;
    g_last_dp = 0u;
    g_last_op = 0u;
    for (int i = 0; i < 8; ++i) g_st[i] = K_ZERO;
}

static void fpu_exec_one(uint8_t op, uint8_t modrm, uint32_t ea, uint8_t has_mem, uint8_t mcu80, uint32_t csip)
{
    uint8_t reg = (uint8_t)((modrm >> 3) & 7u);
    uint8_t rm  = (uint8_t)(modrm & 7u);
    uint8_t p0  = g_top;
    uint8_t pi  = st_phys(rm);
    uint8_t b[10];

    /* Save instruction context for FSTENV/FSAVE (except FNSTENV/FNSAVE/FNSTCW/FNSTSW/FNINIT/FNCLEX) */
    if (!((op == 0xD9u && has_mem && (reg == 6u || reg == 7u)) ||
          (op == 0xDDu && has_mem && (reg == 6u || reg == 7u)) ||
          (op == 0xDBu && !has_mem))) {
        g_last_ip = (((csip >> 16) & 0xFFFFu) << 4) + (csip & 0xFFFFu);
        g_last_op = (uint16_t)(((uint16_t)(op & 7u) << 8) | modrm);
        if (has_mem) g_last_dp = ea;
    }

    if (has_mem) {
        if (op == 0xD8u || op == 0xDAu || op == 0xDCu || op == 0xDEu) {
            f80_t src = load_mem_op(op, reg, ea, mcu80);
            int is_cmp, do_pop;
            f80_t res = alu_op(reg, g_st[p0], src, &is_cmp, &do_pop);
            if (!is_cmp) { g_st[p0] = res; update_tag(p0); }
            if (do_pop)  fpu_pop();
            return;
        }
        if (op == 0xD9u) {
            switch (reg) {
                case 0: fpu_push(load_mem_op(op, reg, ea, mcu80)); break; /* FLD m32fp */
                case 2: { uint32_t v = f80_to_f32(g_st[p0]); b[0]=(uint8_t)v; b[1]=(uint8_t)(v>>8); b[2]=(uint8_t)(v>>16); b[3]=(uint8_t)(v>>24); fpu_mem_write(ea, mcu80, b, 4u); break; }
                case 3: { f80_t x = fpu_pop(); uint32_t v = f80_to_f32(x); b[0]=(uint8_t)v; b[1]=(uint8_t)(v>>8); b[2]=(uint8_t)(v>>16); b[3]=(uint8_t)(v>>24); fpu_mem_write(ea, mcu80, b, 4u); break; }
                case 4: load_env(ea, mcu80); break;
                case 5: fpu_mem_read(ea, mcu80, b, 2u); g_cw = (uint16_t)b[0] | ((uint16_t)b[1] << 8); break; /* FLDCW */
                case 6: save_env(ea, mcu80); break; /* FNSTENV */
                case 7: b[0]=(uint8_t)g_cw; b[1]=(uint8_t)(g_cw>>8); fpu_mem_write(ea, mcu80, b, 2u); break; /* FNSTCW */
            }
            return;
        }
        if (op == 0xDBu) {
            if (reg == 0u || reg == 5u) { fpu_push(load_mem_op(op, reg, ea, mcu80)); }
            else if (reg == 2u || reg == 3u) {
                int32_t v = (int32_t)f80_to_i64(reg == 3u ? fpu_pop() : g_st[p0]);
                b[0]=(uint8_t)v; b[1]=(uint8_t)(v>>8); b[2]=(uint8_t)(v>>16); b[3]=(uint8_t)(v>>24);
                fpu_mem_write(ea, mcu80, b, 4u);
            } else if (reg == 7u) {
                f80_pack(fpu_pop(), b);
                fpu_mem_write(ea, mcu80, b, 10u);
            }
            return;
        }
        if (op == 0xDDu) {
            switch (reg) {
                case 0: fpu_push(load_mem_op(op, reg, ea, mcu80)); break; /* FLD m64fp */
                case 2: { uint64_t v = f80_to_f64(g_st[p0]); for (int i=0;i<8;++i) b[i]=(uint8_t)(v>>(i*8)); fpu_mem_write(ea, mcu80, b, 8u); break; }
                case 3: { uint64_t v = f80_to_f64(fpu_pop()); for (int i=0;i<8;++i) b[i]=(uint8_t)(v>>(i*8)); fpu_mem_write(ea, mcu80, b, 8u); break; }
                case 4: /* FRSTOR */
                    load_env(ea, mcu80);
                    for (int i = 0; i < 8; ++i) { fpu_mem_read(ea + 14u + (uint32_t)i * 10u, mcu80, b, 10u); g_st[st_phys((uint8_t)i)] = f80_unpack(b); }
                    break;
                case 6: /* FNSAVE */
                    save_env(ea, mcu80);
                    for (int i = 0; i < 8; ++i) { f80_pack(g_st[st_phys((uint8_t)i)], b); fpu_mem_write(ea + 14u + (uint32_t)i * 10u, mcu80, b, 10u); }
                    fpu8087_init();
                    break;
                case 7: sync_sw_top(); b[0]=(uint8_t)g_sw; b[1]=(uint8_t)(g_sw>>8); fpu_mem_write(ea, mcu80, b, 2u); break; /* FNSTSW */
            }
            return;
        }
        /* DF memory */
        if (reg == 0u || reg == 4u || reg == 5u) { fpu_push(load_mem_op(op, reg, ea, mcu80)); }
        else if (reg == 2u || reg == 3u) {
            int16_t v = (int16_t)f80_to_i64(reg == 3u ? fpu_pop() : g_st[p0]);
            b[0]=(uint8_t)v; b[1]=(uint8_t)(v>>8);
            fpu_mem_write(ea, mcu80, b, 2u);
        } else if (reg == 6u) {
            f80_to_bcd(fpu_pop(), b);
            fpu_mem_write(ea, mcu80, b, 10u);
        } else if (reg == 7u) {
            int64_t v = f80_to_i64(fpu_pop());
            for (int i=0;i<8;++i) b[i]=(uint8_t)((uint64_t)v>>(i*8));
            fpu_mem_write(ea, mcu80, b, 8u);
        }
        return;
    }

    /* Register-register / control opcodes (MOD == 11) */
    switch (op) {
        case 0xD8u: {
            int is_cmp, do_pop;
            f80_t res = alu_op(reg, g_st[p0], g_st[pi], &is_cmp, &do_pop);
            if (!is_cmp) { g_st[p0] = res; update_tag(p0); }
            if (do_pop)  fpu_pop();
            break;
        }
        case 0xD9u:
            if (reg == 0u) { fpu_push(g_st[pi]); }
            else if (reg == 1u) { f80_t t = g_st[p0]; g_st[p0] = g_st[pi]; g_st[pi] = t; update_tag(p0); update_tag(pi); }
            else if (modrm == 0xE0u) { g_st[p0].sign ^= 1u; }                     /* FCHS */
            else if (modrm == 0xE1u) { g_st[p0].sign  = 0u; }                     /* FABS */
            else if (modrm == 0xE4u) { f80_cmp(g_st[p0], K_ZERO); }               /* FTST */
            else if (modrm == 0xE5u) {                                            /* FXAM */
                uint8_t s = g_st[p0].sign;
                uint16_t tag = (uint16_t)((g_tw >> (p0 * 2u)) & 3u);
                if (tag == 3u) set_cc(1u, 0u, s, 1u);
                else if (g_st[p0].cls == FCLS_ZERO) set_cc(1u, 0u, s, 0u);
                else if (g_st[p0].cls == FCLS_INF)  set_cc(0u, 1u, s, 1u);
                else if (g_st[p0].cls == FCLS_NAN)  set_cc(0u, 0u, s, 1u);
                else set_cc(0u, 1u, s, 0u);
            }
            else if (modrm == 0xE8u) fpu_push(K_ONE);
            else if (modrm == 0xE9u) fpu_push(K_L2T);
            else if (modrm == 0xEAu) fpu_push(K_L2E);
            else if (modrm == 0xEBu) fpu_push(K_PI);
            else if (modrm == 0xECu) fpu_push(K_LG2);
            else if (modrm == 0xEDu) fpu_push(K_LN2);
            else if (modrm == 0xEEu) fpu_push(K_ZERO);
            else if (modrm == 0xF0u) { g_st[p0] = f80_f2xm1(g_st[p0]); update_tag(p0); }
            else if (modrm == 0xF1u) { f80_t x = fpu_pop(); uint8_t p = g_top; g_st[p] = f80_mul(g_st[p], f80_log2(x)); update_tag(p); }
            else if (modrm == 0xF2u) { g_st[p0] = f80_tan(g_st[p0]); update_tag(p0); fpu_push(K_ONE); set_cc(0u,0u,0u,0u); } /* FPTAN */
            else if (modrm == 0xF3u) { f80_t x = fpu_pop(); uint8_t p = g_top; g_st[p] = f80_atan2(g_st[p], x); update_tag(p); } /* FPATAN */
            else if (modrm == 0xF4u) { f80_t e = f80_from_i64(g_st[p0].exp); g_st[p0].exp = 0; fpu_push(g_st[p0]); g_st[st_phys(1u)] = e; } /* FXTRACT */
            else if (modrm == 0xF6u) { g_top = (uint8_t)((g_top - 1u) & 7u); sync_sw_top(); } /* FDECSTP */
            else if (modrm == 0xF7u) { g_top = (uint8_t)((g_top + 1u) & 7u); sync_sw_top(); } /* FINCSTP */
            else if (modrm == 0xF8u) {                                            /* FPREM */
                f80_t d = g_st[st_phys(1u)];
                f80_t q = f80_div(g_st[p0], d);
                uint32_t saved_cw = g_cw; g_cw = (uint16_t)((g_cw & ~0x0C00u) | 0x0C00u);
                f80_t qi = f80_rndint(q); g_cw = (uint16_t)saved_cw;
                g_st[p0] = f80_sub(g_st[p0], f80_mul(qi, d));
                update_tag(p0);
                set_cc(0u, 0u, 0u, 0u);
            }
            else if (modrm == 0xF9u) { f80_t x = fpu_pop(); uint8_t p = g_top; g_st[p] = f80_mul(g_st[p], f80_mul(f80_ln1p(x), K_L2E)); update_tag(p); } /* FYL2XP1 */
            else if (modrm == 0xFAu) { g_st[p0] = f80_sqrt(g_st[p0]); update_tag(p0); }
            else if (modrm == 0xFCu) { g_st[p0] = f80_rndint(g_st[p0]); update_tag(p0); }
            else if (modrm == 0xFDu) {                                            /* FSCALE */
                int32_t s = (int32_t)f80_to_i64(g_st[st_phys(1u)]);
                if (g_st[p0].cls == FCLS_NORM) g_st[p0] = f80_norm(g_st[p0].sign, g_st[p0].exp + s, g_st[p0].sig);
            }
            break;
        case 0xDBu:
            if (modrm == 0xE2u) { g_sw &= 0xFF00u; }                              /* FNCLEX */
            else if (modrm == 0xE3u) { fpu8087_init(); }                          /* FNINIT */
            break;
        case 0xDCu: {
            /* DC C0..FF: ST(i) op ST(0) (note reversed sub/div encodings in 8087!) */
            uint8_t rmap = reg;
            if (reg == 4u) rmap = 5u; else if (reg == 5u) rmap = 4u;
            else if (reg == 6u) rmap = 7u; else if (reg == 7u) rmap = 6u;
            int is_cmp, do_pop;
            f80_t res = alu_op(rmap, g_st[pi], g_st[p0], &is_cmp, &do_pop);
            if (!is_cmp) { g_st[pi] = res; update_tag(pi); }
            break;
        }
        case 0xDDu:
            if (reg == 0u) set_tag_empty(pi);                                     /* FFREE */
            else if (reg == 2u) { g_st[pi] = g_st[p0]; update_tag(pi); }          /* FST ST(i) */
            else if (reg == 3u) { g_st[pi] = g_st[p0]; update_tag(pi); fpu_pop(); } /* FSTP ST(i) */
            else if (reg == 4u) f80_cmp(g_st[p0], g_st[pi]);                      /* FUCOM */
            else if (reg == 5u) { f80_cmp(g_st[p0], g_st[pi]); fpu_pop(); }       /* FUCOMP */
            break;
        case 0xDEu:
            if (modrm == 0xD9u) { f80_cmp(g_st[p0], g_st[st_phys(1u)]); fpu_pop(); fpu_pop(); } /* FCOMPP */
            else {
                uint8_t rmap = reg;
                if (reg == 4u) rmap = 5u; else if (reg == 5u) rmap = 4u;
                else if (reg == 6u) rmap = 7u; else if (reg == 7u) rmap = 6u;
                int is_cmp, do_pop;
                f80_t res = alu_op(rmap, g_st[pi], g_st[p0], &is_cmp, &do_pop);
                if (!is_cmp) { g_st[pi] = res; update_tag(pi); }
                fpu_pop();
            }
            break;
        default:
            break;
    }
    sync_sw_top();
}

void fpu8087_poll(void)
{
    if ((NMB_STAT & NMB_STAT_FPU_REQ) == 0u)
        return;

    uint32_t cmd  = NMB_FPU_CMD;
    uint32_t ea   = NMB_FPU_EA & 0xFFFFFu;
    uint32_t csip = NMB_FPU_CSIP;

    uint8_t op      = (uint8_t)(cmd & 0xFFu);
    uint8_t modrm   = (uint8_t)((cmd >> 8) & 0xFFu);
    uint8_t has_mem = (uint8_t)((cmd >> 19) & 1u);
    uint8_t mcu80   = (uint8_t)((cmd >> 20) & 0xFFu);

    fpu_exec_one(op, modrm, ea, has_mem, mcu80, csip);
    g_pn.fpu_ops++;
    NMB_FPU_ACK = 1u;
}
