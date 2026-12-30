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
static const fat_vol_t *g_img_vol = NULL;
static uint32_t g_img_clus = 0u;
static uint32_t g_img_secs = 0u;

static int img_rd(uint32_t lba, uint8_t *dst)
{
    if (!g_img_vol || lba >= g_img_secs) return -1;
    return fat_file_read_range(g_img_vol, g_img_clus, g_img_secs * 512u, lba * 512u, dst, 512u);
}
static int img_wr(uint32_t lba, const uint8_t *src)
{
    if (!g_img_vol || lba >= g_img_secs) return -1;
    return fat_file_write_range(g_img_vol, g_img_clus, g_img_secs * 512u, lba * 512u, src, 512u);
}
static uint32_t img_secs(void) { return g_img_secs; }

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

    /* 9. VFAT Long Filename (LFN) tests on FAT16 SD & FAT32 USB */
    const char *lfn_dir = "RM Nimbus Disk Images (1989)";
    assert(fat_mkdir(&sd, 0u, lfn_dir) == 0);
    assert(fat_mkdir(&sd, 0u, lfn_dir) != 0); /* Duplicate rejected */

    fat_dirent_t ldir;
    assert(fat_find_entry(&sd, 0u, "rm nimbus disk images (1989)", &ldir, NULL, NULL) == 0);
    assert((ldir.attr & 0x10u) != 0u);
    assert(strcmp(ldir.name, lfn_dir) == 0);
    assert(strchr(ldir.sfn, '~') != NULL);
    /* Lookup by generated 8.3 SFN must also work */
    fat_dirent_t ldir_sfn;
    assert(fat_find_entry(&sd, 0u, ldir.sfn, &ldir_sfn, NULL, NULL) == 0);
    assert(ldir_sfn.first_clus == ldir.first_clus);

    /* Colliding LFNs must produce distinct ~1/~2 SFNs */
    const char *lf1 = "Welcome Disk Version 1.32f.img";
    const char *lf2 = "Welcome Disk Version 1.40d.img";
    uint32_t c1 = 0u, c2 = 0u;
    assert(fat_create_or_replace_file(&sd, ldir.first_clus, lf1, 512u, &c1) == 0);
    assert(fat_create_or_replace_file(&sd, ldir.first_clus, lf2, 512u, &c2) == 0);
    uint8_t b1[512], b2[512], br[512];
    memset(b1, 0x31, 512u);
    memset(b2, 0x42, 512u);
    assert(fat_file_write_range(&sd, c1, 512u, 0u, b1, 512u) == 0);
    assert(fat_file_write_range(&sd, c2, 512u, 0u, b2, 512u) == 0);

    fat_dirent_t e1, e2;
    assert(fat_find_entry(&sd, ldir.first_clus, lf1, &e1, NULL, NULL) == 0);
    assert(fat_find_entry(&sd, ldir.first_clus, lf2, &e2, NULL, NULL) == 0);
    assert(strcmp(e1.name, lf1) == 0 && strcmp(e2.name, lf2) == 0);
    assert(strcmp(e1.sfn, e2.sfn) != 0);
    assert(fat_file_read_range(&sd, e1.first_clus, 512u, 0u, br, 512u) == 0 && memcmp(br, b1, 512u) == 0);
    assert(fat_file_read_range(&sd, e2.first_clus, 512u, 0u, br, 512u) == 0 && memcmp(br, b2, 512u) == 0);

    /* Force sector-boundary-spanning LFN chain (15 dummy entries -> sector 0 slot 15 -> sector 1) */
    for (int i = 0; i < 12; ++i) {
        char dn[16];
        snprintf(dn, sizeof(dn), "PAD%02d.IMG", i);
        uint32_t dc = 0u;
        assert(fat_create_or_replace_file(&sd, ldir.first_clus, dn, 0u, &dc) == 0);
    }
    const char *span_name = "Boundary Spanning Long Filename Image Test.img";
    uint32_t cs = 0u;
    assert(fat_create_or_replace_file(&sd, ldir.first_clus, span_name, 512u, &cs) == 0);
    assert(fat_file_write_range(&sd, cs, 512u, 0u, b1, 512u) == 0);

    fat_dirent_t es;
    assert(fat_find_entry(&sd, ldir.first_clus, span_name, &es, NULL, NULL) == 0);
    assert(strcmp(es.name, span_name) == 0);

    /* Cross-device copy preserving LFN (FAT16 SD -> FAT32 USB -> FAT16 SD) */
    assert(fat_copy_file(&sd, &es, &usb, bdir.first_clus, es.name, on_prog) == 0);
    fat_dirent_t eu;
    assert(fat_find_entry(&usb, bdir.first_clus, span_name, &eu, NULL, NULL) == 0);
    assert(strcmp(eu.name, span_name) == 0);
    assert(fat_file_read_range(&usb, eu.first_clus, 512u, 0u, br, 512u) == 0 && memcmp(br, b1, 512u) == 0);

    /* Rename LFN -> LFN -> 8.3 -> LFN, then delete everything and verify empty */
    const char *ren_lfn = "Renamed Long Filename Disk Image.img";
    assert(fat_rename(&sd, ldir.first_clus, span_name, ren_lfn) == 0);
    assert(fat_find_entry(&sd, ldir.first_clus, span_name, NULL, NULL, NULL) != 0);
    assert(fat_find_entry(&sd, ldir.first_clus, ren_lfn, &es, NULL, NULL) == 0);
    assert(strcmp(es.name, ren_lfn) == 0);
    assert(fat_rename(&sd, ldir.first_clus, ren_lfn, "SHORT.IMG") == 0);
    assert(fat_find_entry(&sd, ldir.first_clus, "SHORT.IMG", &es, NULL, NULL) == 0);
    assert(strcmp(es.name, "SHORT.IMG") == 0 && strcmp(es.sfn, "SHORT.IMG") == 0);
    assert(fat_rename(&sd, ldir.first_clus, "SHORT.IMG", "Back To Long Name Again.img") == 0);
    assert(fat_delete(&sd, ldir.first_clus, "Back To Long Name Again.img") == 0);
    assert(fat_delete(&sd, ldir.first_clus, lf1) == 0);
    assert(fat_delete(&sd, ldir.first_clus, lf2) == 0);
    for (int i = 0; i < 12; ++i) {
        char dn[16];
        snprintf(dn, sizeof(dn), "PAD%02d.IMG", i);
        assert(fat_delete(&sd, ldir.first_clus, dn) == 0);
    }
    assert(fat_list_dir(&sd, ldir.first_clus, ents, 16u) == 0);
    assert(fat_delete(&sd, 0u, lfn_dir) == 0);
    assert(fat_find_entry(&sd, 0u, lfn_dir, NULL, NULL, NULL) != 0);

    /* 10. Create blank floppy (FAT12 + raw) & SASI HD (10 MB FAT16) images */
    uint32_t flp_clus = 0u, raw_clus = 0u, sasi_clus = 0u;
    g_prog_calls = 0u;
    assert(fat_create_disk_image(&sd, 0u, "New Blank Floppy 720K.img", 1440u,
                                 FAT_IMG_FLOPPY_720K, on_prog, &flp_clus) == 0);
    assert(g_prog_calls > 0u);
    fat_dirent_t fi;
    assert(fat_find_entry(&sd, 0u, "New Blank Floppy 720K.img", &fi, NULL, NULL) == 0);
    assert(fi.size == 737280u);
    uint8_t s0[512];
    assert(fat_file_read_range(&sd, flp_clus, fi.size, 0u, s0, 512u) == 0);
    assert(s0[21] == 0xF9u && s0[510] == 0x55u && s0[511] == 0xAAu);
    assert((s0[19] | (s0[20] << 8)) == 1440);
    assert(fat_file_read_range(&sd, flp_clus, fi.size, 512u, s0, 512u) == 0);
    assert(s0[0] == 0xF9u && s0[1] == 0xFFu && s0[2] == 0xFFu);
    assert(fat_file_read_range(&sd, flp_clus, fi.size, 4u * 512u, s0, 512u) == 0);
    assert(s0[0] == 0xF9u && s0[1] == 0xFFu && s0[2] == 0xFFu);
    assert(fat_file_read_range(&sd, flp_clus, fi.size, 14u * 512u, s0, 512u) == 0);
    for (int i = 0; i < 512; ++i) assert(s0[i] == 0u);

    assert(fat_create_disk_image(&sd, 0u, "Raw Blank Floppy.img", 1440u,
                                 FAT_IMG_RAW, NULL, &raw_clus) == 0);
    assert(fat_find_entry(&sd, 0u, "Raw Blank Floppy.img", &fi, NULL, NULL) == 0);
    assert(fi.size == 737280u);
    assert(fat_file_read_range(&sd, raw_clus, fi.size, 0u, s0, 512u) == 0);
    for (int i = 0; i < 512; ++i) assert(s0[i] == 0u);

    g_prog_calls = 0u;
    assert(fat_create_disk_image(&usb, 0u, "New SASI 10MB HD.img", 20480u,
                                 FAT_IMG_SASI_FAT16, on_prog, &sasi_clus) == 0);
    assert(g_prog_calls > 0u);
    assert(fat_find_entry(&usb, 0u, "New SASI 10MB HD.img", &fi, NULL, NULL) == 0);
    assert(fi.size == 20480u * 512u);

    /* Recursively mount the created 10 MB SASI FAT16 image file */
    g_img_vol  = &usb;
    g_img_clus = sasi_clus;
    g_img_secs = 20480u;
    fat_blkdev_t img_io = { img_rd, img_wr, img_secs };
    fat_vol_t sasi_vol;
    assert(fat_mount_dev(&sasi_vol, FAT_DEV_USB, &img_io) == 0);
    assert(sasi_vol.is_fat32 == 0u);
    assert(sasi_vol.total_clus >= 4085u && sasi_vol.total_clus <= 65524u);

    /* 11. Verify fat_cluster_lba(), fat_next_cluster(), and FAT cache invalidation */
    assert(fat_cluster_lba(&sd, flp_clus) == sd.data_lba + (flp_clus - 2u) * (uint32_t)sd.spc);
    uint32_t walked = 0u;
    uint32_t cur_c = flp_clus;
    while (cur_c >= 2u && walked < 2048u) {
        ++walked;
        cur_c = fat_next_cluster(&sd, cur_c);
    }
    uint32_t exp_clus = (737280u + ((uint32_t)sd.spc * 512u) - 1u) / ((uint32_t)sd.spc * 512u);
    assert(walked == exp_clus);
    /* Deleting the file must invalidate the FAT read cache immediately */
    assert(fat_delete(&sd, 0u, "New Blank Floppy 720K.img") == 0);
    assert(fat_next_cluster(&sd, flp_clus) == 0u);

    free(pat);
    free(chk);
    free(g_sd_buf);
    free(g_usb_buf);
    printf("PASS: test_fat_fs (FAT16/FAT32 format, LFN/SFN, cluster cache, blank floppy/SASI images, mkdir, R/W, unaligned PCM+13, rename, delete, SD<->USB copy)\n");
    return 0;
}
