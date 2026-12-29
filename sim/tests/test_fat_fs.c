/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host unit test for NimbusPrime FAT16/FAT32 R/W, copy, and format engine */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../fw/ctrl/fat_fs.h"

#define SD_SECS   32768u  /* 16 MB for FAT16 */
#define USB_SECS  131072u /* 64 MB for FAT32 */

static uint8_t *g_sd_buf  = NULL;
static uint8_t *g_usb_buf = NULL;
static uint32_t g_prog_calls = 0u;

static int sd_rd(uint32_t lba, uint8_t *dst)
{
    if (lba >= SD_SECS) return -1;
    memcpy(dst, g_sd_buf + (size_t)lba * 512u, 512u);
    return 0;
}
static int sd_wr(uint32_t lba, const uint8_t *src)
{
    if (lba >= SD_SECS) return -1;
    memcpy(g_sd_buf + (size_t)lba * 512u, src, 512u);
    return 0;
}
static uint32_t sd_secs(void) { return SD_SECS; }

static int usb_rd(uint32_t lba, uint8_t *dst)
{
    if (lba >= USB_SECS) return -1;
    memcpy(dst, g_usb_buf + (size_t)lba * 512u, 512u);
    return 0;
}
static int usb_wr(uint32_t lba, const uint8_t *src)
{
    if (lba >= USB_SECS) return -1;
    memcpy(g_usb_buf + (size_t)lba * 512u, src, 512u);
    return 0;
}
static uint32_t usb_secs(void) { return USB_SECS; }

static void on_prog(uint32_t done, uint32_t total)
{
    assert(done <= total);
    g_prog_calls++;
}

int main(void)
{
    g_sd_buf  = (uint8_t *)calloc(SD_SECS, 512u);
    g_usb_buf = (uint8_t *)calloc(USB_SECS, 512u);
    assert(g_sd_buf && g_usb_buf);

    fat_blkdev_t sd_io  = { sd_rd, sd_wr, sd_secs };
    fat_blkdev_t usb_io = { usb_rd, usb_wr, usb_secs };

    /* 1. Validate 8.3 name formatter */
    uint8_t n11[11];
    assert(fat_format_name_83("welcome.img", n11) == 0);
    assert(memcmp(n11, "WELCOME IMG", 11) == 0);
    assert(fat_format_name_83("bad/name.img", n11) != 0);
    assert(fat_format_name_83("toolongname.img", n11) != 0);

    /* 2. Format 16 MB SD as FAT16 */
    g_prog_calls = 0u;
    assert(fat_format_volume_dev(&sd_io, 0u, "NIMBUSSD", on_prog) == 0);
    assert(g_prog_calls > 0u);

    fat_vol_t sd;
    assert(fat_mount_dev(&sd, FAT_DEV_SD, &sd_io) == 0);
    assert(sd.is_fat32 == 0u);
    assert(sd.total_clus >= 4085u && sd.total_clus <= 65524u);

    /* 3. Format 64 MB USB as FAT32 */
    g_prog_calls = 0u;
    assert(fat_format_volume_dev(&usb_io, 1u, "NIMBUSUSB", on_prog) == 0);
    assert(g_prog_calls > 0u);

    fat_vol_t usb;
    assert(fat_mount_dev(&usb, FAT_DEV_USB, &usb_io) == 0);
    assert(usb.is_fat32 == 1u);
    assert(usb.total_clus >= 65525u);

    /* 4. Directory ops on FAT16 SD */
    assert(fat_mkdir(&sd, 0u, "DISKS") == 0);
    assert(fat_mkdir(&sd, 0u, "DISKS") != 0); /* Duplicate rejected */

    fat_dirent_t ents[16];
    int n = fat_list_dir(&sd, 0u, ents, 16u);
    assert(n == 1 && (ents[0].attr & 0x10u) && strcmp(ents[0].name, "DISKS") == 0);
    uint32_t sd_disks_clus = ents[0].first_clus;

    /* 5. Multi-cluster file write + unaligned (+13 B PCM) write-back test */
    uint32_t fsize = 13u + 16384u;
    uint32_t fclus = 0u;
    assert(fat_create_or_replace_file(&sd, sd_disks_clus, "TEST.IMG", fsize, &fclus) == 0);

    uint8_t *pat = (uint8_t *)malloc(fsize);
    uint8_t *chk = (uint8_t *)malloc(fsize);
    assert(pat && chk);
    memcpy(pat, "PCM\0\x01\x02\x03\x04\x05\x06\x07\x08\x09", 13u);
    for (uint32_t i = 13u; i < fsize; ++i)
        pat[i] = (uint8_t)((i * 37u + 11u) & 0xFFu);
    assert(fat_file_write_range(&sd, fclus, fsize, 0u, pat, fsize) == 0);

    /* Non-empty directory delete must fail */
    assert(fat_delete(&sd, 0u, "DISKS") != 0);

    /* Overwrite sector 2 at unaligned offset +13 */
    uint8_t patch[512];
    for (int i = 0; i < 512; ++i)
        patch[i] = (uint8_t)(i ^ 0xA5);
    assert(fat_file_write_range(&sd, fclus, fsize, 13u + 1024u, patch, 512u) == 0);
    memcpy(pat + 13u + 1024u, patch, 512u);

    assert(fat_file_read_range(&sd, fclus, fsize, 0u, chk, fsize) == 0);
    assert(memcmp(pat, chk, fsize) == 0);

    /* 6. Rename & cross-device copy (FAT16 SD -> FAT32 USB) */
    assert(fat_rename(&sd, sd_disks_clus, "TEST.IMG", "COPYME.IMG") == 0);
    fat_dirent_t src_ent;
    assert(fat_find_entry(&sd, sd_disks_clus, "COPYME.IMG", &src_ent, NULL, NULL) == 0);

    assert(fat_mkdir(&usb, 0u, "BACKUP") == 0);
    fat_dirent_t bdir;
    assert(fat_find_entry(&usb, 0u, "BACKUP", &bdir, NULL, NULL) == 0);

    g_prog_calls = 0u;
    assert(fat_copy_file(&sd, &src_ent, &usb, bdir.first_clus, "FROM_SD.IMG", on_prog) == 0);
    assert(g_prog_calls > 0u);

    fat_dirent_t usb_ent;
    assert(fat_find_entry(&usb, bdir.first_clus, "FROM_SD.IMG", &usb_ent, NULL, NULL) == 0);
    assert(usb_ent.size == fsize);
    memset(chk, 0, fsize);
    assert(fat_file_read_range(&usb, usb_ent.first_clus, usb_ent.size, 0u, chk, fsize) == 0);
    assert(memcmp(pat, chk, fsize) == 0);

    /* 7. Delete file then empty dir on SD */
    assert(fat_delete(&sd, sd_disks_clus, "COPYME.IMG") == 0);
    assert(fat_delete(&sd, 0u, "DISKS") == 0);
    assert(fat_list_dir(&sd, 0u, ents, 16u) == 0);

    /* 8. Cross-device copy back (FAT32 USB -> FAT16 SD) & verify */
    assert(fat_copy_file(&usb, &usb_ent, &sd, 0u, "BACK.IMG", on_prog) == 0);
    fat_dirent_t back_ent;
    assert(fat_find_entry(&sd, 0u, "BACK.IMG", &back_ent, NULL, NULL) == 0);
    memset(chk, 0, fsize);
    assert(fat_file_read_range(&sd, back_ent.first_clus, back_ent.size, 0u, chk, fsize) == 0);
    assert(memcmp(pat, chk, fsize) == 0);

    free(pat);
    free(chk);
    free(g_sd_buf);
    free(g_usb_buf);
    printf("PASS: test_fat_fs (FAT16/FAT32 format, mkdir, R/W, unaligned PCM+13, rename, delete, SD<->USB copy)\n");
    return 0;
}
