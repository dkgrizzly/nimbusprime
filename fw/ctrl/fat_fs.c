/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Modular FAT16/FAT32 Filesystem (Read/Write, Copy, & Format) */

#include "fat_fs.h"
#ifndef FAT_FS_HOST_TEST
#include "regs.h"
#endif

static uint16_t fat_rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t fat_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void fat_wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void fat_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void fat_zero(uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0u; i < n; ++i)
        p[i] = 0u;
}

static void fat_copy(uint8_t *dst, const uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0u; i < n; ++i)
        dst[i] = src[i];
}

static int fat_read_sec(const fat_vol_t *vol, uint32_t lba, uint8_t *dst512)
{
    if (!vol || !vol->io.read_sec || !dst512)
        return -1;
    return vol->io.read_sec(lba, dst512);
}

/* Shared 1-sector FAT read cache (invalidated on mount, format, and writes) */
static uint8_t   g_fat_cache_valid = 0u;
static fat_dev_t g_fat_cache_dev   = FAT_DEV_SD;
static uint32_t  g_fat_cache_lba   = 0u;
static uint8_t   g_fat_cache_sec[512] __attribute__((aligned(4)));

static void fat_cache_invalidate(void)
{
    g_fat_cache_valid = 0u;
}

static int fat_read_fat_sec(const fat_vol_t *vol, uint32_t lba, const uint8_t **out_ptr)
{
    if (g_fat_cache_valid && g_fat_cache_dev == vol->dev && g_fat_cache_lba == lba) {
        *out_ptr = g_fat_cache_sec;
        return 0;
    }
    if (fat_read_sec(vol, lba, g_fat_cache_sec) != 0) {
        g_fat_cache_valid = 0u;
        return -1;
    }
    g_fat_cache_valid = 1u;
    g_fat_cache_dev   = vol->dev;
    g_fat_cache_lba   = lba;
    *out_ptr = g_fat_cache_sec;
    return 0;
}

static int fat_write_sec(const fat_vol_t *vol, uint32_t lba, const uint8_t *src512)
{
    if (!vol || !vol->io.write_sec || !src512)
        return -1;
    fat_cache_invalidate();
    return vol->io.write_sec(lba, src512);
}

static uint32_t fat_clus_to_lba(const fat_vol_t *vol, uint32_t clus)
{
    return vol->data_lba + (clus - 2u) * (uint32_t)vol->spc;
}

uint32_t fat_cluster_lba(const fat_vol_t *vol, uint32_t clus)
{
    if (!vol || !vol->valid || clus < 2u)
        return 0u;
    return fat_clus_to_lba(vol, clus);
}

static uint32_t fat_eoc_min(const fat_vol_t *vol)
{
    return vol->is_fat32 ? 0x0FFFFFF8u : 0xFFF8u;
}

static uint32_t fat_eoc_val(const fat_vol_t *vol)
{
    return vol->is_fat32 ? 0x0FFFFFFFu : 0xFFFFu;
}

static uint32_t fat_get_entry(const fat_vol_t *vol, uint32_t clus)
{
    const uint8_t *sec = 0;
    uint32_t off = vol->is_fat32 ? (clus * 4u) : (clus * 2u);
    if (fat_read_fat_sec(vol, vol->fat_lba + (off >> 9), &sec) != 0)
        return 0xFFFFFFFFu;
    if (vol->is_fat32)
        return fat_rd32(sec + (off & 511u)) & 0x0FFFFFFFu;
    return (uint32_t)fat_rd16(sec + (off & 511u));
}

uint32_t fat_next_cluster(const fat_vol_t *vol, uint32_t clus)
{
    if (!vol || !vol->valid || clus < 2u)
        return 0u;
    uint32_t nxt = fat_get_entry(vol, clus);
    return (nxt >= 2u && nxt < fat_eoc_min(vol)) ? nxt : 0u;
}

static int fat_set_entry(const fat_vol_t *vol, uint32_t clus, uint32_t val)
{
    uint8_t sec[512];
    uint32_t off = vol->is_fat32 ? (clus * 4u) : (clus * 2u);
    uint32_t rel_sec = off >> 9;
    uint32_t boff = off & 511u;

    fat_cache_invalidate();
    for (uint32_t f = 0u; f < vol->nfats; ++f) {
        uint32_t lba = vol->fat_lba + f * vol->fat_sz + rel_sec;
        if (fat_read_sec(vol, lba, sec) != 0)
            return -1;
        if (vol->is_fat32) {
            uint32_t old = fat_rd32(sec + boff);
            fat_wr32(sec + boff, (old & 0xF0000000u) | (val & 0x0FFFFFFFu));
        } else {
            fat_wr16(sec + boff, (uint16_t)(val & 0xFFFFu));
        }
        if (fat_write_sec(vol, lba, sec) != 0)
            return -1;
    }
    return 0;
}

static int fat_zero_cluster(const fat_vol_t *vol, uint32_t clus)
{
    uint8_t sec[512];
    fat_zero(sec, 512u);
    uint32_t base = fat_clus_to_lba(vol, clus);
    for (uint32_t s = 0u; s < vol->spc; ++s) {
        if (fat_write_sec(vol, base + s, sec) != 0)
            return -1;
    }
    return 0;
}

static uint32_t fat_alloc_cluster(fat_vol_t *vol)
{
    if (vol->total_clus == 0u)
        return 0u;
    uint32_t max_c = vol->total_clus + 2u;
    uint32_t start = (vol->alloc_hint >= 2u && vol->alloc_hint < max_c) ? vol->alloc_hint : 2u;
    const uint8_t *sec = 0;

    for (uint32_t pass = 0u; pass < 2u; ++pass) {
        uint32_t lo = (pass == 0u) ? start : 2u;
        uint32_t hi = (pass == 0u) ? max_c : start;
        for (uint32_t c = lo; c < hi; ++c) {
            uint32_t off = vol->is_fat32 ? (c * 4u) : (c * 2u);
            uint32_t rel = off >> 9;
            if (fat_read_fat_sec(vol, vol->fat_lba + rel, &sec) != 0)
                return 0u;
            uint32_t v = vol->is_fat32 ? (fat_rd32(sec + (off & 511u)) & 0x0FFFFFFFu)
                                       : (uint32_t)fat_rd16(sec + (off & 511u));
            if (v == 0u) {
                if (fat_set_entry(vol, c, fat_eoc_val(vol)) != 0)
                    return 0u;
                vol->alloc_hint = (c + 1u < max_c) ? (c + 1u) : 2u;
                return c;
            }
        }
    }
    return 0u;
}

static void fat_free_chain(fat_vol_t *vol, uint32_t first_clus)
{
    uint32_t c = first_clus;
    uint32_t eoc = fat_eoc_min(vol);
    uint32_t guard = 0u;
    while (c >= 2u && c < eoc && guard < vol->total_clus + 2u) {
        uint32_t nxt = fat_get_entry(vol, c);
        (void)fat_set_entry(vol, c, 0u);
        if (c < vol->alloc_hint)
            vol->alloc_hint = c;
        c = nxt;
        ++guard;
    }
}

static int fat_alloc_chain(fat_vol_t *vol, uint32_t num_clus, uint32_t *first_out)
{
    if (num_clus == 0u) {
        *first_out = 0u;
        return 0;
    }
    uint32_t first = 0u, prev = 0u;
    for (uint32_t i = 0u; i < num_clus; ++i) {
        uint32_t c = fat_alloc_cluster(vol);
        if (c == 0u) {
            if (first != 0u)
                fat_free_chain(vol, first);
            return -1;
        }
        if (first == 0u)
            first = c;
        else if (fat_set_entry(vol, prev, c) != 0) {
            fat_free_chain(vol, first);
            return -1;
        }
        prev = c;
    }
    *first_out = first;
    return 0;
}

static int fat_valid_83_char(char c)
{
    uint8_t u = (uint8_t)c;
    if (u <= 0x20u || u > 0x7Eu)
        return 0;
    switch (c) {
        case '"': case '*': case '+': case ',': case '/': case ':':
        case ';': case '<': case '=': case '>': case '?': case '[':
        case '\\': case ']': case '|': case '.':
            return 0;
        default:
            return 1;
    }
}

int fat_format_name_83(const char *in, uint8_t out11[11])
{
    if (!in || !in[0])
        return -1;
    for (int i = 0; i < 11; ++i)
        out11[i] = ' ';

    int ni = 0, ei = 0, in_ext = 0;
    for (int i = 0; in[i] != '\0'; ++i) {
        char c = in[i];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 32);
        if (c == '.') {
            if (in_ext || ni == 0)
                return -1;
            in_ext = 1;
            continue;
        }
        if (!fat_valid_83_char(c))
            return -1;
        if (!in_ext) {
            if (ni >= 8)
                return -1;
            out11[ni++] = (uint8_t)c;
        } else {
            if (ei >= 3)
                return -1;
            out11[8 + ei++] = (uint8_t)c;
        }
    }
    return (ni > 0) ? 0 : -1;
}

static void fat_fmt_83(const uint8_t *d, char out[13])
{
    int p = 0;
    for (int i = 0; i < 8 && d[i] != ' '; ++i)
        out[p++] = (char)d[i];
    if (d[8] != ' ' || d[9] != ' ' || d[10] != ' ') {
        out[p++] = '.';
        for (int i = 8; i < 11 && d[i] != ' '; ++i)
            out[p++] = (char)d[i];
    }
    out[p] = '\0';
}

static int fat_name_eq11(const uint8_t *a, const uint8_t *b)
{
    for (int i = 0; i < 11; ++i) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static int fat_str_icmp(const char *a, const char *b)
{
    for (uint32_t i = 0u; i < FAT_MAX_NAME; ++i) {
        uint8_t ca = (uint8_t)a[i];
        uint8_t cb = (uint8_t)b[i];
        if (ca >= 'a' && ca <= 'z') ca = (uint8_t)(ca - 32u);
        if (cb >= 'a' && cb <= 'z') cb = (uint8_t)(cb - 32u);
        if (ca != cb)
            return (int)ca - (int)cb;
        if (ca == 0u)
            return 0;
    }
    return 0;
}

static uint8_t fat_lfn_checksum(const uint8_t sfn11[11])
{
    uint8_t sum = 0u;
    for (int i = 0; i < 11; ++i)
        sum = (uint8_t)(((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + sfn11[i]);
    return sum;
}

static int fat_valid_lfn_char(char c)
{
    uint8_t u = (uint8_t)c;
    if (u < 0x20u || u > 0x7Eu)
        return 0;
    switch (c) {
        case '\\': case '/': case ':': case '*': case '?':
        case '"':  case '<': case '>': case '|':
            return 0;
        default:
            return 1;
    }
}

static int fat_valid_lfn(const char *name)
{
    if (!name || !name[0])
        return 0;
    uint32_t len = 0u;
    while (name[len] != '\0') {
        if (len >= FAT_MAX_NAME - 1u || !fat_valid_lfn_char(name[len]))
            return 0;
        ++len;
    }
    if (len == 1u && name[0] == '.')
        return 0;
    if (len == 2u && name[0] == '.' && name[1] == '.')
        return 0;
    if (name[len - 1u] == ' ' || name[len - 1u] == '.')
        return 0;
    return 1;
}

static int fat_needs_lfn(const char *name, uint8_t out11[11])
{
    if (fat_format_name_83(name, out11) != 0)
        return 1;
    for (uint32_t i = 0u; name[i] != '\0'; ++i) {
        if (name[i] >= 'a' && name[i] <= 'z')
            return 1;
    }
    return 0;
}

static const uint8_t k_lfn_offsets[13] = {
    1u, 3u, 5u, 7u, 9u, 14u, 16u, 18u, 20u, 22u, 24u, 28u, 30u
};

static void fat_lfn_extract_slice(const uint8_t *d, char lfn_buf[260], uint8_t seq)
{
    if (seq < 1u || seq > 20u)
        return;
    uint32_t base = (uint32_t)(seq - 1u) * 13u;
    for (uint32_t i = 0u; i < 13u; ++i) {
        uint16_t wc = fat_rd16(d + k_lfn_offsets[i]);
        if (wc == 0x0000u || wc == 0xFFFFu) {
            lfn_buf[base + i] = '\0';
            break;
        }
        lfn_buf[base + i] = (wc >= 0x20u && wc <= 0x7Eu) ? (char)wc : '_';
    }
}

static void fat_lfn_fill_entry(uint8_t d[32], uint8_t ord, uint8_t cksum,
                               const char *name, uint32_t len, uint8_t seq)
{
    fat_zero(d, 32u);
    d[0]  = ord;
    d[11] = 0x0Fu;
    d[12] = 0u;
    d[13] = cksum;
    d[26] = 0u;
    d[27] = 0u;
    uint32_t base = (uint32_t)(seq - 1u) * 13u;
    for (uint32_t i = 0u; i < 13u; ++i) {
        uint32_t idx = base + i;
        uint16_t wc;
        if (idx < len)
            wc = (uint16_t)(uint8_t)name[idx];
        else if (idx == len)
            wc = 0x0000u;
        else
            wc = 0xFFFFu;
        fat_wr16(d + k_lfn_offsets[i], wc);
    }
}

static void fat_copy_name(char *dst, const char *src, uint32_t cap)
{
    uint32_t i = 0u;
    while (src[i] != '\0' && i + 1u < cap) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

static void fat_sort_entries(fat_dirent_t *arr, uint16_t count)
{
    for (uint16_t i = 1u; i < count; ++i) {
        fat_dirent_t key = arr[i];
        uint8_t kdir = (key.attr & 0x10u) ? 1u : 0u;
        int j = (int)i - 1;
        while (j >= 0) {
            uint8_t jdir = (arr[j].attr & 0x10u) ? 1u : 0u;
            int swap = 0;
            if (kdir && !jdir)
                swap = 1;
            else if (kdir == jdir && fat_str_icmp(key.name, arr[j].name) < 0)
                swap = 1;
            if (!swap)
                break;
            arr[j + 1] = arr[j];
            --j;
        }
        arr[j + 1] = key;
    }
}

int fat_mount_dev(fat_vol_t *vol, fat_dev_t dev, const fat_blkdev_t *io)
{
    if (!vol || !io || !io->read_sec)
        return -1;
    fat_cache_invalidate();
    vol->valid = 0u;
    vol->dev   = dev;
    vol->io    = *io;

    uint8_t sec[512];
    if (fat_read_sec(vol, 0u, sec) != 0)
        return -1;
    if (sec[510] != 0x55u || sec[511] != 0xAAu)
        return -1;

    uint32_t part_lba = 0u;
    if (sec[0] != 0xEBu && sec[0] != 0xE9u) {
        uint8_t ptype = sec[446 + 4];
        if (ptype == 0x04u || ptype == 0x06u || ptype == 0x0Bu ||
            ptype == 0x0Cu || ptype == 0x0Eu) {
            part_lba = fat_rd32(sec + 446 + 8);
            if (fat_read_sec(vol, part_lba, sec) != 0)
                return -1;
            if (sec[510] != 0x55u || sec[511] != 0xAAu)
                return -1;
        } else {
            return -1;
        }
    }

    uint16_t bps      = fat_rd16(sec + 11);
    uint8_t  spc      = sec[13];
    uint16_t rsvd     = fat_rd16(sec + 14);
    uint8_t  nfats    = sec[16];
    uint16_t root_ent = fat_rd16(sec + 17);
    uint32_t tot_sec  = fat_rd16(sec + 19);
    if (tot_sec == 0u)
        tot_sec = fat_rd32(sec + 32);
    uint32_t fat_sz   = fat_rd16(sec + 22);
    uint8_t  is_f32   = 0u;
    if (fat_sz == 0u) {
        fat_sz = fat_rd32(sec + 36);
        is_f32 = 1u;
    }
    if (bps != 512u || spc == 0u || nfats == 0u || fat_sz == 0u)
        return -1;

    vol->is_fat32   = is_f32;
    vol->spc        = spc;
    vol->nfats      = nfats;
    vol->part_lba   = part_lba;
    vol->fat_lba    = part_lba + rsvd;
    vol->fat_sz     = fat_sz;
    vol->root_secs  = is_f32 ? 0u : (((uint32_t)root_ent * 32u + 511u) >> 9);
    vol->root_lba   = vol->fat_lba + (uint32_t)nfats * fat_sz;
    vol->data_lba   = vol->root_lba + vol->root_secs;
    vol->root_clus  = is_f32 ? fat_rd32(sec + 44) : 0u;
    vol->total_secs = tot_sec;
    uint32_t data_secs = (tot_sec > (vol->data_lba - part_lba))
                         ? (tot_sec - (vol->data_lba - part_lba)) : 0u;
    vol->total_clus = data_secs / (uint32_t)spc;
    vol->alloc_hint = 2u;
    vol->valid      = 1u;
    return 0;
}

typedef struct {
    char     lfn_buf[261];
    uint32_t lfn_lbas[20];
    uint32_t lfn_offs[20];
    uint8_t  lfn_cnt;
    uint8_t  lfn_active;
    uint8_t  lfn_expect;
    uint8_t  lfn_cksum;
} fat_lfn_state_t;

static void fat_lfn_reset(fat_lfn_state_t *st)
{
    st->lfn_cnt    = 0u;
    st->lfn_active = 0u;
    st->lfn_expect = 0u;
    st->lfn_cksum  = 0u;
}

static void fat_lfn_feed(fat_lfn_state_t *st, const uint8_t *d, uint32_t lba, uint32_t off)
{
    uint8_t ord = d[0];
    uint8_t seq = ord & 0x3Fu;
    if ((ord & 0x40u) != 0u) {
        fat_lfn_reset(st);
        if (seq >= 1u && seq <= 20u) {
            fat_zero((uint8_t *)st->lfn_buf, sizeof(st->lfn_buf));
            st->lfn_active  = 1u;
            st->lfn_cksum   = d[13];
            st->lfn_expect  = (uint8_t)(seq - 1u);
            st->lfn_lbas[0] = lba;
            st->lfn_offs[0] = off;
            st->lfn_cnt     = 1u;
            fat_lfn_extract_slice(d, st->lfn_buf, seq);
        }
    } else if (st->lfn_active && seq == st->lfn_expect && d[13] == st->lfn_cksum && st->lfn_cnt < 20u) {
        st->lfn_lbas[st->lfn_cnt] = lba;
        st->lfn_offs[st->lfn_cnt] = off;
        st->lfn_cnt++;
        st->lfn_expect = (uint8_t)(seq - 1u);
        fat_lfn_extract_slice(d, st->lfn_buf, seq);
    } else {
        fat_lfn_reset(st);
    }
}

static void fat_populate_dirent(fat_dirent_t *ent, const uint8_t *d, const fat_lfn_state_t *st)
{
    fat_fmt_83(d, ent->sfn);
    if (st->lfn_active && st->lfn_expect == 0u &&
        fat_lfn_checksum(d) == st->lfn_cksum && st->lfn_buf[0] != '\0') {
        fat_copy_name(ent->name, st->lfn_buf, FAT_MAX_NAME);
    } else {
        fat_copy_name(ent->name, ent->sfn, FAT_MAX_NAME);
    }
    ent->attr       = d[11];
    ent->first_clus = ((uint32_t)fat_rd16(d + 20) << 16) | fat_rd16(d + 26);
    ent->size       = (d[11] & 0x10u) ? 0u : fat_rd32(d + 28);
}

static int fat_sfn_exists(const fat_vol_t *vol, uint32_t dir_clus, const uint8_t n11[11])
{
    uint8_t sec[512];
    if (dir_clus == 0u && !vol->is_fat32) {
        for (uint32_t s = 0u; s < vol->root_secs; ++s) {
            if (fat_read_sec(vol, vol->root_lba + s, sec) != 0)
                return 0;
            for (uint32_t e = 0u; e < 16u; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) return 0;
                if (d[0] == 0xE5u || (d[11] & 0x08u) || d[11] == 0x0Fu) continue;
                if (fat_name_eq11(d, n11)) return 1;
            }
        }
        return 0;
    }

    uint32_t c = (dir_clus == 0u) ? vol->root_clus : dir_clus;
    uint32_t eoc = fat_eoc_min(vol);
    uint32_t guard = 0u;
    while (c >= 2u && c < eoc && guard < 256u) {
        uint32_t base = fat_clus_to_lba(vol, c);
        for (uint32_t s = 0u; s < vol->spc; ++s) {
            if (fat_read_sec(vol, base + s, sec) != 0)
                return 0;
            for (uint32_t e = 0u; e < 16u; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) return 0;
                if (d[0] == 0xE5u || (d[11] & 0x08u) || d[11] == 0x0Fu) continue;
                if (fat_name_eq11(d, n11)) return 1;
            }
        }
        c = fat_get_entry(vol, c);
        ++guard;
    }
    return 0;
}

static int fat_gen_short_name(const fat_vol_t *vol, uint32_t dir_clus,
                              const char *lfn, uint8_t out11[11])
{
    uint8_t base8[8];
    uint8_t ext3[3];
    for (int i = 0; i < 8; ++i) base8[i] = ' ';
    for (int i = 0; i < 3; ++i) ext3[i] = ' ';

    int last_dot = -1;
    for (int i = 0; lfn[i] != '\0'; ++i) {
        if (lfn[i] == '.')
            last_dot = i;
    }
    int base_end = (last_dot > 0) ? last_dot : 1024;
    int bi = 0;
    for (int i = 0; lfn[i] != '\0' && i < base_end && bi < 8; ++i) {
        char c = lfn[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c == ' ' || c == '.') continue;
        base8[bi++] = fat_valid_83_char(c) ? (uint8_t)c : (uint8_t)'_';
    }
    if (bi == 0)
        base8[bi++] = (uint8_t)'_';

    if (last_dot > 0) {
        int ei = 0;
        for (int i = last_dot + 1; lfn[i] != '\0' && ei < 3; ++i) {
            char c = lfn[i];
            if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if (c == ' ') continue;
            ext3[ei++] = fat_valid_83_char(c) ? (uint8_t)c : (uint8_t)'_';
        }
    }

    for (uint32_t n = 1u; n <= 999u; ++n) {
        char tail[6];
        int tp = 0;
        tail[tp++] = '~';
        if (n >= 100u) tail[tp++] = (char)('0' + (n / 100u) % 10u);
        if (n >= 10u)  tail[tp++] = (char)('0' + (n / 10u) % 10u);
        tail[tp++] = (char)('0' + (n % 10u));

        for (int i = 0; i < 8; ++i) out11[i] = ' ';
        for (int i = 0; i < 3; ++i) out11[8 + i] = ext3[i];

        int keep = 8 - tp;
        if (keep > bi) keep = bi;
        for (int i = 0; i < keep; ++i) out11[i] = base8[i];
        for (int i = 0; i < tp; ++i)   out11[keep + i] = (uint8_t)tail[i];

        if (!fat_sfn_exists(vol, dir_clus, out11))
            return 0;
    }
    return -1;
}

static int fat_locate_entry(const fat_vol_t *vol, uint32_t dir_clus, const char *name,
                            fat_dirent_t *out, uint32_t *sfn_lba, uint32_t *sfn_off,
                            uint32_t lfn_lbas[20], uint32_t lfn_offs[20], uint8_t *lfn_cnt_out)
{
    if (!vol || !vol->valid || !name || !name[0])
        return -1;

    fat_lfn_state_t st;
    fat_lfn_reset(&st);
    uint8_t sec[512];
    fat_dirent_t cur;

    if (dir_clus == 0u && !vol->is_fat32) {
        for (uint32_t s = 0u; s < vol->root_secs; ++s) {
            uint32_t lba = vol->root_lba + s;
            if (fat_read_sec(vol, lba, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) return -1;
                if (d[0] == 0xE5u) { fat_lfn_reset(&st); continue; }
                if (d[11] == 0x0Fu) { fat_lfn_feed(&st, d, lba, e * 32u); continue; }
                if (d[11] & 0x08u) { fat_lfn_reset(&st); continue; }
                fat_populate_dirent(&cur, d, &st);
                if (fat_str_icmp(cur.name, name) == 0 || fat_str_icmp(cur.sfn, name) == 0) {
                    if (out) *out = cur;
                    if (sfn_lba) *sfn_lba = lba;
                    if (sfn_off) *sfn_off = e * 32u;
                    if (lfn_cnt_out) {
                        uint8_t valid_lfn = (st.lfn_active && st.lfn_expect == 0u &&
                                             fat_lfn_checksum(d) == st.lfn_cksum) ? st.lfn_cnt : 0u;
                        *lfn_cnt_out = valid_lfn;
                        for (uint8_t i = 0u; i < valid_lfn; ++i) {
                            if (lfn_lbas) lfn_lbas[i] = st.lfn_lbas[i];
                            if (lfn_offs) lfn_offs[i] = st.lfn_offs[i];
                        }
                    }
                    return 0;
                }
                fat_lfn_reset(&st);
            }
        }
        return -1;
    }

    uint32_t c = (dir_clus == 0u) ? vol->root_clus : dir_clus;
    uint32_t eoc = fat_eoc_min(vol);
    uint32_t guard = 0u;
    while (c >= 2u && c < eoc && guard < 256u) {
        uint32_t base = fat_clus_to_lba(vol, c);
        for (uint32_t s = 0u; s < vol->spc; ++s) {
            uint32_t lba = base + s;
            if (fat_read_sec(vol, lba, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) return -1;
                if (d[0] == 0xE5u) { fat_lfn_reset(&st); continue; }
                if (d[11] == 0x0Fu) { fat_lfn_feed(&st, d, lba, e * 32u); continue; }
                if (d[11] & 0x08u) { fat_lfn_reset(&st); continue; }
                fat_populate_dirent(&cur, d, &st);
                if (fat_str_icmp(cur.name, name) == 0 || fat_str_icmp(cur.sfn, name) == 0) {
                    if (out) *out = cur;
                    if (sfn_lba) *sfn_lba = lba;
                    if (sfn_off) *sfn_off = e * 32u;
                    if (lfn_cnt_out) {
                        uint8_t valid_lfn = (st.lfn_active && st.lfn_expect == 0u &&
                                             fat_lfn_checksum(d) == st.lfn_cksum) ? st.lfn_cnt : 0u;
                        *lfn_cnt_out = valid_lfn;
                        for (uint8_t i = 0u; i < valid_lfn; ++i) {
                            if (lfn_lbas) lfn_lbas[i] = st.lfn_lbas[i];
                            if (lfn_offs) lfn_offs[i] = st.lfn_offs[i];
                        }
                    }
                    return 0;
                }
                fat_lfn_reset(&st);
            }
        }
        c = fat_get_entry(vol, c);
        ++guard;
    }
    return -1;
}

int fat_list_dir(const fat_vol_t *vol, uint32_t dir_clus, fat_dirent_t *out, uint16_t max_entries)
{
    if (!vol || !vol->valid || !out || max_entries == 0u)
        return -1;

    uint16_t count = 0u;
    uint8_t  sec[512];
    uint32_t done = 0u;
    fat_lfn_state_t st;
    fat_lfn_reset(&st);

    if (dir_clus == 0u && !vol->is_fat32) {
        for (uint32_t s = 0u; s < vol->root_secs && !done && count < max_entries; ++s) {
            uint32_t lba = vol->root_lba + s;
            if (fat_read_sec(vol, lba, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u && count < max_entries; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) { done = 1u; break; }
                if (d[0] == 0xE5u) { fat_lfn_reset(&st); continue; }
                if (d[11] == 0x0Fu) { fat_lfn_feed(&st, d, lba, e * 32u); continue; }
                if (d[11] & 0x08u) { fat_lfn_reset(&st); continue; }
                if (d[0] == '.' && (d[1] == ' ' || d[1] == '.')) { fat_lfn_reset(&st); continue; }
                fat_populate_dirent(&out[count], d, &st);
                fat_lfn_reset(&st);
                count++;
            }
        }
    } else {
        uint32_t c = (dir_clus == 0u) ? vol->root_clus : dir_clus;
        uint32_t eoc = fat_eoc_min(vol);
        uint32_t guard = 0u;
        while (!done && count < max_entries && c >= 2u && c < eoc && guard < 128u) {
            uint32_t base = fat_clus_to_lba(vol, c);
            for (uint32_t s = 0u; s < vol->spc && !done && count < max_entries; ++s) {
                uint32_t lba = base + s;
                if (fat_read_sec(vol, lba, sec) != 0)
                    return -1;
                for (uint32_t e = 0u; e < 16u && count < max_entries; ++e) {
                    const uint8_t *d = sec + e * 32u;
                    if (d[0] == 0x00u) { done = 1u; break; }
                    if (d[0] == 0xE5u) { fat_lfn_reset(&st); continue; }
                    if (d[11] == 0x0Fu) { fat_lfn_feed(&st, d, lba, e * 32u); continue; }
                    if (d[11] & 0x08u) { fat_lfn_reset(&st); continue; }
                    if (d[0] == '.' && (d[1] == ' ' || d[1] == '.')) { fat_lfn_reset(&st); continue; }
                    fat_populate_dirent(&out[count], d, &st);
                    fat_lfn_reset(&st);
                    count++;
                }
            }
            if (!done && count < max_entries)
                c = fat_get_entry(vol, c);
            ++guard;
        }
    }

    fat_sort_entries(out, count);
    return (int)count;
}

int fat_find_entry(const fat_vol_t *vol, uint32_t dir_clus, const char *name,
                   fat_dirent_t *out, uint32_t *entry_lba, uint32_t *entry_off)
{
    return fat_locate_entry(vol, dir_clus, name, out, entry_lba, entry_off, 0, 0, 0);
}

static int fat_find_free_dirent_run(fat_vol_t *vol, uint32_t dir_clus, uint8_t need,
                                    uint32_t slot_lbas[6], uint32_t slot_offs[6])
{
    if (need == 0u || need > 6u)
        return -1;
    uint8_t sec[512];
    uint8_t run = 0u;

    if (dir_clus == 0u && !vol->is_fat32) {
        for (uint32_t s = 0u; s < vol->root_secs; ++s) {
            uint32_t lba = vol->root_lba + s;
            if (fat_read_sec(vol, lba, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u; ++e) {
                uint8_t lead = sec[e * 32u];
                if (lead == 0x00u || lead == 0xE5u) {
                    slot_lbas[run] = lba;
                    slot_offs[run] = e * 32u;
                    if (++run == need)
                        return 0;
                } else {
                    run = 0u;
                }
            }
        }
        return -1;
    }

    uint32_t c = (dir_clus == 0u) ? vol->root_clus : dir_clus;
    uint32_t prev = 0u;
    uint32_t eoc = fat_eoc_min(vol);
    uint32_t guard = 0u;
    while (c >= 2u && c < eoc && guard < 256u) {
        uint32_t base = fat_clus_to_lba(vol, c);
        for (uint32_t s = 0u; s < vol->spc; ++s) {
            uint32_t lba = base + s;
            if (fat_read_sec(vol, lba, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u; ++e) {
                uint8_t lead = sec[e * 32u];
                if (lead == 0x00u || lead == 0xE5u) {
                    slot_lbas[run] = lba;
                    slot_offs[run] = e * 32u;
                    if (++run == need)
                        return 0;
                } else {
                    run = 0u;
                }
            }
        }
        prev = c;
        c = fat_get_entry(vol, c);
        ++guard;
    }

    /* Grow directory by 1 cluster (zeroed, contiguous with any trailing run) */
    uint32_t nc = fat_alloc_cluster(vol);
    if (nc == 0u)
        return -1;
    if (fat_zero_cluster(vol, nc) != 0 || fat_set_entry(vol, prev, nc) != 0) {
        (void)fat_set_entry(vol, nc, 0u);
        return -1;
    }
    uint32_t base = fat_clus_to_lba(vol, nc);
    for (uint32_t s = 0u; s < vol->spc; ++s) {
        for (uint32_t e = 0u; e < 16u; ++e) {
            slot_lbas[run] = base + s;
            slot_offs[run] = e * 32u;
            if (++run == need)
                return 0;
        }
    }
    return -1;
}

static int fat_write_raw_slot(const fat_vol_t *vol, uint32_t lba, uint32_t off, const uint8_t rec[32])
{
    uint8_t sec[512];
    if (fat_read_sec(vol, lba, sec) != 0)
        return -1;
    fat_copy(sec + off, rec, 32u);
    return fat_write_sec(vol, lba, sec);
}

static int fat_write_entry_with_lfn(fat_vol_t *vol, uint32_t dir_clus, const char *name,
                                    const uint8_t meta_tail[21], const uint8_t sfn11[11])
{
    uint8_t tmp11[11];
    uint8_t need_lfn = (uint8_t)fat_needs_lfn(name, tmp11);
    uint32_t len = 0u;
    while (name[len] != '\0') ++len;
    uint8_t num_lfn = need_lfn ? (uint8_t)((len + 12u) / 13u) : 0u;
    uint8_t need_slots = (uint8_t)(num_lfn + 1u);

    uint32_t slot_lbas[6], slot_offs[6];
    if (fat_find_free_dirent_run(vol, dir_clus, need_slots, slot_lbas, slot_offs) != 0)
        return -1;

    uint8_t cksum = fat_lfn_checksum(sfn11);
    uint8_t rec[32];
    for (uint8_t i = 0u; i < num_lfn; ++i) {
        uint8_t seq = (uint8_t)(num_lfn - i);
        uint8_t ord = (i == 0u) ? (uint8_t)(seq | 0x40u) : seq;
        fat_lfn_fill_entry(rec, ord, cksum, name, len, seq);
        if (fat_write_raw_slot(vol, slot_lbas[i], slot_offs[i], rec) != 0)
            return -1;
    }

    fat_copy(rec, sfn11, 11u);
    fat_copy(rec + 11u, meta_tail, 21u);
    return fat_write_raw_slot(vol, slot_lbas[num_lfn], slot_offs[num_lfn], rec);
}

static int fat_mark_slot_deleted(const fat_vol_t *vol, uint32_t lba, uint32_t off)
{
    uint8_t sec[512];
    if (fat_read_sec(vol, lba, sec) != 0)
        return -1;
    sec[off] = 0xE5u;
    return fat_write_sec(vol, lba, sec);
}

static int fat_build_sfn(const fat_vol_t *vol, uint32_t dir_clus, const char *name, uint8_t out11[11])
{
    if (!fat_needs_lfn(name, out11))
        return 0;
    /* Try uppercase 8.3 first if it fits cleanly (case-only LFN) and doesn't collide */
    if (fat_format_name_83(name, out11) == 0 && !fat_sfn_exists(vol, dir_clus, out11))
        return 0;
    return fat_gen_short_name(vol, dir_clus, name, out11);
}

static int fat_dir_is_empty(const fat_vol_t *vol, uint32_t dir_clus)
{
    uint8_t sec[512];
    uint32_t c = dir_clus;
    uint32_t eoc = fat_eoc_min(vol);
    uint32_t guard = 0u;
    while (c >= 2u && c < eoc && guard < 256u) {
        uint32_t base = fat_clus_to_lba(vol, c);
        for (uint32_t s = 0u; s < vol->spc; ++s) {
            if (fat_read_sec(vol, base + s, sec) != 0)
                return 0;
            for (uint32_t e = 0u; e < 16u; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) return 1;
                if (d[0] == 0xE5u || d[11] == 0x0Fu) continue;
                if (d[0] == '.' && (d[1] == ' ' || (d[1] == '.' && d[2] == ' '))) continue;
                return 0;
            }
        }
        c = fat_get_entry(vol, c);
        ++guard;
    }
    return 1;
}

int fat_mkdir(fat_vol_t *vol, uint32_t parent_clus, const char *name)
{
    uint8_t n11[11];
    if (!vol || !vol->valid || !fat_valid_lfn(name))
        return -1;
    if (fat_find_entry(vol, parent_clus, name, 0, 0, 0) == 0)
        return -1;
    if (fat_build_sfn(vol, parent_clus, name, n11) != 0)
        return -1;

    uint32_t nc = fat_alloc_cluster(vol);
    if (nc == 0u)
        return -1;
    if (fat_zero_cluster(vol, nc) != 0) {
        (void)fat_set_entry(vol, nc, 0u);
        return -1;
    }

    uint8_t sec[512];
    fat_zero(sec, 512u);
    static const uint8_t dot[11]    = {'.',' ',' ',' ',' ',' ',' ',' ',' ',' ',' '};
    static const uint8_t dotdot[11] = {'.','.',' ',' ',' ',' ',' ',' ',' ',' ',' '};
    fat_copy(sec + 0u, dot, 11u);
    sec[11] = 0x10u;
    fat_wr16(sec + 20, (uint16_t)(nc >> 16));
    fat_wr16(sec + 26, (uint16_t)(nc & 0xFFFFu));

    uint32_t par = (parent_clus == vol->root_clus && vol->is_fat32) ? 0u : parent_clus;
    fat_copy(sec + 32u, dotdot, 11u);
    sec[32u + 11u] = 0x10u;
    fat_wr16(sec + 32u + 20, (uint16_t)(par >> 16));
    fat_wr16(sec + 32u + 26, (uint16_t)(par & 0xFFFFu));

    if (fat_write_sec(vol, fat_clus_to_lba(vol, nc), sec) != 0) {
        (void)fat_set_entry(vol, nc, 0u);
        return -1;
    }

    uint8_t tail[21];
    fat_zero(tail, 21u);
    tail[0] = 0x10u;
    fat_wr16(tail + 9u, (uint16_t)(nc >> 16));
    fat_wr16(tail + 15u, (uint16_t)(nc & 0xFFFFu));
    if (fat_write_entry_with_lfn(vol, parent_clus, name, tail, n11) != 0) {
        (void)fat_set_entry(vol, nc, 0u);
        return -1;
    }
    return 0;
}

int fat_rename(fat_vol_t *vol, uint32_t dir_clus, const char *old_name, const char *new_name)
{
    uint8_t n11[11];
    uint32_t old_lba = 0u, old_off = 0u;
    uint32_t old_lfn_lbas[20], old_lfn_offs[20];
    uint8_t old_lfn_cnt = 0u;

    if (!vol || !vol->valid || !fat_valid_lfn(new_name))
        return -1;
    if (fat_locate_entry(vol, dir_clus, old_name, 0, &old_lba, &old_off,
                         old_lfn_lbas, old_lfn_offs, &old_lfn_cnt) != 0)
        return -1;

    uint32_t col_lba = 0u, col_off = 0u;
    if (fat_locate_entry(vol, dir_clus, new_name, 0, &col_lba, &col_off, 0, 0, 0) == 0) {
        if (col_lba != old_lba || col_off != old_off)
            return -1;
    }

    uint8_t sec[512];
    if (fat_read_sec(vol, old_lba, sec) != 0)
        return -1;
    uint8_t tail[21];
    fat_copy(tail, sec + old_off + 11u, 21u);

    if (fat_build_sfn(vol, dir_clus, new_name, n11) != 0)
        return -1;
    if (fat_write_entry_with_lfn(vol, dir_clus, new_name, tail, n11) != 0)
        return -1;

    for (uint8_t i = 0u; i < old_lfn_cnt; ++i)
        (void)fat_mark_slot_deleted(vol, old_lfn_lbas[i], old_lfn_offs[i]);
    return fat_mark_slot_deleted(vol, old_lba, old_off);
}

int fat_delete(fat_vol_t *vol, uint32_t dir_clus, const char *name)
{
    fat_dirent_t ent;
    uint32_t lba = 0u, off = 0u;
    uint32_t lfn_lbas[20], lfn_offs[20];
    uint8_t lfn_cnt = 0u;
    if (!vol || !vol->valid)
        return -1;
    if (fat_locate_entry(vol, dir_clus, name, &ent, &lba, &off, lfn_lbas, lfn_offs, &lfn_cnt) != 0)
        return -1;
    if ((ent.attr & 0x10u) != 0u && !fat_dir_is_empty(vol, ent.first_clus))
        return -1;
    if (ent.first_clus >= 2u)
        fat_free_chain(vol, ent.first_clus);
    for (uint8_t i = 0u; i < lfn_cnt; ++i)
        (void)fat_mark_slot_deleted(vol, lfn_lbas[i], lfn_offs[i]);
    return fat_mark_slot_deleted(vol, lba, off);
}

int fat_create_or_replace_file(fat_vol_t *vol, uint32_t dir_clus, const char *name,
                               uint32_t size, uint32_t *first_clus_out)
{
    uint8_t n11[11];
    if (!vol || !vol->valid || !first_clus_out || !fat_valid_lfn(name))
        return -1;

    fat_dirent_t existing;
    if (fat_find_entry(vol, dir_clus, name, &existing, 0, 0) == 0) {
        if (existing.attr & 0x10u)
            return -1;
        if (fat_delete(vol, dir_clus, name) != 0)
            return -1;
    }

    if (fat_build_sfn(vol, dir_clus, name, n11) != 0)
        return -1;

    uint32_t clus_bytes = (uint32_t)vol->spc * 512u;
    uint32_t need_clus = (size + clus_bytes - 1u) / clus_bytes;
    uint32_t first = 0u;
    if (fat_alloc_chain(vol, need_clus, &first) != 0)
        return -1;

    uint8_t tail[21];
    fat_zero(tail, 21u);
    tail[0] = 0x20u;
    fat_wr16(tail + 9u, (uint16_t)(first >> 16));
    fat_wr16(tail + 15u, (uint16_t)(first & 0xFFFFu));
    fat_wr32(tail + 17u, size);
    if (fat_write_entry_with_lfn(vol, dir_clus, name, tail, n11) != 0) {
        if (first != 0u) fat_free_chain(vol, first);
        return -1;
    }
    *first_clus_out = first;
    return 0;
}

static uint32_t fat_seek_clus(const fat_vol_t *vol, uint32_t first_clus, uint32_t skip)
{
    uint32_t c = first_clus;
    uint32_t eoc = fat_eoc_min(vol);
    for (uint32_t i = 0u; i < skip && c >= 2u && c < eoc; ++i)
        c = fat_get_entry(vol, c);
    return (c >= 2u && c < eoc) ? c : 0u;
}

int fat_file_read_range(const fat_vol_t *vol, uint32_t first_clus, uint32_t file_size,
                        uint32_t byte_off, uint8_t *dst, uint32_t len)
{
    if (!vol || !vol->valid || !dst || byte_off > file_size || len > (file_size - byte_off))
        return -1;
    if (len == 0u)
        return 0;
    uint32_t clus_bytes = (uint32_t)vol->spc * 512u;
    uint32_t c = fat_seek_clus(vol, first_clus, byte_off / clus_bytes);
    if (c == 0u)
        return -1;
    uint32_t in_clus = byte_off % clus_bytes;
    uint32_t rem = len;
    uint32_t out_off = 0u;
    uint8_t sec[512];

    while (rem > 0u) {
        uint32_t sec_idx = in_clus >> 9;
        uint32_t sec_off = in_clus & 511u;
        uint32_t take = 512u - sec_off;
        if (take > rem) take = rem;
        uint32_t lba = fat_clus_to_lba(vol, c) + sec_idx;
        if (sec_off == 0u && take == 512u) {
            if (fat_read_sec(vol, lba, dst + out_off) != 0) return -1;
        } else {
            if (fat_read_sec(vol, lba, sec) != 0) return -1;
            fat_copy(dst + out_off, sec + sec_off, take);
        }
        out_off += take;
        rem -= take;
        in_clus += take;
        if (rem > 0u && in_clus >= clus_bytes) {
            in_clus = 0u;
            c = fat_get_entry(vol, c);
            if (c < 2u || c >= fat_eoc_min(vol)) return -1;
        }
    }
    return 0;
}

int fat_file_write_range(const fat_vol_t *vol, uint32_t first_clus, uint32_t file_size,
                         uint32_t byte_off, const uint8_t *src, uint32_t len)
{
    if (!vol || !vol->valid || !src || byte_off > file_size || len > (file_size - byte_off))
        return -1;
    if (len == 0u)
        return 0;
    uint32_t clus_bytes = (uint32_t)vol->spc * 512u;
    uint32_t c = fat_seek_clus(vol, first_clus, byte_off / clus_bytes);
    if (c == 0u)
        return -1;
    uint32_t in_clus = byte_off % clus_bytes;
    uint32_t rem = len;
    uint32_t in_off = 0u;
    uint8_t sec[512];

    while (rem > 0u) {
        uint32_t sec_idx = in_clus >> 9;
        uint32_t sec_off = in_clus & 511u;
        uint32_t take = 512u - sec_off;
        if (take > rem) take = rem;
        uint32_t lba = fat_clus_to_lba(vol, c) + sec_idx;
        if (sec_off == 0u && take == 512u) {
            if (fat_write_sec(vol, lba, src + in_off) != 0) return -1;
        } else {
            if (fat_read_sec(vol, lba, sec) != 0) return -1;
            fat_copy(sec + sec_off, src + in_off, take);
            if (fat_write_sec(vol, lba, sec) != 0) return -1;
        }
        in_off += take;
        rem -= take;
        in_clus += take;
        if (rem > 0u && in_clus >= clus_bytes) {
            in_clus = 0u;
            c = fat_get_entry(vol, c);
            if (c < 2u || c >= fat_eoc_min(vol)) return -1;
        }
    }
    return 0;
}

int fat_copy_file(const fat_vol_t *src_vol, const fat_dirent_t *src_ent,
                  fat_vol_t *dst_vol, uint32_t dst_dir_clus, const char *dst_name,
                  fat_progress_fn prog)
{
    if (!src_vol || !src_ent || !dst_vol || !dst_name)
        return -1;
    uint32_t dst_first = 0u;
    if (fat_create_or_replace_file(dst_vol, dst_dir_clus, dst_name, src_ent->size, &dst_first) != 0)
        return -1;

    uint8_t buf[512];
    uint32_t off = 0u;
    uint32_t rem = src_ent->size;
    while (rem > 0u) {
        uint32_t take = (rem > 512u) ? 512u : rem;
        if (fat_file_read_range(src_vol, src_ent->first_clus, src_ent->size, off, buf, take) != 0)
            return -1;
        if (fat_file_write_range(dst_vol, dst_first, src_ent->size, off, buf, take) != 0)
            return -1;
        off += take;
        rem -= take;
        if (prog && ((off & 0x3FFFu) == 0u || rem == 0u))
            prog(off, src_ent->size);
    }
    return 0;
}

int fat_create_disk_image(fat_vol_t *vol, uint32_t dir_clus, const char *name,
                          uint32_t total_secs, uint8_t img_type,
                          fat_progress_fn prog, uint32_t *first_clus_out)
{
    if (!vol || !vol->valid || total_secs == 0u || total_secs > 131072u || !fat_valid_lfn(name))
        return -1;
    if (img_type == FAT_IMG_FLOPPY_720K && total_secs != 1440u)
        return -1;
    if (img_type == FAT_IMG_SASI_FAT16 && total_secs < 4096u)
        return -1;

    uint32_t first_clus = 0u;
    if (fat_create_or_replace_file(vol, dir_clus, name, total_secs * 512u, &first_clus) != 0)
        return -1;

    uint32_t spc = 4u, spf = 0u, part_secs = 0u;
    if (img_type == FAT_IMG_SASI_FAT16) {
        part_secs = total_secs - 1u;
        uint32_t root_secs = 32u;
        for (uint32_t try_spc = 4u; try_spc <= 64u; try_spc <<= 1) {
            uint32_t data_est = (part_secs > 1u + root_secs) ? (part_secs - 1u - root_secs) : 0u;
            uint32_t try_clus = data_est / try_spc;
            if (try_clus <= 65500u) {
                spc = try_spc;
                spf = ((try_clus + 2u) * 2u + 511u) >> 9;
                uint32_t meta = 1u + 2u * spf + root_secs;
                uint32_t real_clus = (part_secs > meta) ? ((part_secs - meta) / spc) : 0u;
                spf = ((real_clus + 2u) * 2u + 511u) >> 9;
                if (real_clus <= 65500u)
                    break;
            }
        }
        if (spf == 0u)
            return -1;
    }

    uint8_t zero_sec[512];
    uint8_t sec[512];
    fat_zero(zero_sec, 512u);

    uint32_t c = first_clus;
    uint32_t eoc = fat_eoc_min(vol);
    uint32_t in_clus_sec = 0u;
    uint32_t clus_lba = fat_clus_to_lba(vol, c);

    for (uint32_t s = 0u; s < total_secs; ++s) {
        if (c < 2u || c >= eoc)
            return -1;

        const uint8_t *src = zero_sec;
        if (img_type == FAT_IMG_FLOPPY_720K) {
            if (s == 0u) {
                fat_zero(sec, 512u);
                sec[0] = 0xEBu; sec[1] = 0x3Cu; sec[2] = 0x90u;
                static const uint8_t oem[8] = {'N','I','M','B','U','S','P','R'};
                fat_copy(sec + 3u, oem, 8u);
                fat_wr16(sec + 11u, 512u);
                sec[13] = 2u;
                fat_wr16(sec + 14u, 1u);
                sec[16] = 2u;
                fat_wr16(sec + 17u, 112u);
                fat_wr16(sec + 19u, 1440u);
                sec[21] = 0xF9u;
                fat_wr16(sec + 22u, 3u);
                fat_wr16(sec + 24u, 9u);
                fat_wr16(sec + 26u, 2u);
                sec[38] = 0x29u;
                fat_wr32(sec + 39u, 0x20260720u);
                static const uint8_t lbl[11] = {'B','L','A','N','K','7','2','0',' ',' ',' '};
                fat_copy(sec + 43u, lbl, 11u);
                static const uint8_t fst[8] = {'F','A','T','1','2',' ',' ',' '};
                fat_copy(sec + 54u, fst, 8u);
                sec[510] = 0x55u;
                sec[511] = 0xAAu;
                src = sec;
            } else if (s == 1u || s == 4u) {
                fat_zero(sec, 512u);
                sec[0] = 0xF9u; sec[1] = 0xFFu; sec[2] = 0xFFu;
                src = sec;
            }
        } else if (img_type == FAT_IMG_SASI_FAT16) {
            if (s == 0u) {
                fat_zero(sec, 512u);
                uint8_t *pe = sec + 0x1BEu;
                pe[0] = 0x80u;
                pe[1] = 0u; pe[2] = 2u; pe[3] = 0u;
                pe[4] = (part_secs > 65535u) ? 0x06u : 0x04u;
                pe[5] = 3u; pe[6] = 17u; pe[7] = 0xFEu;
                fat_wr32(pe + 8u, 1u);
                fat_wr32(pe + 12u, part_secs);
                sec[510] = 0x55u;
                sec[511] = 0xAAu;
                src = sec;
            } else if (s == 1u) {
                fat_zero(sec, 512u);
                sec[0] = 0xEBu; sec[1] = 0x3Cu; sec[2] = 0x90u;
                static const uint8_t oem[8] = {'N','I','M','B','U','S','P','R'};
                fat_copy(sec + 3u, oem, 8u);
                fat_wr16(sec + 11u, 512u);
                sec[13] = (uint8_t)spc;
                fat_wr16(sec + 14u, 1u);
                sec[16] = 2u;
                fat_wr16(sec + 17u, 512u);
                if (part_secs <= 65535u) {
                    fat_wr16(sec + 19u, (uint16_t)part_secs);
                } else {
                    fat_wr16(sec + 19u, 0u);
                    fat_wr32(sec + 32u, part_secs);
                }
                sec[21] = 0xF8u;
                fat_wr16(sec + 22u, (uint16_t)spf);
                fat_wr16(sec + 24u, 17u);
                fat_wr16(sec + 26u, 4u);
                fat_wr32(sec + 28u, 1u);
                sec[38] = 0x29u;
                fat_wr32(sec + 39u, 0x20260720u);
                static const uint8_t lbl[11] = {'N','I','M','B','U','S','H','D',' ',' ',' '};
                fat_copy(sec + 43u, lbl, 11u);
                static const uint8_t fst[8] = {'F','A','T','1','6',' ',' ',' '};
                fat_copy(sec + 54u, fst, 8u);
                sec[510] = 0x55u;
                sec[511] = 0xAAu;
                src = sec;
            } else if (s == 2u || s == (2u + spf)) {
                fat_zero(sec, 512u);
                sec[0] = 0xF8u; sec[1] = 0xFFu; sec[2] = 0xFFu; sec[3] = 0xFFu;
                src = sec;
            }
        }

        if (fat_write_sec(vol, clus_lba + in_clus_sec, src) != 0)
            return -1;

        if (prog && (((s + 1u) & 63u) == 0u || (s + 1u) == total_secs))
            prog(s + 1u, total_secs);

        if (++in_clus_sec >= vol->spc && (s + 1u) < total_secs) {
            in_clus_sec = 0u;
            c = fat_get_entry(vol, c);
            clus_lba = fat_clus_to_lba(vol, c);
        }
    }

    if (first_clus_out)
        *first_clus_out = first_clus;
    return 0;
}

static void fat_make_label11(const char *label, uint8_t out11[11])
{
    for (int i = 0; i < 11; ++i)
        out11[i] = ' ';
    if (!label)
        return;
    int p = 0;
    for (int i = 0; label[i] != '\0' && p < 11; ++i) {
        char c = label[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c == ' ' || fat_valid_83_char(c))
            out11[p++] = (uint8_t)c;
    }
}

int fat_format_volume_dev(const fat_blkdev_t *io, uint8_t use_fat32,
                          const char *label, fat_progress_fn prog)
{
    if (!io || !io->read_sec || !io->write_sec || !io->get_sectors)
        return -1;
    fat_cache_invalidate();
    uint32_t total_secs = io->get_sectors();
    uint32_t part_lba = (total_secs >= 8192u) ? 2048u : 63u;
    if (total_secs <= part_lba + 256u)
        return -1;
    uint32_t part_secs = total_secs - part_lba;
    if (!use_fat32 && part_secs > 4194303u)
        part_secs = 4194303u;

    uint8_t  lbl11[11];
    fat_make_label11(label, lbl11);

    uint8_t  sec[512];
    uint32_t spc = 1u, rsvd = 1u, nfats = 2u, root_ent = 0u, root_secs = 0u, fat_sz = 0u;
    uint32_t clusters = 0u;

    if (use_fat32) {
        rsvd = 32u;
        uint32_t found = 0u;
        for (uint32_t try_spc = 64u; try_spc >= 1u; try_spc >>= 1) {
            uint32_t tmp1 = part_secs - rsvd;
            uint32_t tmp2 = (256u * try_spc + nfats) / 2u;
            uint32_t fsz  = (tmp1 + tmp2 - 1u) / tmp2;
            if (part_secs <= rsvd + nfats * fsz)
                continue;
            uint32_t dsec = part_secs - rsvd - nfats * fsz;
            uint32_t cl   = dsec / try_spc;
            if (cl >= 65525u && cl < 0x0FFFFFF0u) {
                spc = try_spc;
                fat_sz = fsz;
                clusters = cl;
                found = 1u;
                break;
            }
        }
        if (!found)
            return -1;
    } else {
        rsvd = 1u;
        root_ent = 512u;
        root_secs = 32u;
        uint32_t found = 0u;
        for (uint32_t try_spc = 1u; try_spc <= 64u; try_spc <<= 1) {
            if (part_secs <= rsvd + root_secs + 16u)
                return -1;
            uint32_t approx_d = part_secs - rsvd - root_secs;
            uint32_t fsz = ((approx_d / try_spc) + 2u + 255u) / 256u;
            if (part_secs <= rsvd + root_secs + nfats * fsz)
                continue;
            uint32_t dsec = part_secs - rsvd - root_secs - nfats * fsz;
            uint32_t cl = dsec / try_spc;
            if (cl >= 4085u && cl <= 65524u) {
                spc = try_spc;
                fat_sz = fsz;
                clusters = cl;
                found = 1u;
                break;
            }
        }
        if (!found)
            return -1;
    }

    /* 1. Write MBR at LBA 0 */
    fat_zero(sec, 512u);
    sec[446 + 4] = use_fat32 ? 0x0Cu : ((part_secs > 65535u) ? 0x06u : 0x04u);
    sec[446 + 1] = 1u; sec[446 + 2] = 1u; sec[446 + 3] = 0u;
    sec[446 + 5] = 0xFEu; sec[446 + 6] = 0xFFu; sec[446 + 7] = 0xFFu;
    fat_wr32(sec + 446 + 8, part_lba);
    fat_wr32(sec + 446 + 12, part_secs);
    sec[510] = 0x55u;
    sec[511] = 0xAAu;
    if (io->write_sec(0u, sec) != 0)
        return -1;

    /* 2. Write VBR (+ backup VBR & FSInfo for FAT32) */
    fat_zero(sec, 512u);
    sec[0] = 0xEBu; sec[1] = use_fat32 ? 0x58u : 0x3Cu; sec[2] = 0x90u;
    static const uint8_t oem[8] = {'N','I','M','B','U','S','P','R'};
    fat_copy(sec + 3, oem, 8u);
    fat_wr16(sec + 11, 512u);
    sec[13] = (uint8_t)spc;
    fat_wr16(sec + 14, (uint16_t)rsvd);
    sec[16] = (uint8_t)nfats;
    fat_wr16(sec + 17, (uint16_t)root_ent);
    if (!use_fat32 && part_secs <= 65535u)
        fat_wr16(sec + 19, (uint16_t)part_secs);
    else
        fat_wr32(sec + 32, part_secs);
    sec[21] = 0xF8u;
    fat_wr16(sec + 24, 63u);
    fat_wr16(sec + 26, 255u);
    fat_wr32(sec + 28, part_lba);
    if (use_fat32) {
        fat_wr32(sec + 36, fat_sz);
        fat_wr32(sec + 44, 2u); /* root_clus */
        fat_wr16(sec + 48, 1u); /* FSInfo */
        fat_wr16(sec + 50, 6u); /* backup VBR */
        sec[64] = 0x80u;
        sec[66] = 0x29u;
        fat_wr32(sec + 67, 0x20261229u);
        fat_copy(sec + 71, lbl11, 11u);
        static const uint8_t fst32[8] = {'F','A','T','3','2',' ',' ',' '};
        fat_copy(sec + 82, fst32, 8u);
    } else {
        fat_wr16(sec + 22, (uint16_t)fat_sz);
        sec[36] = 0x80u;
        sec[38] = 0x29u;
        fat_wr32(sec + 39, 0x20261229u);
        fat_copy(sec + 43, lbl11, 11u);
        static const uint8_t fst16[8] = {'F','A','T','1','6',' ',' ',' '};
        fat_copy(sec + 54, fst16, 8u);
    }
    sec[510] = 0x55u;
    sec[511] = 0xAAu;
    if (io->write_sec(part_lba, sec) != 0)
        return -1;
    if (use_fat32 && io->write_sec(part_lba + 6u, sec) != 0)
        return -1;

    if (use_fat32) {
        fat_zero(sec, 512u);
        fat_wr32(sec + 0, 0x41615252u);
        fat_wr32(sec + 484, 0x61417272u);
        fat_wr32(sec + 488, clusters > 1u ? (clusters - 1u) : 0u);
        fat_wr32(sec + 492, 3u);
        fat_wr32(sec + 508, 0xAA550000u);
        if (io->write_sec(part_lba + 1u, sec) != 0)
            return -1;
        if (io->write_sec(part_lba + 7u, sec) != 0)
            return -1;
    }

    /* 3. Zero FAT1, FAT2, and Root Dir */
    uint32_t fat_lba = part_lba + rsvd;
    uint32_t root_clear = use_fat32 ? spc : root_secs;
    uint32_t total_clear = nfats * fat_sz + root_clear;
    uint32_t done = 0u;
    fat_zero(sec, 512u);
    for (uint32_t i = 0u; i < total_clear; ++i) {
        if (io->write_sec(fat_lba + i, sec) != 0)
            return -1;
        ++done;
        if (prog && ((done & 31u) == 0u || done == total_clear))
            prog(done, total_clear);
    }

    /* 4. Write initial FAT media entries */
    fat_zero(sec, 512u);
    if (use_fat32) {
        fat_wr32(sec + 0, 0x0FFFFFF8u);
        fat_wr32(sec + 4, 0x0FFFFFFFu);
        fat_wr32(sec + 8, 0x0FFFFFFFu); /* Root cluster 2 EOC */
    } else {
        fat_wr16(sec + 0, 0xFFF8u);
        fat_wr16(sec + 2, 0xFFFFu);
    }
    for (uint32_t f = 0u; f < nfats; ++f) {
        if (io->write_sec(fat_lba + f * fat_sz, sec) != 0)
            return -1;
    }

    /* 5. Write volume label entry in root dir if provided */
    if (label && label[0] != '\0') {
        fat_zero(sec, 512u);
        fat_copy(sec, lbl11, 11u);
        sec[11] = 0x08u; /* Volume label */
        uint32_t root_lba = fat_lba + nfats * fat_sz;
        if (io->write_sec(root_lba, sec) != 0)
            return -1;
    }

    return 0;
}

#ifndef FAT_FS_HOST_TEST
static fat_blkdev_t fat_make_blkdev(fat_dev_t dev)
{
    fat_blkdev_t io;
    if (dev == FAT_DEV_USB) {
        io.read_sec    = usb_msc_read_sector;
        io.write_sec   = usb_msc_write_sector;
        io.get_sectors = usb_msc_get_sectors;
    } else {
        io.read_sec    = sd_card_read_sector;
        io.write_sec   = sd_card_write_sector;
        io.get_sectors = sd_card_get_sectors;
    }
    return io;
}

int fat_mount(fat_vol_t *vol, fat_dev_t dev)
{
    if ((dev == FAT_DEV_SD && !g_pn.sd_ok) || (dev == FAT_DEV_USB && !g_pn.usb_msc_ok))
        return -1;
    fat_blkdev_t io = fat_make_blkdev(dev);
    return fat_mount_dev(vol, dev, &io);
}

int fat_format_volume(fat_dev_t dev, uint8_t use_fat32,
                      const char *label, fat_progress_fn prog)
{
    if ((dev == FAT_DEV_SD && !g_pn.sd_ok) || (dev == FAT_DEV_USB && !g_pn.usb_msc_ok))
        return -1;
    fat_blkdev_t io = fat_make_blkdev(dev);
    return fat_format_volume_dev(&io, use_fat32, label, prog);
}

int fat_read_file_to_addr(const fat_vol_t *vol, uint32_t first_clus, uint32_t fsize,
                          uint32_t dst_addr, uint32_t max_bytes)
{
    if (!vol || !vol->valid || fsize == 0u || fsize > max_bytes || first_clus < 2u)
        return -1;
    uint32_t rem = fsize;
    uint32_t dst = dst_addr;
    uint32_t c   = first_clus;
    uint32_t eoc = fat_eoc_min(vol);
    uint8_t  sec[512] __attribute__((aligned(4)));

    while (rem > 0u && c >= 2u && c < eoc) {
        uint32_t base = fat_clus_to_lba(vol, c);
        for (uint32_t s = 0u; s < vol->spc && rem > 0u; ++s) {
            if (fat_read_sec(vol, base + s, sec) != 0)
                return -1;
            uint32_t take = (rem > 512u) ? 512u : rem;
            ddr_copy_to_ddr(dst, sec, take);
            dst += take;
            rem -= take;
        }
        if (rem > 0u)
            c = fat_get_entry(vol, c);
    }
    return (rem == 0u) ? 0 : -1;
}

int fat_write_file_from_addr(const fat_vol_t *vol, uint32_t first_clus, uint32_t fsize,
                             uint32_t src_addr)
{
    if (!vol || !vol->valid || fsize == 0u || first_clus < 2u)
        return -1;
    uint32_t rem = fsize;
    uint32_t src = src_addr;
    uint32_t c   = first_clus;
    uint32_t eoc = fat_eoc_min(vol);
    uint8_t  sec[512] __attribute__((aligned(4)));

    while (rem > 0u && c >= 2u && c < eoc) {
        uint32_t base = fat_clus_to_lba(vol, c);
        for (uint32_t s = 0u; s < vol->spc && rem > 0u; ++s) {
            uint32_t take = (rem > 512u) ? 512u : rem;
            ddr_copy_from_ddr(sec, src, take);
            if (fat_write_sec(vol, base + s, sec) != 0)
                return -1;
            src += take;
            rem -= take;
        }
        if (rem > 0u)
            c = fat_get_entry(vol, c);
    }
    return (rem == 0u) ? 0 : -1;
}
#endif
