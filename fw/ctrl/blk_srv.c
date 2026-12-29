/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus Block Server: WD2793 Floppy (DDR2 PCM/Raw) & 64 MB DDR2 SASI RAMDisk
 * Supports:
 *   - Mode 0 (default): 2 x 32 MB LUNs (LUN 0 @ +0x0000_0000, LUN 1 @ +0x0200_0000,
 *     65535 sectors each for MS-DOS 3.10C FAT16 compatibility)
 *   - Mode 1:           1 x 64 MB LUN 0 (131072 sectors for MS-DOS 3.31+ / raw SASI) */

#include "fat_fs.h"
#include "regs.h"

#define WB_IDLE_FLUSH_US 1500000u /* 1.5 s write idle before lazy flush */
#define WB_MAX_PER_POLL  4u

typedef struct {
    uint8_t   valid;
    uint8_t   dev;
    uint8_t   hdr_off;
    uint8_t   err;
    fat_vol_t vol;
    uint32_t  first_clus;
    uint32_t  file_size;
    uint32_t  dirty_cnt;
    uint32_t  last_wr_us;
    uint32_t  scan_idx;
} wb_slot_t;

static uint32_t  sasi_cur_base;
static uint32_t  sasi_cur_lba;
static uint32_t  sasi_lun_secs;
static uint32_t  sasi_rem_blks;
static uint8_t   sasi_is_write;
static uint8_t   sasi_discard_write;
static uint8_t   sasi_sense_key;
static uint32_t  sasi_custom_lun0_secs;

static wb_slot_t g_wb[3]; /* 0=A:, 1=B:, 2=SASI */
static uint8_t   g_wb_flp_bm[2][180];
static uint8_t   g_wb_sasi_bm[16384];

static uint8_t *wb_bm_ptr(uint8_t slot)
{
    return (slot < 2u) ? g_wb_flp_bm[slot] : g_wb_sasi_bm;
}

static uint32_t wb_bm_secs(uint8_t slot)
{
    return (slot < 2u) ? 1440u : g_pn.sasi_sectors;
}

static void wb_set_dirty_flag(uint8_t slot, uint8_t val)
{
    if (slot < 2u)
        g_pn.drv_dirty[slot] = val;
    else
        g_pn.sasi_dirty = val;
}

static void wb_clear_slot(uint8_t slot)
{
    if (slot >= 3u)
        return;
    g_wb[slot].valid      = 0u;
    g_wb[slot].err        = 0u;
    g_wb[slot].dirty_cnt  = 0u;
    g_wb[slot].scan_idx   = 0u;
    g_wb[slot].first_clus = 0u;
    g_wb[slot].file_size  = 0u;
    g_wb[slot].hdr_off    = 0u;
    uint8_t *bm = wb_bm_ptr(slot);
    uint32_t bm_bytes = (slot < 2u) ? 180u : 16384u;
    for (uint32_t i = 0u; i < bm_bytes; ++i)
        bm[i] = 0u;
    wb_set_dirty_flag(slot, 0u);
}

static void wb_mark_dirty(uint8_t slot, uint32_t lba)
{
    if (slot >= 3u || !g_wb[slot].valid)
        return;
    uint32_t max_secs = wb_bm_secs(slot);
    if (lba >= max_secs)
        return;
    uint8_t *bm = wb_bm_ptr(slot);
    uint8_t mask = (uint8_t)(1u << (lba & 7u));
    if ((bm[lba >> 3] & mask) == 0u) {
        bm[lba >> 3] |= mask;
        g_wb[slot].dirty_cnt++;
    }
    g_wb[slot].last_wr_us = SYS_TIME_LO;
    wb_set_dirty_flag(slot, 1u);
}

static int wb_flush_one_sector(uint8_t slot, uint32_t lba)
{
    wb_slot_t *wb = &g_wb[slot];
    uint32_t base = (slot == 0u) ? DDR2_FLOPPY_A
                  : (slot == 1u) ? DDR2_FLOPPY_B
                  : DDR2_RAMDISK;
    uint32_t addr = base + (lba << 9);
    uint8_t sec[512];
    for (uint32_t w = 0u; w < 128u; ++w) {
        uint32_t v = REG32(addr + (w << 2));
        uint32_t b = w << 2;
        sec[b + 0u] = (uint8_t)(v & 0xFFu);
        sec[b + 1u] = (uint8_t)((v >> 8) & 0xFFu);
        sec[b + 2u] = (uint8_t)((v >> 16) & 0xFFu);
        sec[b + 3u] = (uint8_t)((v >> 24) & 0xFFu);
    }
    uint32_t foff = (uint32_t)wb->hdr_off + (lba << 9);
    if (foff + 512u > wb->file_size)
        return 0; /* Outside file bounds: ignore cleanly */
    if (fat_file_write_range(&wb->vol, wb->first_clus, wb->file_size, foff, sec, 512u) != 0) {
        wb->valid = 0u;
        wb->err   = 1u;
        uart_puts("[WB] Flush error!\n");
        return -1;
    }
    return 0;
}

void blk_bind_writeback(uint8_t slot, uint8_t dev, uint32_t first_clus,
                        uint32_t file_size, uint8_t hdr_off)
{
    if (slot >= 3u)
        return;
    wb_clear_slot(slot);
    if (fat_mount(&g_wb[slot].vol, (fat_dev_t)dev) != 0)
        return;
    g_wb[slot].valid      = 1u;
    g_wb[slot].dev        = dev;
    g_wb[slot].hdr_off    = hdr_off;
    g_wb[slot].first_clus = first_clus;
    g_wb[slot].file_size  = file_size;
    g_wb[slot].last_wr_us = SYS_TIME_LO;
    if (slot < 2u)
        g_pn.drv_src[slot] = (dev == FAT_DEV_USB) ? 2u : 1u;
    else
        g_pn.sasi_src = (dev == FAT_DEV_USB) ? 2u : 1u;
}

uint32_t blk_dirty_count(uint8_t slot)
{
    return (slot < 3u) ? g_wb[slot].dirty_cnt : 0u;
}

int blk_flush_drive(uint8_t slot)
{
    if (slot >= 3u || !g_wb[slot].valid || g_wb[slot].dirty_cnt == 0u)
        return 0;
    wb_slot_t *wb = &g_wb[slot];
    uint8_t *bm = wb_bm_ptr(slot);
    uint32_t max_secs = wb_bm_secs(slot);
    int rc = 0;

    for (uint32_t lba = 0u; lba < max_secs && wb->dirty_cnt > 0u; ++lba) {
        uint8_t mask = (uint8_t)(1u << (lba & 7u));
        if ((bm[lba >> 3] & mask) != 0u) {
            if (wb_flush_one_sector(slot, lba) != 0) {
                rc = -1;
                break;
            }
            bm[lba >> 3] &= (uint8_t)(~mask);
            wb->dirty_cnt--;
        }
    }
    if (wb->dirty_cnt == 0u) {
        wb_set_dirty_flag(slot, 0u);
        uart_puts(slot == 0u ? "[WB] Synced A:\n" : slot == 1u ? "[WB] Synced B:\n" : "[WB] Synced SASI\n");
    }
    return rc;
}

void blk_flush_all(void)
{
    for (uint8_t s = 0u; s < 3u; ++s)
        (void)blk_flush_drive(s);
}

void blk_detach_dev_writeback(uint8_t dev)
{
    for (uint8_t s = 0u; s < 3u; ++s) {
        if (g_wb[s].valid && g_wb[s].dev == dev) {
            (void)blk_flush_drive(s);
            wb_clear_slot(s);
            if (s < 2u)
                g_pn.drv_src[s] = 0u;
            else
                g_pn.sasi_src = 0u;
        }
    }
}

int blk_save_floppy_as(uint8_t drv, uint8_t dev, uint32_t dir_clus, const char *name)
{
    if (drv > 1u || !g_pn.drv_present[drv] || !name || !name[0])
        return -1;
    fat_vol_t vol;
    if (fat_mount(&vol, (fat_dev_t)dev) != 0)
        return -1;
    uint32_t first_clus = 0u;
    if (fat_create_or_replace_file(&vol, dir_clus, name, FLOPPY_RAW_SIZE, &first_clus) != 0)
        return -1;
    uint32_t src_base = (drv == 0u) ? DDR2_FLOPPY_A : DDR2_FLOPPY_B;
    if (fat_write_file_from_addr(&vol, first_clus, FLOPPY_RAW_SIZE, src_base) != 0)
        return -1;

    char *dst_name = (drv == 0u) ? g_pn.drv_a_name : g_pn.drv_b_name;
    uint32_t k = 0u;
    while (name[k] && k < sizeof(g_pn.drv_a_name) - 1u) {
        dst_name[k] = name[k];
        ++k;
    }
    dst_name[k] = '\0';
    blk_bind_writeback(drv, dev, first_clus, FLOPPY_RAW_SIZE, 0u);
    return 0;
}

static void zero_ddr2_bytes(uint32_t addr, uint32_t bytes)
{
    uint32_t words = bytes >> 2;
    for (uint32_t w = 0u; w < words; ++w)
        REG32(addr + (w << 2)) = 0u;
}

static void write_ddr2_sector(uint32_t base, uint32_t lba, const uint8_t sec[512])
{
    uint32_t addr = base + (lba << 9);
    for (uint32_t w = 0u; w < 128u; ++w) {
        uint32_t b = w << 2;
        uint32_t v = (uint32_t)sec[b + 0u]
                   | ((uint32_t)sec[b + 1u] << 8)
                   | ((uint32_t)sec[b + 2u] << 16)
                   | ((uint32_t)sec[b + 3u] << 24);
        REG32(addr + b) = v;
    }
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

/* Fast (<10 ms) FAT16 MBR + BPB + zeroed FAT/root initialization for one SASI LUN */
static void blk_ramdisk_init_fat16(uint8_t lun)
{
    uint32_t base = DDR2_RAMDISK + ((lun != 0u) ? RAMDISK_LUN_BYTES : 0u);
    uint32_t total_secs = (g_pn.ramdisk_mode != 0u) ? RAMDISK_SECTORS : RAMDISK_LUN32_SEC;
    uint32_t part_secs = total_secs - 1u; /* Partition starts at LBA 1 */
    uint8_t  sec[512];

    for (uint32_t i = 0u; i < 512u; ++i)
        sec[i] = 0u;

    /* MBR Partition Entry 0 at 0x1BE */
    uint8_t *pe = sec + 0x1BEu;
    pe[0] = 0x80u;                  /* Bootable/Active */
    pe[1] = 0u; pe[2] = 2u; pe[3] = 0u; /* CHS start */
    pe[4] = (part_secs > 65535u) ? 0x06u : 0x04u; /* FAT16 (>32M / <=32M) */
    pe[5] = 3u; pe[6] = 17u; pe[7] = 0xFEu;       /* CHS end (approx) */
    put_le32(pe + 8u, 1u);          /* LBA start = 1 */
    put_le32(pe + 12u, part_secs);  /* Partition sector count */
    sec[510] = 0x55u;
    sec[511] = 0xAAu;
    write_ddr2_sector(base, 0u, sec);

    /* FAT16 Volume Boot Record (BPB) at LBA 1 */
    for (uint32_t i = 0u; i < 512u; ++i)
        sec[i] = 0u;
    sec[0] = 0xEBu; sec[1] = 0x3Cu; sec[2] = 0x90u;
    static const uint8_t oem[8] = {'P','A','N','O','N','M','B','S'};
    for (uint32_t i = 0u; i < 8u; ++i) sec[3u + i] = oem[i];

    uint8_t  spc = 64u;             /* 64 sectors/cluster = 32 KB clusters */
    uint16_t spf = (part_secs > 65535u) ? 16u : 8u; /* Sectors per FAT */
    put_le16(sec + 11u, 512u);      /* Bytes per sector */
    sec[13] = spc;                  /* Sectors per cluster */
    put_le16(sec + 14u, 1u);        /* Reserved sectors */
    sec[16] = 2u;                   /* Number of FATs */
    put_le16(sec + 17u, 512u);      /* Root dir entries (32 sectors) */
    if (part_secs <= 65535u) {
        put_le16(sec + 19u, (uint16_t)part_secs);
    } else {
        put_le16(sec + 19u, 0u);
        put_le32(sec + 32u, part_secs);
    }
    sec[21] = 0xF8u;                /* Fixed disk media descriptor */
    put_le16(sec + 22u, spf);       /* Sectors per FAT */
    put_le16(sec + 24u, 17u);       /* Sectors per track */
    put_le16(sec + 26u, 4u);        /* Heads */
    put_le32(sec + 28u, 1u);        /* Hidden sectors */
    sec[510] = 0x55u;
    sec[511] = 0xAAu;
    write_ddr2_sector(base, 1u, sec);

    /* Zero FAT1, FAT2, and Root Directory (32 sectors) only (~48-64 sectors) */
    uint32_t meta_secs = (uint32_t)spf * 2u + 32u;
    zero_ddr2_bytes(base + (2u << 9), meta_secs << 9);

    /* Initialize first 4 bytes of FAT1 and FAT2 with media descriptor (F8 FF FF FF) */
    uint32_t fat1 = base + (2u << 9);
    uint32_t fat2 = base + ((2u + spf) << 9);
    REG32(fat1) = 0xFFFFFFF8u;
    REG32(fat2) = 0xFFFFFFF8u;
}

void blk_ramdisk_format_all(void)
{
    (void)blk_flush_drive(2u);
    wb_clear_slot(2u);
    sasi_custom_lun0_secs = 0u;
    g_pn.sasi_src         = 0u;
    if (g_pn.ramdisk_mode != 0u) {
        blk_ramdisk_init_fat16(0u);
    } else {
        blk_ramdisk_init_fat16(0u);
        blk_ramdisk_init_fat16(1u);
    }
    g_pn.sasi_sectors = RAMDISK_SECTORS;
}

void blk_ramdisk_set_mode(uint8_t mode_1x64)
{
    g_pn.ramdisk_mode = mode_1x64 ? 1u : 0u;
    blk_ramdisk_format_all();
}

void blk_init(void)
{
    sasi_cur_base         = DDR2_RAMDISK;
    sasi_cur_lba          = 0u;
    sasi_lun_secs         = RAMDISK_LUN32_SEC;
    sasi_rem_blks         = 0u;
    sasi_is_write         = 0u;
    sasi_discard_write    = 0u;
    sasi_sense_key        = 0u;
    sasi_custom_lun0_secs = 0u;
    blk_ramdisk_format_all();
}

int blk_mount_floppy_from_buf(uint8_t drv, const uint8_t *src, uint32_t len, const char *name)
{
    if (drv > 1u || !src || len < 512u)
        return -1;

    (void)blk_flush_drive(drv);
    wb_clear_slot(drv);

    uint32_t off = 0u;
    /* Strip 13-byte RM Nimbus PCM\0 header if present */
    if (len >= (FLOPPY_RAW_SIZE + FLOPPY_PCM_HDR) &&
        src[0] == 'P' && src[1] == 'C' && src[2] == 'M' && src[3] == 0u) {
        off = FLOPPY_PCM_HDR;
        len -= FLOPPY_PCM_HDR;
    }
    if (len > FLOPPY_RAW_SIZE)
        len = FLOPPY_RAW_SIZE;

    uint32_t dst_base = (drv == 0u) ? DDR2_FLOPPY_A : DDR2_FLOPPY_B;
    uint32_t words = (len + 3u) >> 2;
    for (uint32_t w = 0u; w < words; ++w) {
        uint32_t i = off + (w << 2);
        uint32_t v = (uint32_t)src[i]
                   | ((uint32_t)src[i + 1u] << 8)
                   | ((uint32_t)src[i + 2u] << 16)
                   | ((uint32_t)src[i + 3u] << 24);
        REG32(dst_base + (w << 2)) = v;
    }
    /* Zero pad remainder to full 720 KB */
    for (uint32_t w = words; w < (FLOPPY_RAW_SIZE >> 2); ++w)
        REG32(dst_base + (w << 2)) = 0u;

    g_pn.drv_present[drv] = 1u;
    g_pn.drv_wp[drv]      = 0u;
    g_pn.drv_dirty[drv]   = 0u;
    g_pn.drv_src[drv]     = 0u;
    char *dst_name = (drv == 0u) ? g_pn.drv_a_name : g_pn.drv_b_name;
    if (name) {
        uint32_t k = 0u;
        for (; name[k] && k < sizeof(g_pn.drv_a_name) - 1u; ++k) dst_name[k] = name[k];
        dst_name[k] = '\0';
    } else {
        dst_name[0] = '\0';
    }
    nmb_apply_ctrl();
    return 0;
}

void blk_eject_floppy(uint8_t drv)
{
    if (drv > 1u)
        return;
    (void)blk_flush_drive(drv);
    wb_clear_slot(drv);
    g_pn.drv_present[drv] = 0u;
    g_pn.drv_wp[drv]      = 0u;
    g_pn.drv_dirty[drv]   = 0u;
    g_pn.drv_src[drv]     = 0u;
    if (drv == 0u)
        g_pn.drv_a_name[0] = '\0';
    else
        g_pn.drv_b_name[0] = '\0';
    nmb_apply_ctrl();
}

int blk_create_blank_floppy(uint8_t drv)
{
    if (drv > 1u)
        return -1;
    (void)blk_flush_drive(drv);
    wb_clear_slot(drv);
    uint32_t base = (drv == 0u) ? DDR2_FLOPPY_A : DDR2_FLOPPY_B;
    zero_ddr2_bytes(base, FLOPPY_RAW_SIZE);

    uint8_t sec[512];
    for (uint32_t i = 0u; i < 512u; ++i)
        sec[i] = 0u;
    sec[0] = 0xEBu; sec[1] = 0x3Cu; sec[2] = 0x90u;
    static const uint8_t oem[8] = {'N','I','M','B','U','S','P','R'};
    for (uint32_t i = 0u; i < 8u; ++i) sec[3u + i] = oem[i];
    put_le16(sec + 11u, 512u);   /* Bytes per sector */
    sec[13] = 2u;                /* 2 sectors/cluster (1 KB) */
    put_le16(sec + 14u, 1u);     /* Reserved sectors */
    sec[16] = 2u;                /* 2 FATs */
    put_le16(sec + 17u, 112u);   /* Root dir entries (7 sectors) */
    put_le16(sec + 19u, 1440u);  /* Total sectors (720 KB) */
    sec[21] = 0xF9u;             /* Media descriptor (720 KB 3.5") */
    put_le16(sec + 22u, 3u);     /* Sectors per FAT */
    put_le16(sec + 24u, 9u);     /* Sectors per track */
    put_le16(sec + 26u, 2u);     /* Heads */
    sec[38] = 0x29u;
    put_le32(sec + 39u, 0x20260720u);
    static const uint8_t lbl[11] = {'B','L','A','N','K','7','2','0',' ',' ',' '};
    for (uint32_t i = 0u; i < 11u; ++i) sec[43u + i] = lbl[i];
    static const uint8_t fst[8] = {'F','A','T','1','2',' ',' ',' '};
    for (uint32_t i = 0u; i < 8u; ++i) sec[54u + i] = fst[i];
    sec[510] = 0x55u;
    sec[511] = 0xAAu;
    write_ddr2_sector(base, 0u, sec);

    REG32(base + (1u << 9)) = 0x00FFFFF9u; /* FAT1 header */
    REG32(base + (4u << 9)) = 0x00FFFFF9u; /* FAT2 header */

    g_pn.drv_present[drv] = 1u;
    g_pn.drv_wp[drv]      = 0u;
    g_pn.drv_dirty[drv]   = 0u;
    g_pn.drv_src[drv]     = 0u;
    char *dst_name = (drv == 0u) ? g_pn.drv_a_name : g_pn.drv_b_name;
    static const char nm[] = "BLANK720.IMG";
    for (uint32_t k = 0u; k < sizeof(nm); ++k)
        dst_name[k] = nm[k];
    nmb_apply_ctrl();
    return 0;
}

int blk_mount_sasi_from_ddr2(uint32_t byte_len)
{
    (void)blk_flush_drive(2u);
    wb_clear_slot(2u);
    uint32_t secs = byte_len >> 9;
    if (secs == 0u)
        return -1;
    if (secs > RAMDISK_SECTORS)
        secs = RAMDISK_SECTORS;
    sasi_custom_lun0_secs = secs;
    g_pn.sasi_sectors     = secs;
    return 0;
}

static void serve_fdc(uint32_t st)
{
    uint32_t info = NMB_FDC_INFO;
    uint8_t  trk  = (uint8_t)((info >> 8) & 0xFFu);
    uint8_t  sec  = (uint8_t)(info & 0xFFu);
    uint8_t  drv  = (st & NMB_STAT_FDC_DRV)  ? 1u : 0u;
    uint8_t  side = (st & NMB_STAT_FDC_SIDE) ? 1u : 0u;
    uint8_t  wr   = (st & NMB_STAT_FDC_WR)   ? 1u : 0u;

    if (!g_pn.drv_present[drv] || trk >= 80u || sec < 1u || sec > 9u) {
        NMB_FDC_ACK = 3u; /* done + err */
        return;
    }

    g_pn.fdc_ops++;
    uint32_t lba  = ((uint32_t)trk * 2u + side) * 9u + (uint32_t)(sec - 1u);
    uint32_t base = ((drv == 0u) ? DDR2_FLOPPY_A : DDR2_FLOPPY_B) + (lba << 9);

    if (!wr) {
        for (uint32_t w = 0u; w < 128u; ++w) {
            uint32_t v = REG32(base + (w << 2));
            uint32_t b = w << 2;
            REG8(NMB_FDC_BUF_BASE + b + 0u) = (uint8_t)(v & 0xFFu);
            REG8(NMB_FDC_BUF_BASE + b + 1u) = (uint8_t)((v >> 8) & 0xFFu);
            REG8(NMB_FDC_BUF_BASE + b + 2u) = (uint8_t)((v >> 16) & 0xFFu);
            REG8(NMB_FDC_BUF_BASE + b + 3u) = (uint8_t)((v >> 24) & 0xFFu);
        }
    } else {
        for (uint32_t w = 0u; w < 128u; ++w) {
            uint32_t b = w << 2;
            uint32_t v = (uint32_t)REG8(NMB_FDC_BUF_BASE + b + 0u)
                       | ((uint32_t)REG8(NMB_FDC_BUF_BASE + b + 1u) << 8)
                       | ((uint32_t)REG8(NMB_FDC_BUF_BASE + b + 2u) << 16)
                       | ((uint32_t)REG8(NMB_FDC_BUF_BASE + b + 3u) << 24);
            REG32(base + (w << 2)) = v;
        }
        wb_mark_dirty(drv, lba);
    }
    NMB_FDC_ACK = 1u; /* done, no err */
}

static void sasi_send_resp(uint8_t phase, uint16_t len, uint8_t status, uint8_t more)
{
    NMB_SASI_RESP = ((uint32_t)(phase & 7u))
                  | (((uint32_t)(len & 0x3FFu)) << 3)
                  | (((uint32_t)status) << 13)
                  | (((uint32_t)(more & 1u)) << 21);
}

static void sasi_load_sector_to_buf(uint32_t base_addr, uint32_t lba)
{
    uint32_t base = base_addr + (lba << 9);
    for (uint32_t w = 0u; w < 128u; ++w) {
        uint32_t v = REG32(base + (w << 2));
        uint32_t b = w << 2;
        REG8(NMB_SASI_BUF_BASE + b + 0u) = (uint8_t)(v & 0xFFu);
        REG8(NMB_SASI_BUF_BASE + b + 1u) = (uint8_t)((v >> 8) & 0xFFu);
        REG8(NMB_SASI_BUF_BASE + b + 2u) = (uint8_t)((v >> 16) & 0xFFu);
        REG8(NMB_SASI_BUF_BASE + b + 3u) = (uint8_t)((v >> 24) & 0xFFu);
    }
}

static void sasi_store_buf_to_sector(uint32_t base_addr, uint32_t lba)
{
    uint32_t base = base_addr + (lba << 9);
    for (uint32_t w = 0u; w < 128u; ++w) {
        uint32_t b = w << 2;
        uint32_t v = (uint32_t)REG8(NMB_SASI_BUF_BASE + b + 0u)
                   | ((uint32_t)REG8(NMB_SASI_BUF_BASE + b + 1u) << 8)
                   | ((uint32_t)REG8(NMB_SASI_BUF_BASE + b + 2u) << 16)
                   | ((uint32_t)REG8(NMB_SASI_BUF_BASE + b + 3u) << 24);
        REG32(base + (w << 2)) = v;
    }
}

static int sasi_resolve_lun(uint8_t lun, uint32_t *base_out, uint32_t *secs_out)
{
    if (g_pn.sasi_sectors == 0u)
        return -1;
    if (sasi_custom_lun0_secs != 0u) {
        if (lun != 0u)
            return -2;
        *base_out = DDR2_RAMDISK;
        *secs_out = sasi_custom_lun0_secs;
        return 0;
    }
    if (g_pn.ramdisk_mode != 0u) {
        /* 1 x 64 MB LUN 0 */
        if (lun != 0u)
            return -2;
        *base_out = DDR2_RAMDISK;
        *secs_out = RAMDISK_SECTORS;
        return 0;
    }
    /* 2 x 32 MB LUN 0 & LUN 1 (MS-DOS 3.10C FAT16 compatible) */
    if (lun > 1u)
        return -2;
    *base_out = DDR2_RAMDISK + ((lun != 0u) ? RAMDISK_LUN_BYTES : 0u);
    *secs_out = RAMDISK_LUN32_SEC;
    return 0;
}

static void serve_sasi_cdb(void)
{
    g_pn.sasi_ops++;
    sasi_discard_write = 0u;
    uint32_t w0 = NMB_SASI_CDB0;
    uint32_t w1 = NMB_SASI_CDB1;
    uint32_t w2 = NMB_SASI_CDB2;
    uint8_t cdb[10];
    cdb[0] = (uint8_t)(w0);       cdb[1] = (uint8_t)(w0 >> 8);
    cdb[2] = (uint8_t)(w0 >> 16); cdb[3] = (uint8_t)(w0 >> 24);
    cdb[4] = (uint8_t)(w1);       cdb[5] = (uint8_t)(w1 >> 8);
    cdb[6] = (uint8_t)(w1 >> 16); cdb[7] = (uint8_t)(w1 >> 24);
    cdb[8] = (uint8_t)(w2);       cdb[9] = (uint8_t)(w2 >> 8);

    uint8_t op  = cdb[0];
    uint8_t lun = (uint8_t)((cdb[1] >> 5) & 0x07u);

    /* REQUEST SENSE works even after an invalid-LUN error */
    if (op == 0x03u) {
        REG8(NMB_SASI_BUF_BASE + 0u) = sasi_sense_key;
        REG8(NMB_SASI_BUF_BASE + 1u) = (uint8_t)(lun << 5);
        REG8(NMB_SASI_BUF_BASE + 2u) = 0u;
        REG8(NMB_SASI_BUF_BASE + 3u) = 0u;
        sasi_sense_key = 0u;
        sasi_send_resp(2u, 4u, 0x00u, 0u);
        return;
    }

    uint32_t lun_base = DDR2_RAMDISK;
    uint32_t lun_secs = 0u;
    int lun_rc = sasi_resolve_lun(lun, &lun_base, &lun_secs);
    if (lun_rc < 0) {
        sasi_sense_key = (lun_rc == -1) ? 0x02u : 0x05u; /* Not Ready / Invalid LUN */
        sasi_send_resp(4u, 0u, 0x02u, 0u);
        return;
    }

    if (op == 0x00u || op == 0x01u || op == 0x0Bu) {
        /* TEST UNIT READY / REZERO UNIT / SEEK(6) */
        sasi_sense_key = 0u;
        sasi_send_resp(4u, 0u, 0x00u, 0u);
    } else if (op == 0x04u) {
        /* FORMAT UNIT: re-initialize RAMDisk FAT16 metadata when no custom .img is mounted */
        if (sasi_custom_lun0_secs == 0u)
            blk_ramdisk_init_fat16(lun);
        sasi_sense_key = 0u;
        sasi_send_resp(4u, 0u, 0x00u, 0u);
    } else if (op == 0x0Cu) {
        /* Xebec Initialize Drive Characteristics: accept & discard 8-byte DATA_OUT parameter block */
        sasi_is_write      = 1u;
        sasi_discard_write = 1u;
        sasi_rem_blks      = 0u;
        sasi_sense_key     = 0u;
        sasi_send_resp(3u, 8u, 0x00u, 0u);
    } else if (op == 0x15u) {
        /* MODE SELECT(6): accept & discard parameter list if length > 0 */
        sasi_sense_key = 0u;
        if (cdb[4] > 0u) {
            sasi_is_write      = 1u;
            sasi_discard_write = 1u;
            sasi_rem_blks      = 0u;
            sasi_send_resp(3u, (uint16_t)cdb[4], 0x00u, 0u);
        } else {
            sasi_send_resp(4u, 0u, 0x00u, 0u);
        }
    } else if (op == 0x08u || op == 0x28u) {
        /* READ(6) / READ(10) */
        uint32_t lba = (op == 0x08u)
            ? (((uint32_t)(cdb[1] & 0x1Fu) << 16) | ((uint32_t)cdb[2] << 8) | cdb[3])
            : (((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) | ((uint32_t)cdb[4] << 8) | cdb[5]);
        uint32_t cnt = (op == 0x08u)
            ? (cdb[4] ? (uint32_t)cdb[4] : 256u)
            : (((uint32_t)cdb[7] << 8) | cdb[8]);
        if (cnt == 0u || lba >= lun_secs || cnt > (lun_secs - lba)) {
            sasi_sense_key = 0x21u;
            sasi_send_resp(4u, 0u, 0x02u, 0u);
            return;
        }
        sasi_cur_base = lun_base;
        sasi_lun_secs = lun_secs;
        sasi_cur_lba  = lba;
        sasi_rem_blks = cnt;
        sasi_is_write = 0u;
        sasi_load_sector_to_buf(sasi_cur_base, sasi_cur_lba);
        sasi_cur_lba++;
        sasi_rem_blks--;
        sasi_send_resp(2u, 512u, 0x00u, (sasi_rem_blks > 0u) ? 1u : 0u);
    } else if (op == 0x0Au || op == 0x2Au) {
        /* WRITE(6) / WRITE(10) */
        uint32_t lba = (op == 0x0Au)
            ? (((uint32_t)(cdb[1] & 0x1Fu) << 16) | ((uint32_t)cdb[2] << 8) | cdb[3])
            : (((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) | ((uint32_t)cdb[4] << 8) | cdb[5]);
        uint32_t cnt = (op == 0x0Au)
            ? (cdb[4] ? (uint32_t)cdb[4] : 256u)
            : (((uint32_t)cdb[7] << 8) | cdb[8]);
        if (cnt == 0u || lba >= lun_secs || cnt > (lun_secs - lba)) {
            sasi_sense_key = 0x21u;
            sasi_send_resp(4u, 0u, 0x02u, 0u);
            return;
        }
        sasi_cur_base = lun_base;
        sasi_lun_secs = lun_secs;
        sasi_cur_lba  = lba;
        sasi_rem_blks = cnt;
        sasi_is_write = 1u;
        sasi_send_resp(3u, 512u, 0x00u, 1u);
    } else if (op == 0x12u) {
        /* INQUIRY (36 bytes) */
        static const uint8_t inq[36] = {
            0x00, 0x00, 0x01, 0x01, 31, 0, 0, 0,
            'P','a','n','o','N','i','m','b',
            'S','A','S','I',' ','R','A','M','D','i','s','k',' ','6','4','M',
            '0','2','0','0'
        };
        for (uint32_t i = 0u; i < 36u; ++i)
            REG8(NMB_SASI_BUF_BASE + i) = inq[i];
        sasi_send_resp(2u, 36u, 0x00u, 0u);
    } else if (op == 0x1Au) {
        /* MODE SENSE(6) with 8-byte block descriptor */
        REG8(NMB_SASI_BUF_BASE + 0u)  = 11u;
        REG8(NMB_SASI_BUF_BASE + 1u)  = 0u;
        REG8(NMB_SASI_BUF_BASE + 2u)  = 0u;
        REG8(NMB_SASI_BUF_BASE + 3u)  = 8u;
        REG8(NMB_SASI_BUF_BASE + 4u)  = 0u;
        REG8(NMB_SASI_BUF_BASE + 5u)  = (uint8_t)(lun_secs >> 16);
        REG8(NMB_SASI_BUF_BASE + 6u)  = (uint8_t)(lun_secs >> 8);
        REG8(NMB_SASI_BUF_BASE + 7u)  = (uint8_t)(lun_secs);
        REG8(NMB_SASI_BUF_BASE + 8u)  = 0u;
        REG8(NMB_SASI_BUF_BASE + 9u)  = 0x00u;
        REG8(NMB_SASI_BUF_BASE + 10u) = 0x02u;
        REG8(NMB_SASI_BUF_BASE + 11u) = 0x00u;
        sasi_send_resp(2u, 12u, 0x00u, 0u);
    } else if (op == 0x25u) {
        /* READ CAPACITY(10) */
        uint32_t last = lun_secs - 1u;
        REG8(NMB_SASI_BUF_BASE + 0u) = (uint8_t)(last >> 24);
        REG8(NMB_SASI_BUF_BASE + 1u) = (uint8_t)(last >> 16);
        REG8(NMB_SASI_BUF_BASE + 2u) = (uint8_t)(last >> 8);
        REG8(NMB_SASI_BUF_BASE + 3u) = (uint8_t)(last);
        REG8(NMB_SASI_BUF_BASE + 4u) = 0x00u;
        REG8(NMB_SASI_BUF_BASE + 5u) = 0x00u;
        REG8(NMB_SASI_BUF_BASE + 6u) = 0x02u;
        REG8(NMB_SASI_BUF_BASE + 7u) = 0x00u;
        sasi_send_resp(2u, 8u, 0x00u, 0u);
    } else {
        /* Unsupported / harmless control command -> GOOD */
        sasi_send_resp(4u, 0u, 0x00u, 0u);
    }
}

static void serve_sasi_data(void)
{
    if (sasi_discard_write) {
        sasi_discard_write = 0u;
        sasi_send_resp(4u, 0u, 0x00u, 0u);
        return;
    }
    if (sasi_is_write) {
        sasi_store_buf_to_sector(sasi_cur_base, sasi_cur_lba);
        if (sasi_custom_lun0_secs != 0u)
            wb_mark_dirty(2u, sasi_cur_lba);
        sasi_cur_lba++;
        if (sasi_rem_blks > 0u)
            sasi_rem_blks--;
        if (sasi_rem_blks > 0u)
            sasi_send_resp(3u, 512u, 0x00u, 1u);
        else
            sasi_send_resp(4u, 0u, 0x00u, 0u);
    } else {
        if (sasi_rem_blks > 0u) {
            sasi_load_sector_to_buf(sasi_cur_base, sasi_cur_lba);
            sasi_cur_lba++;
            sasi_rem_blks--;
            sasi_send_resp(2u, 512u, 0x00u, (sasi_rem_blks > 0u) ? 1u : 0u);
        } else {
            sasi_send_resp(4u, 0u, 0x00u, 0u);
        }
    }
}

void blk_poll(void)
{
    uint32_t st = NMB_STAT;
    if (st & NMB_STAT_FDC_REQ)
        serve_fdc(st);
    if (st & NMB_STAT_SASI_CDB)
        serve_sasi_cdb();
    else if (st & NMB_STAT_SASI_DAT)
        serve_sasi_data();

    /* Lazy idle write-back flush (up to WB_MAX_PER_POLL sectors per slot) */
    uint32_t now = SYS_TIME_LO;
    for (uint8_t slot = 0u; slot < 3u; ++slot) {
        wb_slot_t *wb = &g_wb[slot];
        if (!wb->valid || wb->dirty_cnt == 0u)
            continue;
        if ((uint32_t)(now - wb->last_wr_us) < WB_IDLE_FLUSH_US)
            continue;
        uint8_t *bm = wb_bm_ptr(slot);
        uint32_t max_secs = wb_bm_secs(slot);
        if (max_secs == 0u)
            continue;
        uint32_t flushed = 0u;
        uint32_t scanned = 0u;
        while (flushed < WB_MAX_PER_POLL && wb->dirty_cnt > 0u && scanned < max_secs) {
            uint32_t lba = wb->scan_idx;
            wb->scan_idx = (lba + 1u < max_secs) ? (lba + 1u) : 0u;
            ++scanned;
            uint8_t mask = (uint8_t)(1u << (lba & 7u));
            if ((bm[lba >> 3] & mask) != 0u) {
                if (wb_flush_one_sector(slot, lba) != 0)
                    break;
                bm[lba >> 3] &= (uint8_t)(~mask);
                wb->dirty_cnt--;
                flushed++;
            }
        }
        if (wb->dirty_cnt == 0u) {
            wb_set_dirty_flag(slot, 0u);
            uart_puts(slot == 0u ? "[WB] Synced A:\n" : slot == 1u ? "[WB] Synced B:\n" : "[WB] Synced SASI\n");
            if (g_pn.osd_visible)
                kvm_osd_redraw();
        }
    }
}
