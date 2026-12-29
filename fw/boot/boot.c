/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Stage-1 Bootloader (2 KB boot_sram)
 *   1. Configures UART (115200 @ 18.000 MHz) & prints "[TP20K-BOOT] "
 *   2. Waits for QuickDDR3 calibration & runs 4-word scratch test at 0x801F_F000
 *   3. Reads W25Q32/XT25F64B JEDEC ID ("J=...") and streams PNFW @ 0x1C0000 -> 0x8019_0000
 *   4. Verifies FNV-1a checksum, issues fence.i, and jumps to 0x8019_0000
 *   5. On BAD PNFW/SUM, enters UART rescue loader ("BOOT" to RAM / "FLSH" to SPI flash) */

#include <stdint.h>

#define REG32(a)       (*(volatile uint32_t *)(uintptr_t)(a))

#define SYS_STAT       REG32(0x10000004u)
#define DDR_TUNE       REG32(0x10000028u)
#define SYS_CALIB_INFO REG32(0x10000034u)
#define SYS_MEM_DONE   (1u << 1)
#define SYS_MEM_ERR    (1u << 3)

#define GPIO_OUT       REG32(0x10001000u)
#define UART_DATA      REG32(0x10001010u)
#define UART_STAT      REG32(0x10001014u)
#define UART_BAUD      REG32(0x10001018u)

#define SPI_CTRL       REG32(0x10002000u)
#define SPI_STAT       REG32(0x10002004u)
#define SPI_TX         REG32(0x10002008u)
#define SPI_CS_OFF     (2u << 8)
#define SPI_CS_ON      ((2u << 8) | 1u) /* 18 MHz / (2*(2+1)) = 3.0 MHz */

#define PNFW_MAGIC     0x504E4657u /* "PNFW" */
#define BOOT_MAGIC     0x544F4F42u /* "BOOT" */
#define FLSH_MAGIC     0x48534C46u /* "FLSH" */
#define PNFW_SPI_OFF   0x001C0000u
#define PNFW_DST_ADDR  0x80190000u
#define DDR3_STG_ADDR  0x80400000u
#define PNFW_MAX_LEN   0x0003FFE0u
#define DDR3_CAL_SCR   0x801FF000u

static void u_putc(char c)
{
    while ((UART_STAT & 1u) != 0u) {
    }
    UART_DATA = (uint32_t)(uint8_t)c;
}

static void u_puts(const char *s)
{
    while (*s) {
        if (*s == '\n') u_putc('\r');
        u_putc(*s++);
    }
}

static uint8_t u_getc(void)
{
    while ((UART_STAT & 4u) != 0u) {
    }
    return (uint8_t)(UART_DATA & 0xFFu);
}

static uint32_t u_rd32(void)
{
    uint32_t v = 0u;
    for (uint32_t b = 0u; b < 32u; b += 8u)
        v |= ((uint32_t)u_getc() << b);
    return v;
}

static void u_puthex(uint32_t v)
{
    for (int i = 28; i >= 0; i -= 4) {
        uint32_t n = (v >> i) & 0xFu;
        u_putc((char)(n < 10u ? ('0' + n) : ('A' + n - 10u)));
    }
}

static void u_put4(const char *tag, uint32_t base)
{
    u_puts(tag);
    for (uint32_t i = 0u; i < 4u; ++i) {
        u_putc(' ');
        u_puthex(REG32(base + (i << 2)));
    }
    u_putc('\n');
}

static uint8_t spi_xfer(uint8_t b)
{
    SPI_TX = b;
    while ((SPI_STAT & 1u) != 0u) {
    }
    return (uint8_t)(SPI_TX & 0xFFu);
}

static void spi_cmd_addr(uint8_t cmd, uint32_t addr)
{
    SPI_CTRL = SPI_CS_ON;
    spi_xfer(cmd);
    spi_xfer((uint8_t)(addr >> 16));
    spi_xfer((uint8_t)(addr >> 8));
    spi_xfer((uint8_t)addr);
}

static void spi_wren(void)
{
    SPI_CTRL = SPI_CS_ON;
    spi_xfer(0x06u);
    SPI_CTRL = SPI_CS_OFF;
}

static void spi_wait_wip(void)
{
    for (;;) {
        SPI_CTRL = SPI_CS_ON;
        spi_xfer(0x05u);
        uint8_t sr = spi_xfer(0xFFu);
        SPI_CTRL = SPI_CS_OFF;
        if ((sr & 1u) == 0u)
            break;
    }
}

static void spi_erase_64k(uint32_t addr)
{
    spi_wren();
    spi_cmd_addr(0xD8u, addr);
    SPI_CTRL = SPI_CS_OFF;
    spi_wait_wip();
}

static void spi_prog_page(uint32_t spi_addr, uint32_t ddr_addr, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)ddr_addr;
    spi_wren();
    spi_cmd_addr(0x02u, spi_addr);
    for (uint32_t i = 0u; i < n; ++i)
        spi_xfer(p[i]);
    SPI_CTRL = SPI_CS_OFF;
    spi_wait_wip();
}

static void spi_read(uint32_t addr, uint8_t *dst, uint32_t len)
{
    spi_cmd_addr(0x03u, addr);
    for (uint32_t i = 0u; i < len; ++i)
        dst[i] = spi_xfer(0xFFu);
    SPI_CTRL = SPI_CS_OFF;
}

static uint32_t fnv_step(uint32_t h, uint8_t b)
{
    h ^= b;
    return h + (h << 1) + (h << 4) + (h << 7) + (h << 8) + (h << 24);
}

static uint32_t fnv1a_32(uint32_t addr, uint32_t len)
{
    uint32_t h = 0x811C9DC5u;
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)addr;
    for (uint32_t i = 0u; i < len; ++i)
        h = fnv_step(h, p[i]);
    return h;
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t ddr3_pat(uint32_t i)
{
    if (i < 16u)
        return ((i + (i >> 2)) & 1u) ? 0x17FD0002u : ((i & 2u) ? ~0u : 0u);
    if (i < 48u)
        return 1u << (i & 31u);
    return 0x5AA5F00Du ^ (i << 16) ^ i;
}

static uint32_t ddr3_stress_ok(void)
{
    volatile uint32_t *p = (volatile uint32_t *)0x80400000u;
    for (uint32_t inv = 0u; inv < 2u; ++inv) {
        uint32_t m = 0u - inv;
        for (uint32_t i = 0u; i < 96u; ++i)
            p[i] = ddr3_pat(i) ^ m;
        for (uint32_t i = 0u; i < 96u; ++i) {
            if (p[i] != (ddr3_pat(i) ^ m))
                return 0u;
        }
    }
    return 1u;
}

static uint32_t ddr3_try_psda(uint32_t p)
{
    DDR_TUNE = 0x10u | p;
    for (uint32_t d = 0u; d < 512u; ++d)
        (void)SYS_STAT;
    DDR_TUNE = p;
    uint32_t t = 500000u;
    while ((SYS_STAT & SYS_MEM_DONE) == 0u && --t) {
    }
    return (t && !(SYS_STAT & SYS_MEM_ERR)) ? ddr3_stress_ok() : 0u;
}

static void ddr3_wait_and_test(void)
{
    while ((SYS_STAT & SYS_MEM_DONE) == 0u) {
    }
    u_puts("C=");
    u_puthex(SYS_CALIB_INFO);
    u_puts(" E=");
    u_putc((SYS_STAT & SYS_MEM_ERR) ? '1' : '0');
    u_putc(' ');

    uint32_t ok = 1u;
    if (SYS_CALIB_INFO == 0x33334242u) {
        ok = ddr3_stress_ok();
    } else {
        uint32_t eye = 0u;
        u_puts("EYE=");
        for (uint32_t p = 0u; p < 16u; ++p) {
            uint32_t r = ddr3_try_psda(p);
            if (r)
                eye |= (1u << p);
            u_putc('0' + (char)r);
        }
        if (!eye) {
            ok = 0u;
        } else {
            uint32_t cur = eye;
            for (uint32_t k = 0u; k < 8u; ++k) {
                uint32_t nxt = cur & ((cur << 1) | (cur >> 15))
                                   & ((cur >> 1) | (cur << 15));
                if (!nxt)
                    break;
                cur = nxt;
            }
            uint32_t best_p = 0u;
            while ((cur & (1u << best_p)) == 0u)
                ++best_p;

            u_puts(" P=");
            u_puthex(best_p);
            u_putc(' ');
            ok = ddr3_try_psda(best_p);
        }
    }

    if (!ok) {
        u_put4("DDR3 FAIL", DDR3_CAL_SCR);
        GPIO_OUT = (1u << 0);
        for (;;) { }
    }
    u_puts("DDR3 OK ");
}

static void jump_pnfw(void)
{
    asm volatile("fence.i" ::: "memory");
    u_puts("OK -> 0x80190000\n");
    void (*entry)(void) = (void (*)(void))(uintptr_t)PNFW_DST_ADDR;
    entry();
    for (;;) { }
}

static void uart_rescue(void)
{
    GPIO_OUT = (1u << 0);
    u_puts("UART?\n");
    for (;;) {
        uint32_t magic = 0u;
        while (magic != BOOT_MAGIC && magic != FLSH_MAGIC)
            magic = (magic >> 8) | ((uint32_t)u_getc() << 24);

        uint32_t len = u_rd32();
        uint32_t sum = u_rd32();
        uint32_t dst = u_rd32();
        if (len == 0u || len > 0x001C0000u) {
            u_puts("UERR\n");
            continue;
        }

        uint32_t ddr = (magic == BOOT_MAGIC) ? PNFW_DST_ADDR : DDR3_STG_ADDR;
        uint32_t h_rx = 0x811C9DC5u;
        for (uint32_t off = 0u; off < len; off += 4u) {
            uint32_t w = 0u;
            for (uint32_t b = 0u; b < 4u; ++b) {
                uint8_t v = 0u;
                if (off + b < len) {
                    v = u_getc();
                    h_rx = fnv_step(h_rx, v);
                }
                w |= ((uint32_t)v << (b * 8u));
            }
            REG32(ddr + off) = w;
        }

        uint32_t h_ddr1 = fnv1a_32(ddr, len);
        uint32_t h_ddr2 = fnv1a_32(ddr, len);
        if (h_rx != sum || h_ddr1 != sum || h_ddr2 != sum) {
            u_puts("UERR\n");
            continue;
        }

        if (magic == BOOT_MAGIC)
            jump_pnfw();

        for (uint32_t a = dst & ~0xFFFFu; a < dst + len; a += 0x10000u)
            spi_erase_64k(a);
        for (uint32_t off = 0u; off < len; off += 256u) {
            uint32_t chunk = len - off;
            if (chunk > 256u) chunk = 256u;
            spi_prog_page(dst + off, ddr + off, chunk);
        }

        uint32_t h = 0x811C9DC5u;
        spi_cmd_addr(0x03u, dst);
        for (uint32_t i = 0u; i < len; ++i)
            h = fnv_step(h, spi_xfer(0xFFu));
        SPI_CTRL = SPI_CS_OFF;

        u_puts((h == sum) ? "FOK\n" : "FERR\n");
    }
}

void boot_main(void)
{
    GPIO_OUT  = (1u << 2); /* Blue LED ON */
    UART_BAUD = 155u;      /* 18.000 MHz / 156 = 115385 baud */
    u_puts("\n[TP20K-BOOT] ");

    ddr3_wait_and_test();

    SPI_CTRL = SPI_CS_ON;
    spi_xfer(0x9Fu);
    uint32_t jid = ((uint32_t)spi_xfer(0xFFu) << 16)
                 | ((uint32_t)spi_xfer(0xFFu) << 8)
                 | (uint32_t)spi_xfer(0xFFu);
    SPI_CTRL = SPI_CS_OFF;
    u_puts("J=");
    u_puthex(jid);
    u_putc(' ');

    if (SYS_CALIB_INFO != 0x33334242u) {
        for (uint32_t w = 0u; w < 800000u; ++w) {
            if ((UART_STAT & 4u) == 0u && (UART_DATA & 0xFFu) == (uint32_t)'!')
                uart_rescue();
        }
    }

    uint8_t hdr[16];
    spi_read(PNFW_SPI_OFF, hdr, 16u);
    uint32_t magic = rd_le32(hdr + 0u);
    uint32_t len   = rd_le32(hdr + 4u);
    uint32_t sum   = rd_le32(hdr + 8u);

    if (magic != PNFW_MAGIC || len == 0u || len > PNFW_MAX_LEN) {
        u_puts("BAD PNFW\n");
        uart_rescue();
    }

    spi_cmd_addr(0x03u, PNFW_SPI_OFF + 16u);
    for (uint32_t off = 0u; off < len; off += 4u) {
        uint32_t w = 0u;
        for (uint32_t b = 0u; b < 4u; ++b) {
            uint8_t v = (off + b < len) ? spi_xfer(0xFFu) : 0u;
            w |= ((uint32_t)v << (b * 8u));
        }
        REG32(PNFW_DST_ADDR + off) = w;
    }
    SPI_CTRL = SPI_CS_OFF;

    if (fnv1a_32(PNFW_DST_ADDR, len) != sum) {
        u_puts("BAD SUM\n");
        uart_rescue();
    }

    jump_pnfw();
}
