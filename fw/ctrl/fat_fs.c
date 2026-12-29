/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Modular FAT16/FAT32 Filesystem Browser (MicroSD & USB MSC) */

#include "fat_fs.h"
#include "regs.h"

static uint16_t fat_rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t fat_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int fat_read_sec(const fat_vol_t *vol, uint32_t lba, uint8_t *dst512)
{
    if (!vol || !dst512)
        return -1;
    return (vol->dev == FAT_DEV_USB) ? usb_msc_read_sector(lba, dst512)
                                     : sd_card_read_sector(lba, dst512);
}

static uint32_t fat_clus_to_lba(const fat_vol_t *vol, uint32_t clus)
{
    return vol->data_lba + (clus - 2u) * (uint32_t)vol->spc;
}

static uint32_t fat_next_clus(const fat_vol_t *vol, uint32_t clus)
{
    uint8_t sec[512];
    uint32_t off = vol->is_fat32 ? (clus * 4u) : (clus * 2u);
    if (fat_read_sec(vol, vol->fat_lba + (off >> 9), sec) != 0)
        return 0xFFFFFFFFu;
    if (vol->is_fat32)
        return fat_rd32(sec + (off & 511u)) & 0x0FFFFFFFu;
    return (uint32_t)fat_rd16(sec + (off & 511u));
}

static uint32_t fat_eoc(const fat_vol_t *vol)
{
    return vol->is_fat32 ? 0x0FFFFFF8u : 0xFFF8u;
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

int fat_mount(fat_vol_t *vol, fat_dev_t dev)
{
    if (!vol)
        return -1;
    vol->valid = 0u;
    vol->dev   = dev;
    if ((dev == FAT_DEV_SD && !g_pn.sd_ok) || (dev == FAT_DEV_USB && !g_pn.usb_msc_ok))
        return -1;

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
        /* FAT16 fixed root directory */
        for (uint32_t s = 0u; s < vol->root_secs && !done && count < max_entries; ++s) {
            if (fat_read_sec(vol, vol->root_lba + s, sec) != 0)
                return -1;
            for (uint32_t e = 0u; e < 16u && count < max_entries; ++e) {
                const uint8_t *d = sec + e * 32u;
                if (d[0] == 0x00u) {
                    done = 1u;
                    break;
                }
                if (d[0] == 0xE5u || (d[11] & 0x08u) || d[11] == 0x0Fu)
                    continue;
                if (d[0] == '.' && (d[1] == ' ' || d[1] == '.'))
                    continue;
                fat_fmt_83(d, out[count].name);
                out[count].attr       = d[11];
                out[count].first_clus = ((uint32_t)fat_rd16(d + 20) << 16) | fat_rd16(d + 26);
                out[count].size       = (d[11] & 0x10u) ? 0u : fat_rd32(d + 28);
                count++;
            }
        }
    } else {
        /* FAT32 root or any subdirectory cluster chain */
        uint32_t c = (dir_clus == 0u) ? vol->root_clus : dir_clus;
        uint32_t eoc = fat_eoc(vol);
        uint32_t guard = 0u;
        while (!done && count < max_entries && c >= 2u && c < eoc && guard < 128u) {
            uint32_t base = fat_clus_to_lba(vol, c);
            for (uint32_t s = 0u; s < vol->spc && !done && count < max_entries; ++s) {
                if (fat_read_sec(vol, base + s, sec) != 0)
                    return -1;
                for (uint32_t e = 0u; e < 16u && count < max_entries; ++e) {
                    const uint8_t *d = sec + e * 32u;
                    if (d[0] == 0x00u) {
                        done = 1u;
                        break;
                    }
                    if (d[0] == 0xE5u || (d[11] & 0x08u) || d[11] == 0x0Fu)
                        continue;
                    if (d[0] == '.' && (d[1] == ' ' || d[1] == '.'))
                        continue;
                    fat_fmt_83(d, out[count].name);
                    out[count].attr       = d[11];
                    out[count].first_clus = ((uint32_t)fat_rd16(d + 20) << 16) | fat_rd16(d + 26);
                    out[count].size       = (d[11] & 0x10u) ? 0u : fat_rd32(d + 28);
                    count++;
                }
            }
            if (!done && count < max_entries)
                c = fat_next_clus(vol, c);
            ++guard;
        }
    }

    fat_sort_entries(out, count);
    return (int)count;
}

int fat_read_file_to_addr(const fat_vol_t *vol, uint32_t first_clus, uint32_t fsize,
                          uint32_t dst_addr, uint32_t max_bytes)
{
    if (!vol || !vol->valid || fsize == 0u || fsize > max_bytes || first_clus < 2u)
        return -1;
    uint32_t rem = fsize;
    uint32_t dst = dst_addr;
    uint32_t c   = first_clus;
    uint32_t eoc = fat_eoc(vol);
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
            c = fat_next_clus(vol, c);
    }
    return (rem == 0u) ? 0 : -1;
}
