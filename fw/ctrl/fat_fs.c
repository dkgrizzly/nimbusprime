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

static int fat_write_sec(const fat_vol_t *vol, uint32_t lba, const uint8_t *src512)
{
    if (!vol || !vol->io.write_sec || !src512)
        return -1;
    return vol->io.write_sec(lba, src512);
}

static uint32_t fat_clus_to_lba(const fat_vol_t *vol, uint32_t clus)
{
    return vol->data_lba + (clus - 2u) * (uint32_t)vol->spc;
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
    uint8_t sec[512];
    uint32_t off = vol->is_fat32 ? (clus * 4u) : (clus * 2u);
    if (fat_read_sec(vol, vol->fat_lba + (off >> 9), sec) != 0)
        return 0xFFFFFFFFu;
    if (vol->is_fat32)
        return fat_rd32(sec + (off & 511u)) & 0x0FFFFFFFu;
    return (uint32_t)fat_rd16(sec + (off & 511u));
}

static int fat_set_entry(const fat_vol_t *vol, uint32_t clus, uint32_t val)
{
    uint8_t sec[512];
    uint32_t off = vol->is_fat32 ? (clus * 4u) : (clus * 2u);
    uint32_t rel_sec = off >> 9;
    uint32_t boff = off & 511u;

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
    uint8_t sec[512];
    uint32_t cached_sec = 0xFFFFFFFFu;

    for (uint32_t pass = 0u; pass < 2u; ++pass) {
        uint32_t lo = (pass == 0u) ? start : 2u;
        uint32_t hi = (pass == 0u) ? max_c : start;
        for (uint32_t c = lo; c < hi; ++c) {
            uint32_t off = vol->is_fat32 ? (c * 4u) : (c * 2u);
            uint32_t rel = off >> 9;
            if (rel != cached_sec) {
                if (fat_read_sec(vol, vol->fat_lba + rel, sec) != 0)
                    return 0u;
                cached_sec = rel;
            }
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

static int fat_str_cmp(const char *a, const char *b)
{
    for (int i = 0; i < 13; ++i) {
        if (a[i] != b[i])
            return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
        if (a[i] == '\0')
            return 0;
    }
    return 0;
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
            else if (kdir == jdir && fat_str_cmp(key.name, arr[j].name) < 0)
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

int fat_list_dir(const fat_vol_t *vol, uint32_t dir_clus, fat_dirent_t *out, uint16_t max_entries)
{
    if (!vol || !vol->valid || !out || max_entries == 0u)
        return -1;

    uint16_t count = 0u;
    uint8_t  sec[512];
    uint32_t done = 0u;

    if (dir_clus == 0u && !vol->is_fat32) {
        for (uint32_t s = 0u; s < vol->root_secs && !done && count < max_entries; ++s) {
            if (fat_read_sec(vol, vol->root_lba + s, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u && count < max_entries; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) { done = 1u; break; }
                if (d[0] == 0xE5u || (d[11] & 0x08u) || d[11] == 0x0Fu) continue;
                if (d[0] == '.' && (d[1] == ' ' || d[1] == '.')) continue;
                fat_fmt_83(d, out[count].name);
                out[count].attr       = d[11];
                out[count].first_clus = ((uint32_t)fat_rd16(d + 20) << 16) | fat_rd16(d + 26);
                out[count].size       = (d[11] & 0x10u) ? 0u : fat_rd32(d + 28);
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
                if (fat_read_sec(vol, base + s, sec) != 0)
                    return -1;
                for (uint32_t e = 0u; e < 16u && count < max_entries; ++e) {
                    const uint8_t *d = sec + e * 32u;
                    if (d[0] == 0x00u) { done = 1u; break; }
                    if (d[0] == 0xE5u || (d[11] & 0x08u) || d[11] == 0x0Fu) continue;
                    if (d[0] == '.' && (d[1] == ' ' || d[1] == '.')) continue;
                    fat_fmt_83(d, out[count].name);
                    out[count].attr       = d[11];
                    out[count].first_clus = ((uint32_t)fat_rd16(d + 20) << 16) | fat_rd16(d + 26);
                    out[count].size       = (d[11] & 0x10u) ? 0u : fat_rd32(d + 28);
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
    uint8_t n11[11];
    if (!vol || !vol->valid || fat_format_name_83(name, n11) != 0)
        return -1;

    uint8_t sec[512];
    if (dir_clus == 0u && !vol->is_fat32) {
        for (uint32_t s = 0u; s < vol->root_secs; ++s) {
            uint32_t lba = vol->root_lba + s;
            if (fat_read_sec(vol, lba, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) return -1;
                if (d[0] == 0xE5u || (d[11] & 0x08u) || d[11] == 0x0Fu) continue;
                if (fat_name_eq11(d, n11)) {
                    if (out) {
                        fat_fmt_83(d, out->name);
                        out->attr       = d[11];
                        out->first_clus = ((uint32_t)fat_rd16(d + 20) << 16) | fat_rd16(d + 26);
                        out->size       = (d[11] & 0x10u) ? 0u : fat_rd32(d + 28);
                    }
                    if (entry_lba) *entry_lba = lba;
                    if (entry_off) *entry_off = e * 32u;
                    return 0;
                }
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
                if (d[0] == 0xE5u || (d[11] & 0x08u) || d[11] == 0x0Fu) continue;
                if (fat_name_eq11(d, n11)) {
                    if (out) {
                        fat_fmt_83(d, out->name);
                        out->attr       = d[11];
                        out->first_clus = ((uint32_t)fat_rd16(d + 20) << 16) | fat_rd16(d + 26);
                        out->size       = (d[11] & 0x10u) ? 0u : fat_rd32(d + 28);
                    }
                    if (entry_lba) *entry_lba = lba;
                    if (entry_off) *entry_off = e * 32u;
                    return 0;
                }
            }
        }
        c = fat_get_entry(vol, c);
        ++guard;
    }
    return -1;
}

static int fat_find_free_dirent(fat_vol_t *vol, uint32_t dir_clus,
                                uint32_t *out_lba, uint32_t *out_off)
{
    uint8_t sec[512];
    if (dir_clus == 0u && !vol->is_fat32) {
        for (uint32_t s = 0u; s < vol->root_secs; ++s) {
            uint32_t lba = vol->root_lba + s;
            if (fat_read_sec(vol, lba, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u; ++e) {
                uint8_t lead = sec[e * 32u];
                if (lead == 0x00u || lead == 0xE5u) {
                    *out_lba = lba;
                    *out_off = e * 32u;
                    return 0;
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
                    *out_lba = lba;
                    *out_off = e * 32u;
                    return 0;
                }
            }
        }
        prev = c;
        c = fat_get_entry(vol, c);
        ++guard;
    }

    /* Grow directory by 1 cluster */
    uint32_t nc = fat_alloc_cluster(vol);
    if (nc == 0u)
        return -1;
    if (fat_zero_cluster(vol, nc) != 0 || fat_set_entry(vol, prev, nc) != 0) {
        (void)fat_set_entry(vol, nc, 0u);
        return -1;
    }
    *out_lba = fat_clus_to_lba(vol, nc);
    *out_off = 0u;
    return 0;
}

static int fat_write_dirent(const fat_vol_t *vol, uint32_t lba, uint32_t off,
                            const uint8_t n11[11], uint8_t attr, uint32_t clus, uint32_t size)
{
    uint8_t sec[512];
    if (fat_read_sec(vol, lba, sec) != 0)
        return -1;
    uint8_t *d = sec + off;
    fat_zero(d, 32u);
    fat_copy(d, n11, 11u);
    d[11] = attr;
    fat_wr16(d + 20, (uint16_t)(clus >> 16));
    fat_wr16(d + 26, (uint16_t)(clus & 0xFFFFu));
    fat_wr32(d + 28, size);
    return fat_write_sec(vol, lba, sec);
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
    if (!vol || !vol->valid || fat_format_name_83(name, n11) != 0)
        return -1;
    if (fat_find_entry(vol, parent_clus, name, 0, 0, 0) == 0)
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

    uint32_t lba = 0u, off = 0u;
    if (fat_find_free_dirent(vol, parent_clus, &lba, &off) != 0) {
        (void)fat_set_entry(vol, nc, 0u);
        return -1;
    }
    if (fat_write_dirent(vol, lba, off, n11, 0x10u, nc, 0u) != 0) {
        (void)fat_set_entry(vol, nc, 0u);
        return -1;
    }
    return 0;
}

int fat_rename(fat_vol_t *vol, uint32_t dir_clus, const char *old_name, const char *new_name)
{
    uint8_t n11[11];
    uint32_t lba = 0u, off = 0u;
    if (!vol || !vol->valid || fat_format_name_83(new_name, n11) != 0)
        return -1;
    if (fat_find_entry(vol, dir_clus, old_name, 0, &lba, &off) != 0)
        return -1;
    if (fat_find_entry(vol, dir_clus, new_name, 0, 0, 0) == 0)
        return -1;
    uint8_t sec[512];
    if (fat_read_sec(vol, lba, sec) != 0)
        return -1;
    fat_copy(sec + off, n11, 11u);
    return fat_write_sec(vol, lba, sec);
}

int fat_delete(fat_vol_t *vol, uint32_t dir_clus, const char *name)
{
    fat_dirent_t ent;
    uint32_t lba = 0u, off = 0u;
    if (!vol || !vol->valid)
        return -1;
    if (fat_find_entry(vol, dir_clus, name, &ent, &lba, &off) != 0)
        return -1;
    if ((ent.attr & 0x10u) != 0u && !fat_dir_is_empty(vol, ent.first_clus))
        return -1;
    if (ent.first_clus >= 2u)
        fat_free_chain(vol, ent.first_clus);
    uint8_t sec[512];
    if (fat_read_sec(vol, lba, sec) != 0)
        return -1;
    sec[off] = 0xE5u;
    return fat_write_sec(vol, lba, sec);
}

int fat_create_or_replace_file(fat_vol_t *vol, uint32_t dir_clus, const char *name,
                               uint32_t size, uint32_t *first_clus_out)
{
    uint8_t n11[11];
    if (!vol || !vol->valid || !first_clus_out || fat_format_name_83(name, n11) != 0)
        return -1;

    fat_dirent_t existing;
    if (fat_find_entry(vol, dir_clus, name, &existing, 0, 0) == 0) {
        if (existing.attr & 0x10u)
            return -1;
        if (fat_delete(vol, dir_clus, name) != 0)
            return -1;
    }

    uint32_t clus_bytes = (uint32_t)vol->spc * 512u;
    uint32_t need_clus = (size + clus_bytes - 1u) / clus_bytes;
    uint32_t first = 0u;
    if (fat_alloc_chain(vol, need_clus, &first) != 0)
        return -1;

    uint32_t lba = 0u, off = 0u;
    if (fat_find_free_dirent(vol, dir_clus, &lba, &off) != 0) {
        if (first != 0u) fat_free_chain(vol, first);
        return -1;
    }
    if (fat_write_dirent(vol, lba, off, n11, 0x20u, first, size) != 0) {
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
    uint8_t  sec[512];

    while (rem > 0u && c >= 2u && c < eoc) {
        uint32_t base = fat_clus_to_lba(vol, c);
        for (uint32_t s = 0u; s < vol->spc && rem > 0u; ++s) {
            if (fat_read_sec(vol, base + s, sec) != 0)
                return -1;
            uint32_t take = (rem > 512u) ? 512u : rem;
            uint32_t words = (take + 3u) >> 2;
            for (uint32_t w = 0u; w < words; ++w)
                REG32(dst + (w << 2)) = fat_rd32(sec + (w << 2));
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
    uint8_t  sec[512];

    while (rem > 0u && c >= 2u && c < eoc) {
        uint32_t base = fat_clus_to_lba(vol, c);
        for (uint32_t s = 0u; s < vol->spc && rem > 0u; ++s) {
            uint32_t take = (rem > 512u) ? 512u : rem;
            uint32_t words = (take + 3u) >> 2;
            for (uint32_t w = 0u; w < words; ++w)
                fat_wr32(sec + (w << 2), REG32(src + (w << 2)));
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
