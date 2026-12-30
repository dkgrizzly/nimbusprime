/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Modular FAT16/FAT32 Filesystem (Read/Write, Copy, & Format) */

#ifndef NIMBUSPRIME_FAT_FS_H
#define NIMBUSPRIME_FAT_FS_H

#include <stdint.h>

typedef enum {
    FAT_DEV_SD  = 0,
    FAT_DEV_USB = 1
} fat_dev_t;

typedef struct {
    int      (*read_sec)(uint32_t lba, uint8_t *dst512);
    int      (*write_sec)(uint32_t lba, const uint8_t *src512);
    uint32_t (*get_sectors)(void);
} fat_blkdev_t;

typedef void (*fat_progress_fn)(uint32_t done, uint32_t total);

#define FAT_MAX_NAME 64u

typedef struct {
    char     name[FAT_MAX_NAME]; /* Display name: VFAT LFN if present, else 8.3 */
    char     sfn[13];            /* Canonical 8.3 short name (always populated) */
    uint8_t  attr;               /* 0x10 = directory */
    uint32_t first_clus;         /* Starting cluster */
    uint32_t size;               /* File size in bytes (0 for dirs) */
} fat_dirent_t;

typedef struct {
    uint8_t      valid;
    uint8_t      is_fat32;
    uint8_t      spc;
    uint8_t      nfats;
    fat_dev_t    dev;
    fat_blkdev_t io;
    uint32_t     part_lba;
    uint32_t     fat_lba;
    uint32_t     fat_sz;
    uint32_t     root_lba;
    uint32_t     root_secs;
    uint32_t     data_lba;
    uint32_t     root_clus;
    uint32_t     total_secs;
    uint32_t     total_clus;
    uint32_t     alloc_hint;
} fat_vol_t;

int fat_format_name_83(const char *in, uint8_t out11[11]);
int fat_mount_dev(fat_vol_t *vol, fat_dev_t dev, const fat_blkdev_t *io);
int fat_list_dir(const fat_vol_t *vol, uint32_t dir_clus, fat_dirent_t *out, uint16_t max_entries);
int fat_find_entry(const fat_vol_t *vol, uint32_t dir_clus, const char *name,
                   fat_dirent_t *out, uint32_t *entry_lba, uint32_t *entry_off);
int fat_mkdir(fat_vol_t *vol, uint32_t parent_clus, const char *name);
int fat_rename(fat_vol_t *vol, uint32_t dir_clus, const char *old_name, const char *new_name);
int fat_delete(fat_vol_t *vol, uint32_t dir_clus, const char *name);
int fat_create_or_replace_file(fat_vol_t *vol, uint32_t dir_clus, const char *name,
                               uint32_t size, uint32_t *first_clus_out);
uint32_t fat_cluster_lba(const fat_vol_t *vol, uint32_t clus);
uint32_t fat_next_cluster(const fat_vol_t *vol, uint32_t clus);
int fat_file_read_range(const fat_vol_t *vol, uint32_t first_clus, uint32_t file_size,
                        uint32_t byte_off, uint8_t *dst, uint32_t len);
int fat_file_write_range(const fat_vol_t *vol, uint32_t first_clus, uint32_t file_size,
                         uint32_t byte_off, const uint8_t *src, uint32_t len);
#define FAT_IMG_RAW          0u
#define FAT_IMG_FLOPPY_720K  1u
#define FAT_IMG_SASI_FAT16   2u

int fat_copy_file(const fat_vol_t *src_vol, const fat_dirent_t *src_ent,
                  fat_vol_t *dst_vol, uint32_t dst_dir_clus, const char *dst_name,
                  fat_progress_fn prog);
int fat_create_disk_image(fat_vol_t *vol, uint32_t dir_clus, const char *name,
                          uint32_t total_secs, uint8_t img_type,
                          fat_progress_fn prog, uint32_t *first_clus_out);
int fat_format_volume_dev(const fat_blkdev_t *io, uint8_t use_fat32,
                          const char *label, fat_progress_fn prog);

#ifndef FAT_FS_HOST_TEST
int fat_mount(fat_vol_t *vol, fat_dev_t dev);
int fat_format_volume(fat_dev_t dev, uint8_t use_fat32,
                      const char *label, fat_progress_fn prog);
int fat_read_file_to_addr(const fat_vol_t *vol, uint32_t first_clus, uint32_t fsize,
                          uint32_t dst_addr, uint32_t max_bytes);
int fat_write_file_from_addr(const fat_vol_t *vol, uint32_t first_clus, uint32_t fsize,
                             uint32_t src_addr);
#endif

#endif
