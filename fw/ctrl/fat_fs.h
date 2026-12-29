/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Modular FAT16/FAT32 Filesystem Browser (Phase 1: Read-Only) */

#ifndef NIMBUSPRIME_FAT_FS_H
#define NIMBUSPRIME_FAT_FS_H

#include <stdint.h>

typedef enum {
    FAT_DEV_SD  = 0,
    FAT_DEV_USB = 1
} fat_dev_t;

typedef struct {
    char     name[13];   /* 8.3 uppercase null-terminated name */
    uint8_t  attr;       /* 0x10 = directory */
    uint32_t first_clus; /* Starting cluster */
    uint32_t size;       /* File size in bytes (0 for dirs) */
} fat_dirent_t;

typedef struct {
    uint8_t   valid;
    uint8_t   is_fat32;
    uint8_t   spc;
    uint8_t   nfats;
    fat_dev_t dev;
    uint32_t  part_lba;
    uint32_t  fat_lba;
    uint32_t  fat_sz;
    uint32_t  root_lba;
    uint32_t  root_secs;
    uint32_t  data_lba;
    uint32_t  root_clus;
    uint32_t  total_secs;
    uint32_t  total_clus;
} fat_vol_t;

int fat_mount(fat_vol_t *vol, fat_dev_t dev);
int fat_list_dir(const fat_vol_t *vol, uint32_t dir_clus, fat_dirent_t *out, uint16_t max_entries);
int fat_read_file_to_addr(const fat_vol_t *vol, uint32_t first_clus, uint32_t fsize,
                          uint32_t dst_addr, uint32_t max_bytes);

#endif
