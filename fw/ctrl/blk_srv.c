/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus Block Server: WD2793 Floppy (DDR3 PCM/Raw) & 64 MB DDR3 SASI RAMDisk
 * Features:
 *   - 128-bit (4-word) bursted DDR3 copy/zero helpers
 *   - Lazy demand-paged + idle background loading from MicroSD / USB MSC
 *   - Per-sector write-back dirty cache (1.5 s idle flush)
 *   - Sparse cluster checkpoint cache for O(1) seeks
 *   - Complete HDFORM / Xebec S1410 / SCSI-1 SASI command set
 *   - Mode 0 (default): 2 x 32 MB LUNs (65535 secs each, MS-DOS 3.10C FAT16)
 *   - Mode 1:           1 x 64 MB LUN 0 (131072 secs, MS-DOS 3.31+ / raw SASI) */

#include "fat_fs.h"
#include "regs.h"

#define WB_IDLE_FLUSH_US 1500000u /* 1.5 s write idle before lazy flush */
#define WB_MAX_PER_POLL  4u
#define PF_IDLE_DELAY_US 50000u   /* 50 ms I/O idle before background prefetch */
#define PF_MAX_PER_POLL  4u

/* ------------------------------------------------------------------------- */
/* 128-bit (4-word) bursted DDR3 copy and zero helpers                       */
/* ------------------------------------------------------------------------- */
static void ddr_write_byte_rmw(uint32_t addr, uint8_t b)
{
    uint32_t wa = addr & ~3u;
    uint32_t sh = (addr & 3u) << 3;
    uint32_t w  = REG32(wa);
    w = (w & ~(0xFFu << sh)) | ((uint32_t)b << sh);
    REG32(wa) = w;
}

static uint8_t ddr_read_byte(uint32_t addr)
{
    uint32_t w = REG32(addr & ~3u);
    return (uint8_t)((w >> ((addr & 3u) << 3)) & 0xFFu);
}

void ddr_zero_words(uint32_t dst_addr, uint32_t bytes)
{
    while (bytes > 0u && (dst_addr & 3u) != 0u) {
        ddr_write_byte_rmw(dst_addr++, 0u);
        bytes--;
    }
    volatile uint32_t *dp = (volatile uint32_t *)(uintptr_t)dst_addr;
    while (bytes >= 16u) {
        dp[0] = 0u;
        dp[1] = 0u;
        dp[2] = 0u;
        dp[3] = 0u;
        dp += 4;
        bytes -= 16u;
    }
    while (bytes >= 4u) {
        *dp++ = 0u;
        bytes -= 4u;
    }
    dst_addr = (uint32_t)(uintptr_t)dp;
    while (bytes > 0u) {
        ddr_write_byte_rmw(dst_addr++, 0u);
        bytes--;
    }
}

void ddr_copy_to_ddr(uint32_t dst_addr, const void *src, uint32_t bytes)
{
    if (bytes == 0u || !src)
        return;
    const uint8_t *sb = (const uint8_t *)src;
    while (bytes > 0u && (dst_addr & 3u) != 0u) {
        ddr_write_byte_rmw(dst_addr++, *sb++);
        bytes--;
    }
    volatile uint32_t *dp = (volatile uint32_t *)(uintptr_t)dst_addr;
    uint32_t src_align = (uint32_t)((uintptr_t)sb & 3u);

    if (src_align == 0u) {
        const uint32_t *sp = (const uint32_t *)sb;
        while (bytes >= 16u) {
            uint32_t w0 = sp[0];
            uint32_t w1 = sp[1];
            uint32_t w2 = sp[2];
            uint32_t w3 = sp[3];
            dp[0] = w0;
            dp[1] = w1;
            dp[2] = w2;
            dp[3] = w3;
            sp += 4;
            dp += 4;
            bytes -= 16u;
        }
        while (bytes >= 4u) {
            *dp++ = *sp++;
            bytes -= 4u;
        }
        sb = (const uint8_t *)sp;
    } else {
        const uint32_t *sp = (const uint32_t *)((uintptr_t)sb & ~3u);
        uint32_t sh  = src_align << 3;
        uint32_t rsh = 32u - sh;
        if (bytes >= 20u) {
            uint32_t prev = *sp++;
            while (bytes >= 20u) {
                uint32_t n0 = sp[0];
                uint32_t n1 = sp[1];
                uint32_t n2 = sp[2];
                uint32_t n3 = sp[3];
                uint32_t w0 = (prev >> sh) | (n0 << rsh);
                uint32_t w1 = (n0   >> sh) | (n1 << rsh);
                uint32_t w2 = (n1   >> sh) | (n2 << rsh);
                uint32_t w3 = (n2   >> sh) | (n3 << rsh);
                dp[0] = w0;
                dp[1] = w1;
                dp[2] = w2;
                dp[3] = w3;
                prev = n3;
                sp += 4;
                dp += 4;
                bytes -= 16u;
            }
            sb = ((const uint8_t *)sp) - 4u + src_align;
        }
        while (bytes >= 4u) {
            uint32_t w = (uint32_t)sb[0]
                       | ((uint32_t)sb[1] << 8)
                       | ((uint32_t)sb[2] << 16)
                       | ((uint32_t)sb[3] << 24);
            *dp++ = w;
            sb += 4;
            bytes -= 4u;
        }
    }

    dst_addr = (uint32_t)(uintptr_t)dp;
    while (bytes > 0u) {
        ddr_write_byte_rmw(dst_addr++, *sb++);
        bytes--;
    }
}

void ddr_copy_from_ddr(void *dst, uint32_t src_addr, uint32_t bytes)
{
    if (bytes == 0u || !dst)
        return;
    uint8_t *db = (uint8_t *)dst;
    while (bytes > 0u && (src_addr & 3u) != 0u) {
        *db++ = ddr_read_byte(src_addr++);
        bytes--;
    }
    volatile const uint32_t *sp = (volatile const uint32_t *)(uintptr_t)src_addr;

    if (((uintptr_t)db & 3u) == 0u) {
        uint32_t *dp = (uint32_t *)db;
        while (bytes >= 16u) {
            uint32_t w0 = sp[0];
            uint32_t w1 = sp[1];
            uint32_t w2 = sp[2];
            uint32_t w3 = sp[3];
            dp[0] = w0;
            dp[1] = w1;
            dp[2] = w2;
            dp[3] = w3;
            sp += 4;
            dp += 4;
            bytes -= 16u;
        }
        while (bytes >= 4u) {
            *dp++ = *sp++;
            bytes -= 4u;
        }
        db = (uint8_t *)dp;
    } else {
        while (bytes >= 16u) {
            uint32_t w0 = sp[0];
            uint32_t w1 = sp[1];
            uint32_t w2 = sp[2];
            uint32_t w3 = sp[3];
            db[0]  = (uint8_t)(w0);       db[1]  = (uint8_t)(w0 >> 8);
            db[2]  = (uint8_t)(w0 >> 16); db[3]  = (uint8_t)(w0 >> 24);
            db[4]  = (uint8_t)(w1);       db[5]  = (uint8_t)(w1 >> 8);
            db[6]  = (uint8_t)(w1 >> 16); db[7]  = (uint8_t)(w1 >> 24);
            db[8]  = (uint8_t)(w2);       db[9]  = (uint8_t)(w2 >> 8);
            db[10] = (uint8_t)(w2 >> 16); db[11] = (uint8_t)(w2 >> 24);
            db[12] = (uint8_t)(w3);       db[13] = (uint8_t)(w3 >> 8);
            db[14] = (uint8_t)(w3 >> 16); db[15] = (uint8_t)(w3 >> 24);
            sp += 4;
            db += 16;
            bytes -= 16u;
        }
        while (bytes >= 4u) {
            uint32_t w = *sp++;
            db[0] = (uint8_t)(w);       db[1] = (uint8_t)(w >> 8);
            db[2] = (uint8_t)(w >> 16); db[3] = (uint8_t)(w >> 24);
            db += 4;
            bytes -= 4u;
        }
    }

    src_addr = (uint32_t)(uintptr_t)sp;
    while (bytes > 0u) {
        *db++ = ddr_read_byte(src_addr++);
        bytes--;
    }
}

void ddr_copy_ddr_to_ddr(uint32_t dst_addr, uint32_t src_addr, uint32_t bytes)
{
    if (bytes == 0u)
        return;
    while (bytes > 0u && (dst_addr & 3u) != 0u) {
        ddr_write_byte_rmw(dst_addr++, ddr_read_byte(src_addr++));
        bytes--;
    }
    volatile uint32_t *dp = (volatile uint32_t *)(uintptr_t)dst_addr;
    uint32_t src_align = src_addr & 3u;

    if (src_align == 0u) {
        volatile const uint32_t *sp = (volatile const uint32_t *)(uintptr_t)src_addr;
        while (bytes >= 16u) {
            uint32_t w0 = sp[0];
            uint32_t w1 = sp[1];
            uint32_t w2 = sp[2];
            uint32_t w3 = sp[3];
            dp[0] = w0;
            dp[1] = w1;
            dp[2] = w2;
            dp[3] = w3;
            sp += 4;
            dp += 4;
            bytes -= 16u;
        }
        while (bytes >= 4u) {
            *dp++ = *sp++;
            bytes -= 4u;
        }
        src_addr = (uint32_t)(uintptr_t)sp;
    } else {
        volatile const uint32_t *sp = (volatile const uint32_t *)(uintptr_t)(src_addr & ~3u);
        uint32_t sh  = src_align << 3;
        uint32_t rsh = 32u - sh;
        if (bytes >= 20u) {
            uint32_t prev = *sp++;
            while (bytes >= 20u) {
                uint32_t n0 = sp[0];
                uint32_t n1 = sp[1];
                uint32_t n2 = sp[2];
                uint32_t n3 = sp[3];
                uint32_t w0 = (prev >> sh) | (n0 << rsh);
                uint32_t w1 = (n0   >> sh) | (n1 << rsh);
                uint32_t w2 = (n1   >> sh) | (n2 << rsh);
                uint32_t w3 = (n2   >> sh) | (n3 << rsh);
                dp[0] = w0;
                dp[1] = w1;
                dp[2] = w2;
                dp[3] = w3;
                prev = n3;
                sp += 4;
                dp += 4;
                bytes -= 16u;
            }
            src_addr = (uint32_t)(uintptr_t)sp - 4u + src_align;
        }
        while (bytes >= 4u) {
            uint32_t w = (uint32_t)ddr_read_byte(src_addr + 0u)
                       | ((uint32_t)ddr_read_byte(src_addr + 1u) << 8)
                       | ((uint32_t)ddr_read_byte(src_addr + 2u) << 16)
                       | ((uint32_t)ddr_read_byte(src_addr + 3u) << 24);
            *dp++ = w;
            src_addr += 4u;
            bytes -= 4u;
        }
    }

    dst_addr = (uint32_t)(uintptr_t)dp;
    while (bytes > 0u) {
        ddr_write_byte_rmw(dst_addr++, ddr_read_byte(src_addr++));
        bytes--;
    }
}

/* ------------------------------------------------------------------------- */
/* Disk slot state: write-back dirty cache + lazy loader + cluster cache     */
/* ------------------------------------------------------------------------- */
typedef struct {
    uint8_t   valid;
    uint8_t   dev;
    uint8_t   hdr_off;
    uint8_t   err;
    uint8_t   lazy_active;
    fat_vol_t vol;
    uint32_t  first_clus;
    uint32_t  file_size;
    uint32_t  dirty_cnt;
    uint32_t  last_wr_us;
    uint32_t  scan_idx;
    uint32_t  total_secs;
    uint32_t  loaded_cnt;
    uint32_t  pf_cursor;
    uint32_t  last_io_us;
    uint32_t *clus_tbl;
    uint32_t  clus_cap;
    uint32_t  clus_stride;
    uint32_t  clus_cached;
} disk_slot_t;

static uint32_t    sasi_cur_base;
static uint32_t    sasi_cur_lba;
static uint32_t    sasi_lun_secs;
static uint32_t    sasi_rem_blks;
static uint8_t     sasi_is_write;
static uint8_t     sasi_data_mode; /* 0=disk, 1=discard, 2=diag_buf_write */
static uint8_t     sasi_sense_key;
static uint32_t    sasi_custom_lun0_secs;
static uint8_t     sasi_diag_buf[512] __attribute__((aligned(4)));

static disk_slot_t g_wb[3]; /* 0=A:, 1=B:, 2=SASI */
static uint8_t     g_wb_flp_bm[2][180];
static uint8_t     g_wb_sasi_bm[16384];
static uint8_t     g_ld_flp_bm[2][180];
static uint8_t     g_ld_sasi_bm[16384];
static uint32_t    g_clus_flp[2][256];
static uint32_t    g_clus_sasi[2048];

static uint32_t slot_ddr_base(uint8_t slot)
{
    return (slot == 0u) ? DDR2_FLOPPY_A
         : (slot == 1u) ? DDR2_FLOPPY_B
         : DDR2_RAMDISK;
}

static uint8_t *wb_bm_ptr(uint8_t slot)
{
    return (slot < 2u) ? g_wb_flp_bm[slot] : g_wb_sasi_bm;
}

static uint8_t *ld_bm_ptr(uint8_t slot)
{
    return (slot < 2u) ? g_ld_flp_bm[slot] : g_ld_sasi_bm;
}

static uint32_t wb_bm_secs(uint8_t slot)
{
    return (slot < 2u) ? 1440u : g_pn.sasi_sectors;
}

static uint32_t slot_bm_bytes(uint8_t slot)
{
    return (slot < 2u) ? 180u : 16384u;
}

static void wb_set_dirty_flag(uint8_t slot, uint8_t val)
{
    if (slot < 2u)
        g_pn.drv_dirty[slot] = val;
    else
        g_pn.sasi_dirty = val;
}

static uint8_t slot_is_loaded(uint8_t slot, uint32_t lba)
{
    if (slot >= 3u || lba >= wb_bm_secs(slot))
        return 1u;
    uint8_t *bm = ld_bm_ptr(slot);
    return (bm[lba >> 3] & (uint8_t)(1u << (lba & 7u))) ? 1u : 0u;
}

static void slot_mark_loaded(uint8_t slot, uint32_t lba)
{
    if (slot >= 3u || !g_wb[slot].valid || !g_wb[slot].lazy_active)
        return;
    disk_slot_t *s = &g_wb[slot];
    if (lba >= s->total_secs)
        return;
    uint8_t *bm = ld_bm_ptr(slot);
    uint8_t mask = (uint8_t)(1u << (lba & 7u));
    if ((bm[lba >> 3] & mask) == 0u) {
        bm[lba >> 3] |= mask;
        s->loaded_cnt++;
        if (s->loaded_cnt >= s->total_secs) {
            s->lazy_active = 0u;
            uart_puts(slot == 0u ? "[LD] Loaded A:\n" : slot == 1u ? "[LD] Loaded B:\n" : "[LD] Loaded SASI\n");
            if (g_pn.osd_visible)
                kvm_osd_redraw();
        }
    }
}

static void wb_clear_slot(uint8_t slot)
{
    if (slot >= 3u)
        return;
    disk_slot_t *s = &g_wb[slot];
    s->valid       = 0u;
    s->err         = 0u;
    s->lazy_active = 0u;
    s->dirty_cnt   = 0u;
    s->scan_idx    = 0u;
    s->first_clus  = 0u;
    s->file_size   = 0u;
    s->hdr_off     = 0u;
    s->total_secs  = 0u;
    s->loaded_cnt  = 0u;
    s->pf_cursor   = 0u;
    s->last_io_us  = 0u;
    s->clus_tbl    = (slot < 2u) ? g_clus_flp[slot] : g_clus_sasi;
    s->clus_cap    = (slot < 2u) ? 256u : 2048u;
    s->clus_stride = 1u;
    s->clus_cached = 0u;

    uint8_t *wbm = wb_bm_ptr(slot);
    uint8_t *lbm = ld_bm_ptr(slot);
    uint32_t bm_bytes = slot_bm_bytes(slot);
    for (uint32_t i = 0u; i < bm_bytes; ++i) {
        wbm[i] = 0u;
        lbm[i] = 0u;
    }
    wb_set_dirty_flag(slot, 0u);
}

static void slot_init_clus_cache(disk_slot_t *s)
{
    uint32_t clus_bytes = (uint32_t)s->vol.spc * 512u;
    if (clus_bytes == 0u)
        clus_bytes = 512u;
    uint32_t num_clus = (s->file_size + clus_bytes - 1u) / clus_bytes;
    if (num_clus == 0u)
        num_clus = 1u;
    uint32_t stride = (num_clus + s->clus_cap - 1u) / s->clus_cap;
    if (stride == 0u)
        stride = 1u;
    s->clus_stride = stride;
    s->clus_tbl[0] = s->first_clus;
    s->clus_cached = (s->first_clus >= 2u) ? 1u : 0u;
}

static uint32_t slot_resolve_clus(disk_slot_t *s, uint32_t cidx)
{
    if (!s || s->clus_cached == 0u || s->clus_stride == 0u)
        return 0u;
    uint32_t ck = cidx / s->clus_stride;
    if (ck >= s->clus_cap)
        ck = s->clus_cap - 1u;

    while (s->clus_cached <= ck) {
        uint32_t cur = s->clus_tbl[s->clus_cached - 1u];
        if (cur < 2u)
            return 0u;
        for (uint32_t k = 0u; k < s->clus_stride; ++k) {
            cur = fat_next_cluster(&s->vol, cur);
            if (cur < 2u)
                return 0u;
        }
        s->clus_tbl[s->clus_cached++] = cur;
    }

    uint32_t cur = s->clus_tbl[ck];
    uint32_t rem = cidx - (ck * s->clus_stride);
    for (uint32_t k = 0u; k < rem; ++k) {
        cur = fat_next_cluster(&s->vol, cur);
        if (cur < 2u)
            return 0u;
    }
    return cur;
}

static int slot_read_file_sector(disk_slot_t *s, uint32_t lba, uint8_t sec[512])
{
    uint32_t foff = (uint32_t)s->hdr_off + (lba << 9);
    if (foff >= s->file_size) {
        for (uint32_t i = 0u; i < 512u; ++i) sec[i] = 0u;
        return 0;
    }
    uint32_t clus_bytes = (uint32_t)s->vol.spc * 512u;
    uint32_t cidx = foff / clus_bytes;
    uint32_t in_clus = foff - (cidx * clus_bytes);
    uint32_t c = slot_resolve_clus(s, cidx);
    if (c < 2u)
        return -1;
    uint32_t sec_idx = in_clus >> 9;
    uint32_t sec_off = in_clus & 511u;
    uint32_t want = s->file_size - foff;
    if (want > 512u) want = 512u;

    if (sec_off == 0u && want == 512u)
        return s->vol.io.read_sec(fat_cluster_lba(&s->vol, c) + sec_idx, sec);

    uint8_t tmp[512] __attribute__((aligned(4)));
    uint32_t rem = want;
    uint32_t dst = 0u;
    while (rem > 0u) {
        uint32_t take = 512u - sec_off;
        if (take > rem) take = rem;
        if (s->vol.io.read_sec(fat_cluster_lba(&s->vol, c) + sec_idx, tmp) != 0)
            return -1;
        for (uint32_t i = 0u; i < take; ++i)
            sec[dst + i] = tmp[sec_off + i];
        dst += take;
        rem -= take;
        sec_off = 0u;
        if (rem > 0u) {
            if (++sec_idx >= s->vol.spc) {
                sec_idx = 0u;
                c = slot_resolve_clus(s, ++cidx);
                if (c < 2u)
                    return -1;
            }
        }
    }
    for (uint32_t i = want; i < 512u; ++i)
        sec[i] = 0u;
    return 0;
}

static int slot_write_file_sector(disk_slot_t *s, uint32_t lba, const uint8_t sec[512])
{
    uint32_t foff = (uint32_t)s->hdr_off + (lba << 9);
    if (foff + 512u > s->file_size)
        return 0; /* Outside file bounds: ignore cleanly */

    uint32_t clus_bytes = (uint32_t)s->vol.spc * 512u;
    uint32_t cidx = foff / clus_bytes;
    uint32_t in_clus = foff - (cidx * clus_bytes);
    uint32_t c = slot_resolve_clus(s, cidx);
    if (c < 2u)
        return -1;
    uint32_t sec_idx = in_clus >> 9;
    uint32_t sec_off = in_clus & 511u;

    if (sec_off == 0u)
        return s->vol.io.write_sec(fat_cluster_lba(&s->vol, c) + sec_idx, sec);

    uint8_t tmp[512] __attribute__((aligned(4)));
    uint32_t rem = 512u;
    uint32_t src = 0u;
    while (rem > 0u) {
        uint32_t take = 512u - sec_off;
        if (take > rem) take = rem;
        uint32_t phys = fat_cluster_lba(&s->vol, c) + sec_idx;
        if (s->vol.io.read_sec(phys, tmp) != 0)
            return -1;
        for (uint32_t i = 0u; i < take; ++i)
            tmp[sec_off + i] = sec[src + i];
        if (s->vol.io.write_sec(phys, tmp) != 0)
            return -1;
        src += take;
        rem -= take;
        sec_off = 0u;
        if (rem > 0u) {
            if (++sec_idx >= s->vol.spc) {
                sec_idx = 0u;
                c = slot_resolve_clus(s, ++cidx);
                if (c < 2u)
                    return -1;
            }
        }
    }
    return 0;
}

static int slot_load_one_sector(uint8_t slot, uint32_t lba)
{
    disk_slot_t *s = &g_wb[slot];
    if (!s->valid || lba >= s->total_secs)
        return -1;
    uint8_t sec[512] __attribute__((aligned(4)));
    if (slot_read_file_sector(s, lba, sec) != 0)
        return -1;
    ddr_copy_to_ddr(slot_ddr_base(slot) + (lba << 9), sec, 512u);
    slot_mark_loaded(slot, lba);
    return 0;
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
    disk_slot_t *wb = &g_wb[slot];
    uint8_t sec[512] __attribute__((aligned(4)));
    ddr_copy_from_ddr(sec, slot_ddr_base(slot) + (lba << 9), 512u);
    if (slot_write_file_sector(wb, lba, sec) != 0) {
        wb->valid       = 0u;
        wb->lazy_active = 0u;
        wb->err         = 1u;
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
    slot_init_clus_cache(&g_wb[slot]);
    if (slot < 2u)
        g_pn.drv_src[slot] = (dev == FAT_DEV_USB) ? 2u : 1u;
    else
        g_pn.sasi_src = (dev == FAT_DEV_USB) ? 2u : 1u;
}

uint32_t blk_dirty_count(uint8_t slot)
{
    return (slot < 3u) ? g_wb[slot].dirty_cnt : 0u;
}

uint8_t blk_load_percent(uint8_t slot)
{
    if (slot >= 3u || !g_wb[slot].lazy_active || g_wb[slot].total_secs == 0u)
        return 100u;
    uint32_t pct = (g_wb[slot].loaded_cnt * 100u) / g_wb[slot].total_secs;
    return (pct >= 100u) ? 99u : (uint8_t)pct;
}

int blk_ensure_loaded(uint8_t slot)
{
    if (slot >= 3u || !g_wb[slot].lazy_active)
        return 0;
    disk_slot_t *s = &g_wb[slot];
    for (uint32_t lba = 0u; lba < s->total_secs && s->lazy_active; ++lba) {
        if (!slot_is_loaded(slot, lba)) {
            if (slot_load_one_sector(slot, lba) != 0) {
                s->lazy_active = 0u;
                uart_puts("[LD] Read error!\n");
                return -1;
            }
        }
    }
    return 0;
}

int blk_flush_drive(uint8_t slot)
{
    if (slot >= 3u || !g_wb[slot].valid || g_wb[slot].dirty_cnt == 0u)
        return 0;
    disk_slot_t *wb = &g_wb[slot];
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
    if (blk_ensure_loaded(drv) != 0)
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

static void copy_name(char *dst, const char *src, uint32_t cap)
{
    uint32_t k = 0u;
    if (src) {
        while (src[k] && k + 1u < cap) {
            dst[k] = src[k];
            ++k;
        }
    }
    dst[k] = '\0';
}

/* Fast (<10 ms) FAT16 MBR + BPB + zeroed FAT/root initialization for one SASI LUN */
static void blk_ramdisk_init_fat16(uint8_t lun)
{
    uint32_t base = DDR2_RAMDISK + ((lun != 0u) ? RAMDISK_LUN_BYTES : 0u);
    uint32_t total_secs = (g_pn.ramdisk_mode != 0u) ? RAMDISK_SECTORS : RAMDISK_LUN32_SEC;
    uint32_t part_secs = total_secs - 1u;
    uint8_t  sec[512] __attribute__((aligned(4)));

    for (uint32_t i = 0u; i < 512u; ++i)
        sec[i] = 0u;

    /* MBR Partition Entry 0 at 0x1BE */
    uint8_t *pe = sec + 0x1BEu;
    pe[0] = 0x80u;
    pe[1] = 0u; pe[2] = 2u; pe[3] = 0u;
    pe[4] = (part_secs > 65535u) ? 0x06u : 0x04u;
    pe[5] = 3u; pe[6] = 17u; pe[7] = 0xFEu;
    put_le32(pe + 8u, 1u);
    put_le32(pe + 12u, part_secs);
    sec[510] = 0x55u;
    sec[511] = 0xAAu;
    ddr_copy_to_ddr(base, sec, 512u);

    /* FAT16 Volume Boot Record (BPB) at LBA 1 */
    for (uint32_t i = 0u; i < 512u; ++i)
        sec[i] = 0u;
    sec[0] = 0xEBu; sec[1] = 0x3Cu; sec[2] = 0x90u;
    static const uint8_t oem[8] = {'P','A','N','O','N','M','B','S'};
    for (uint32_t i = 0u; i < 8u; ++i) sec[3u + i] = oem[i];

    uint8_t  spc = 64u;
    uint16_t spf = (part_secs > 65535u) ? 16u : 8u;
    put_le16(sec + 11u, 512u);
    sec[13] = spc;
    put_le16(sec + 14u, 1u);
    sec[16] = 2u;
    put_le16(sec + 17u, 512u);
    if (part_secs <= 65535u) {
        put_le16(sec + 19u, (uint16_t)part_secs);
    } else {
        put_le16(sec + 19u, 0u);
        put_le32(sec + 32u, part_secs);
    }
    sec[21] = 0xF8u;
    put_le16(sec + 22u, spf);
    put_le16(sec + 24u, 17u);
    put_le16(sec + 26u, 4u);
    put_le32(sec + 28u, 1u);
    sec[510] = 0x55u;
    sec[511] = 0xAAu;
    ddr_copy_to_ddr(base + 512u, sec, 512u);

    uint32_t meta_secs = (uint32_t)spf * 2u + 32u;
    ddr_zero_words(base + (2u << 9), meta_secs << 9);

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
    g_pn.sasi_name[0]     = '\0';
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
    sasi_data_mode        = 0u;
    sasi_sense_key        = 0u;
    sasi_custom_lun0_secs = 0u;
    for (uint32_t i = 0u; i < 512u; ++i)
        sasi_diag_buf[i] = 0u;
    blk_ramdisk_format_all();
}

int blk_mount_floppy_from_buf(uint8_t drv, const uint8_t *src, uint32_t len, const char *name)
{
    if (drv > 1u || !src || len < 512u)
        return -1;

    (void)blk_flush_drive(drv);
    wb_clear_slot(drv);

    uint32_t off = 0u;
    if (len >= (FLOPPY_RAW_SIZE + FLOPPY_PCM_HDR) &&
        src[0] == 'P' && src[1] == 'C' && src[2] == 'M' && src[3] == 0u) {
        off = FLOPPY_PCM_HDR;
        len -= FLOPPY_PCM_HDR;
    }
    if (len > FLOPPY_RAW_SIZE)
        len = FLOPPY_RAW_SIZE;

    uint32_t dst_base = (drv == 0u) ? DDR2_FLOPPY_A : DDR2_FLOPPY_B;
    uint32_t src_addr = (uint32_t)(uintptr_t)(src + off);
    if (src_addr >= DDR3_BASE)
        ddr_copy_ddr_to_ddr(dst_base, src_addr, len);
    else
        ddr_copy_to_ddr(dst_base, src + off, len);

    if (len < FLOPPY_RAW_SIZE)
        ddr_zero_words(dst_base + len, FLOPPY_RAW_SIZE - len);

    g_pn.drv_present[drv] = 1u;
    g_pn.drv_wp[drv]      = 0u;
    g_pn.drv_dirty[drv]   = 0u;
    g_pn.drv_src[drv]     = 0u;
    copy_name((drv == 0u) ? g_pn.drv_a_name : g_pn.drv_b_name, name, sizeof(g_pn.drv_a_name));
    nmb_apply_ctrl();
    return 0;
}

int blk_mount_floppy_lazy(uint8_t drv, uint8_t dev, uint32_t first_clus,
                          uint32_t file_size, const char *name)
{
    if (drv > 1u || first_clus < 2u || file_size < 512u || file_size > (FLOPPY_RAW_SIZE + 64u))
        return -1;

    (void)blk_flush_drive(drv);
    wb_clear_slot(drv);

    disk_slot_t *s = &g_wb[drv];
    if (fat_mount(&s->vol, (fat_dev_t)dev) != 0)
        return -1;

    s->valid       = 1u;
    s->dev         = dev;
    s->hdr_off     = 0u;
    s->first_clus  = first_clus;
    s->file_size   = file_size;
    s->total_secs  = 1440u;
    s->loaded_cnt  = 0u;
    s->pf_cursor   = 0u;
    s->last_wr_us  = SYS_TIME_LO;
    s->last_io_us  = SYS_TIME_LO;
    slot_init_clus_cache(s);

    /* Read only sector 0 to detect 13-byte RM Nimbus PCM\0 header */
    uint8_t sec0[512] __attribute__((aligned(4)));
    if (slot_read_file_sector(s, 0u, sec0) != 0) {
        wb_clear_slot(drv);
        return -1;
    }
    s->lazy_active = 1u;
    if (file_size >= (FLOPPY_RAW_SIZE + FLOPPY_PCM_HDR) &&
        sec0[0] == 'P' && sec0[1] == 'C' && sec0[2] == 'M' && sec0[3] == 0u) {
        s->hdr_off = FLOPPY_PCM_HDR;
    } else {
        ddr_copy_to_ddr(slot_ddr_base(drv), sec0, 512u);
        slot_mark_loaded(drv, 0u);
    }

    g_pn.drv_present[drv] = 1u;
    g_pn.drv_wp[drv]      = 0u;
    g_pn.drv_dirty[drv]   = 0u;
    g_pn.drv_src[drv]     = (dev == FAT_DEV_USB) ? 2u : 1u;
    copy_name((drv == 0u) ? g_pn.drv_a_name : g_pn.drv_b_name, name, sizeof(g_pn.drv_a_name));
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
    ddr_zero_words(base, FLOPPY_RAW_SIZE);

    uint8_t sec[512] __attribute__((aligned(4)));
    for (uint32_t i = 0u; i < 512u; ++i)
        sec[i] = 0u;
    sec[0] = 0xEBu; sec[1] = 0x3Cu; sec[2] = 0x90u;
    static const uint8_t oem[8] = {'N','I','M','B','U','S','P','R'};
    for (uint32_t i = 0u; i < 8u; ++i) sec[3u + i] = oem[i];
    put_le16(sec + 11u, 512u);
    sec[13] = 2u;
    put_le16(sec + 14u, 1u);
    sec[16] = 2u;
    put_le16(sec + 17u, 112u);
    put_le16(sec + 19u, 1440u);
    sec[21] = 0xF9u;
    put_le16(sec + 22u, 3u);
    put_le16(sec + 24u, 9u);
    put_le16(sec + 26u, 2u);
    sec[38] = 0x29u;
    put_le32(sec + 39u, 0x20260720u);
    static const uint8_t lbl[11] = {'B','L','A','N','K','7','2','0',' ',' ',' '};
    for (uint32_t i = 0u; i < 11u; ++i) sec[43u + i] = lbl[i];
    static const uint8_t fst[8] = {'F','A','T','1','2',' ',' ',' '};
    for (uint32_t i = 0u; i < 8u; ++i) sec[54u + i] = fst[i];
    sec[510] = 0x55u;
    sec[511] = 0xAAu;
    ddr_copy_to_ddr(base, sec, 512u);

    REG32(base + (1u << 9)) = 0x00FFFFF9u;
    REG32(base + (4u << 9)) = 0x00FFFFF9u;

    g_pn.drv_present[drv] = 1u;
    g_pn.drv_wp[drv]      = 0u;
    g_pn.drv_dirty[drv]   = 0u;
    g_pn.drv_src[drv]     = 0u;
    copy_name((drv == 0u) ? g_pn.drv_a_name : g_pn.drv_b_name, "BLANK720.IMG", sizeof(g_pn.drv_a_name));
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

int blk_mount_sasi_lazy(uint8_t dev, uint32_t first_clus,
                        uint32_t file_size, const char *name)
{
    uint32_t secs = file_size >> 9;
    if (first_clus < 2u || secs == 0u || file_size > RAMDISK_BYTES)
        return -1;
    if (secs > RAMDISK_SECTORS)
        secs = RAMDISK_SECTORS;

    (void)blk_flush_drive(2u);
    wb_clear_slot(2u);

    disk_slot_t *s = &g_wb[2];
    if (fat_mount(&s->vol, (fat_dev_t)dev) != 0)
        return -1;

    s->valid       = 1u;
    s->dev         = dev;
    s->hdr_off     = 0u;
    s->first_clus  = first_clus;
    s->file_size   = file_size;
    s->total_secs  = secs;
    s->loaded_cnt  = 0u;
    s->pf_cursor   = 0u;
    s->lazy_active = 1u;
    s->last_wr_us  = SYS_TIME_LO;
    s->last_io_us  = SYS_TIME_LO;
    slot_init_clus_cache(s);

    sasi_custom_lun0_secs = secs;
    g_pn.sasi_sectors     = secs;
    g_pn.sasi_dirty       = 0u;
    g_pn.sasi_src         = (dev == FAT_DEV_USB) ? 2u : 1u;
    copy_name(g_pn.sasi_name, name, sizeof(g_pn.sasi_name));
    return 0;
}

/* ------------------------------------------------------------------------- */
/* FDC & SASI buffer burst transfers (4 words at a time on DDR3)             */
/* ------------------------------------------------------------------------- */
static void ddr_to_byte_buf(uint32_t buf_base, uint32_t ddr_addr)
{
    volatile const uint32_t *sp = (volatile const uint32_t *)(uintptr_t)ddr_addr;
    for (uint32_t g = 0u; g < 32u; ++g) {
        uint32_t w0 = sp[0];
        uint32_t w1 = sp[1];
        uint32_t w2 = sp[2];
        uint32_t w3 = sp[3];
        sp += 4;
        uint32_t b = g << 4;
        REG8(buf_base + b + 0u)  = (uint8_t)(w0);       REG8(buf_base + b + 1u)  = (uint8_t)(w0 >> 8);
        REG8(buf_base + b + 2u)  = (uint8_t)(w0 >> 16); REG8(buf_base + b + 3u)  = (uint8_t)(w0 >> 24);
        REG8(buf_base + b + 4u)  = (uint8_t)(w1);       REG8(buf_base + b + 5u)  = (uint8_t)(w1 >> 8);
        REG8(buf_base + b + 6u)  = (uint8_t)(w1 >> 16); REG8(buf_base + b + 7u)  = (uint8_t)(w1 >> 24);
        REG8(buf_base + b + 8u)  = (uint8_t)(w2);       REG8(buf_base + b + 9u)  = (uint8_t)(w2 >> 8);
        REG8(buf_base + b + 10u) = (uint8_t)(w2 >> 16); REG8(buf_base + b + 11u) = (uint8_t)(w2 >> 24);
        REG8(buf_base + b + 12u) = (uint8_t)(w3);       REG8(buf_base + b + 13u) = (uint8_t)(w3 >> 8);
        REG8(buf_base + b + 14u) = (uint8_t)(w3 >> 16); REG8(buf_base + b + 15u) = (uint8_t)(w3 >> 24);
    }
}

static void byte_buf_to_ddr(uint32_t ddr_addr, uint32_t buf_base)
{
    volatile uint32_t *dp = (volatile uint32_t *)(uintptr_t)ddr_addr;
    for (uint32_t g = 0u; g < 32u; ++g) {
        uint32_t b = g << 4;
        uint32_t w0 = (uint32_t)REG8(buf_base + b + 0u)
                    | ((uint32_t)REG8(buf_base + b + 1u) << 8)
                    | ((uint32_t)REG8(buf_base + b + 2u) << 16)
                    | ((uint32_t)REG8(buf_base + b + 3u) << 24);
        uint32_t w1 = (uint32_t)REG8(buf_base + b + 4u)
                    | ((uint32_t)REG8(buf_base + b + 5u) << 8)
                    | ((uint32_t)REG8(buf_base + b + 6u) << 16)
                    | ((uint32_t)REG8(buf_base + b + 7u) << 24);
        uint32_t w2 = (uint32_t)REG8(buf_base + b + 8u)
                    | ((uint32_t)REG8(buf_base + b + 9u) << 8)
                    | ((uint32_t)REG8(buf_base + b + 10u) << 16)
                    | ((uint32_t)REG8(buf_base + b + 11u) << 24);
        uint32_t w3 = (uint32_t)REG8(buf_base + b + 12u)
                    | ((uint32_t)REG8(buf_base + b + 13u) << 8)
                    | ((uint32_t)REG8(buf_base + b + 14u) << 16)
                    | ((uint32_t)REG8(buf_base + b + 15u) << 24);
        dp[0] = w0;
        dp[1] = w1;
        dp[2] = w2;
        dp[3] = w3;
        dp += 4;
    }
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
        NMB_FDC_ACK = 3u;
        return;
    }

    g_pn.fdc_ops++;
    uint32_t lba  = ((uint32_t)trk * 2u + side) * 9u + (uint32_t)(sec - 1u);
    uint32_t base = slot_ddr_base(drv) + (lba << 9);

    if (!wr) {
        if (g_wb[drv].lazy_active && !slot_is_loaded(drv, lba)) {
            if (slot_load_one_sector(drv, lba) != 0) {
                NMB_FDC_ACK = 3u;
                return;
            }
        }
        ddr_to_byte_buf(NMB_FDC_BUF_BASE, base);
    } else {
        byte_buf_to_ddr(base, NMB_FDC_BUF_BASE);
        slot_mark_loaded(drv, lba);
        wb_mark_dirty(drv, lba);
    }
    g_wb[drv].last_io_us = SYS_TIME_LO;
    NMB_FDC_ACK = 1u;
}

static void sasi_send_resp(uint8_t phase, uint16_t len, uint8_t status, uint8_t more)
{
    NMB_SASI_RESP = ((uint32_t)(phase & 7u))
                  | (((uint32_t)(len & 0x3FFu)) << 3)
                  | (((uint32_t)status) << 13)
                  | (((uint32_t)(more & 1u)) << 21);
}

static int sasi_load_sector_to_buf(uint32_t base_addr, uint32_t lba)
{
    if (sasi_custom_lun0_secs != 0u && g_wb[2].lazy_active) {
        if (!slot_is_loaded(2u, lba)) {
            if (slot_load_one_sector(2u, lba) != 0)
                return -1;
        }
        g_wb[2].last_io_us = SYS_TIME_LO;
    }
    ddr_to_byte_buf(NMB_SASI_BUF_BASE, base_addr + (lba << 9));
    return 0;
}

static void sasi_store_buf_to_sector(uint32_t base_addr, uint32_t lba)
{
    byte_buf_to_ddr(base_addr + (lba << 9), NMB_SASI_BUF_BASE);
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
        if (lun != 0u)
            return -2;
        *base_out = DDR2_RAMDISK;
        *secs_out = RAMDISK_SECTORS;
        return 0;
    }
    if (lun > 1u)
        return -2;
    *base_out = DDR2_RAMDISK + ((lun != 0u) ? RAMDISK_LUN_BYTES : 0u);
    *secs_out = RAMDISK_LUN32_SEC;
    return 0;
}

/* Determine expected DATA_OUT byte count for RM Nimbus BIOS 0xA109 init commands
 * (Xebec 0x0C, or controller-type-2 opcode at sec0[0x21] such as 0x10 / 0x15 / 0xC2). */
static uint16_t sasi_bios_init_param_len(uint32_t lun_base, uint8_t op, uint16_t fallback)
{
    if (sasi_custom_lun0_secs != 0u && lun_base == DDR2_RAMDISK &&
        g_wb[2].lazy_active && !slot_is_loaded(2u, 0u)) {
        (void)slot_load_one_sector(2u, 0u);
    }
    uint8_t b0    = REG8(lun_base + 0x00u);
    uint8_t ctype = REG8(lun_base + 0x1Eu);
    uint8_t plen  = REG8(lun_base + 0x20u);
    uint8_t cop   = REG8(lun_base + 0x21u);
    if (((b0 & 0xFDu) == 0xE9u) && plen >= 1u && plen <= 0x15u) {
        if (ctype == 0x02u && cop == op && plen >= 2u)
            return (uint16_t)(plen - 1u);
        if (ctype != 0x02u && op == 0x0Cu)
            return (uint16_t)plen;
    }
    return fallback;
}

static void serve_sasi_cdb(void)
{
    g_pn.sasi_ops++;
    sasi_data_mode = 0u;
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

    /* REQUEST SENSE (works even after an invalid-LUN error) */
    if (op == 0x03u) {
        if (cdb[4] > 4u) {
            uint16_t len = (cdb[4] > 18u) ? 18u : (uint16_t)cdb[4];
            for (uint16_t i = 0u; i < len; ++i)
                REG8(NMB_SASI_BUF_BASE + i) = 0u;
            REG8(NMB_SASI_BUF_BASE + 0u) = 0x70u;
            REG8(NMB_SASI_BUF_BASE + 2u) = (uint8_t)(sasi_sense_key & 0x0Fu);
            if (len > 7u)
                REG8(NMB_SASI_BUF_BASE + 7u) = 10u;
            sasi_sense_key = 0u;
            sasi_send_resp(2u, len, 0x00u, 0u);
        } else {
            REG8(NMB_SASI_BUF_BASE + 0u) = sasi_sense_key;
            REG8(NMB_SASI_BUF_BASE + 1u) = (uint8_t)(lun << 5);
            REG8(NMB_SASI_BUF_BASE + 2u) = 0u;
            REG8(NMB_SASI_BUF_BASE + 3u) = 0u;
            sasi_sense_key = 0u;
            sasi_send_resp(2u, 4u, 0x00u, 0u);
        }
        return;
    }

    uint32_t lun_base = DDR2_RAMDISK;
    uint32_t lun_secs = 0u;
    int lun_rc = sasi_resolve_lun(lun, &lun_base, &lun_secs);
    if (lun_rc < 0) {
        sasi_sense_key = (lun_rc == -1) ? 0x02u : 0x05u;
        sasi_send_resp(4u, 0u, 0x02u, 0u);
        return;
    }

    if (op == 0x00u || op == 0x01u || op == 0x0Bu ||
        op == 0x05u || op == 0x06u || op == 0x07u ||
        op == 0x2Fu || op == 0xE0u || op == 0xE3u || op == 0xE4u) {
        /* TUR / REZERO / SEEK / CHECK_TRACK / FORMAT_TRACK / FORMAT_BAD / VERIFY / DIAGS */
        sasi_sense_key = 0u;
        sasi_send_resp(4u, 0u, 0x00u, 0u);
    } else if (op == 0x04u) {
        /* FORMAT UNIT: re-init RAMDisk FAT16 if no custom .img; handle SCSI FmtData */
        if (sasi_custom_lun0_secs == 0u)
            blk_ramdisk_init_fat16(lun);
        sasi_sense_key = 0u;
        if ((cdb[1] & 0x10u) != 0u) {
            sasi_is_write  = 1u;
            sasi_data_mode = 1u;
            sasi_rem_blks  = 0u;
            sasi_send_resp(3u, 4u, 0x00u, 0u);
        } else {
            sasi_send_resp(4u, 0u, 0x00u, 0u);
        }
    } else if (op == 0x0Cu) {
        /* Xebec Initialize Drive Characteristics: accept & discard DATA_OUT params */
        uint16_t dlen = sasi_bios_init_param_len(lun_base, op, 8u);
        sasi_is_write  = 1u;
        sasi_data_mode = 1u;
        sasi_rem_blks  = 0u;
        sasi_sense_key = 0u;
        sasi_send_resp(3u, dlen, 0x00u, 0u);
    } else if (op == 0x0Eu) {
        /* Xebec S1410 READ SECTOR BUFFER (loopback diagnostic) */
        for (uint32_t i = 0u; i < 512u; ++i)
            REG8(NMB_SASI_BUF_BASE + i) = sasi_diag_buf[i];
        sasi_sense_key = 0u;
        sasi_send_resp(2u, 512u, 0x00u, 0u);
    } else if (op == 0x0Fu) {
        /* Xebec S1410 WRITE SECTOR BUFFER (loopback diagnostic) */
        sasi_is_write  = 1u;
        sasi_data_mode = 2u;
        sasi_rem_blks  = 0u;
        sasi_sense_key = 0u;
        sasi_send_resp(3u, 512u, 0x00u, 0u);
    } else if (op == 0x15u) {
        /* MODE SELECT(6): accept & discard parameter list if length > 0 */
        uint16_t dlen = (cdb[4] > 0u) ? (uint16_t)cdb[4] : sasi_bios_init_param_len(lun_base, op, 0u);
        sasi_sense_key = 0u;
        if (dlen > 0u) {
            sasi_is_write  = 1u;
            sasi_data_mode = 1u;
            sasi_rem_blks  = 0u;
            sasi_send_resp(3u, dlen, 0x00u, 0u);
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
        if (sasi_load_sector_to_buf(sasi_cur_base, sasi_cur_lba) != 0) {
            sasi_sense_key = 0x11u;
            sasi_rem_blks  = 0u;
            sasi_send_resp(4u, 0u, 0x02u, 0u);
            return;
        }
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
        /* INQUIRY (up to 36 bytes) */
        static const uint8_t inq[36] = {
            0x00, 0x00, 0x01, 0x01, 31, 0, 0, 0,
            'P','a','n','o','N','i','m','b',
            'S','A','S','I',' ','R','A','M','D','i','s','k',' ','6','4','M',
            '0','2','0','0'
        };
        uint16_t len = (cdb[4] < 36u) ? (uint16_t)cdb[4] : 36u;
        if (len == 0u) {
            sasi_send_resp(4u, 0u, 0x00u, 0u);
        } else {
            for (uint16_t i = 0u; i < len; ++i)
                REG8(NMB_SASI_BUF_BASE + i) = inq[i];
            sasi_send_resp(2u, len, 0x00u, 0u);
        }
    } else if (op == 0x1Au) {
        /* MODE SENSE(6) with 8-byte block descriptor */
        uint8_t ms[12];
        ms[0]  = 11u;
        ms[1]  = 0u;
        ms[2]  = 0u;
        ms[3]  = 8u;
        ms[4]  = 0u;
        ms[5]  = (uint8_t)(lun_secs >> 16);
        ms[6]  = (uint8_t)(lun_secs >> 8);
        ms[7]  = (uint8_t)(lun_secs);
        ms[8]  = 0u;
        ms[9]  = 0x00u;
        ms[10] = 0x02u;
        ms[11] = 0x00u;
        uint16_t len = (cdb[4] < 12u) ? (uint16_t)cdb[4] : 12u;
        if (len == 0u) {
            sasi_send_resp(4u, 0u, 0x00u, 0u);
        } else {
            for (uint16_t i = 0u; i < len; ++i)
                REG8(NMB_SASI_BUF_BASE + i) = ms[i];
            sasi_send_resp(2u, len, 0x00u, 0u);
        }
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
    } else if (op == 0x37u) {
        /* READ DEFECT DATA(10) — required by RM Nimbus HDFORM.EXE */
        uint16_t alloc_len = (uint16_t)(((uint16_t)cdb[7] << 8) | cdb[8]);
        REG8(NMB_SASI_BUF_BASE + 0u) = 0x00u;
        REG8(NMB_SASI_BUF_BASE + 1u) = (uint8_t)(cdb[2] & 0x1Fu);
        REG8(NMB_SASI_BUF_BASE + 2u) = 0x00u;
        REG8(NMB_SASI_BUF_BASE + 3u) = 0x00u;
        sasi_sense_key = 0u;
        if (alloc_len == 0u)
            sasi_send_resp(4u, 0u, 0x00u, 0u);
        else
            sasi_send_resp(2u, (alloc_len < 4u) ? alloc_len : 4u, 0x00u, 0u);
    } else {
        /* Handle RM BIOS 0xA109 drive-parameter DATA_OUT opcodes (e.g. 0x10) */
        static const char hx[16] = "0123456789ABCDEF";
        uint16_t dlen = sasi_bios_init_param_len(lun_base, op, (op == 0x10u) ? 8u : 0u);
        if (dlen > 0u) {
            uart_puts("[SASI] init op=0x");
            uart_putc(hx[(op >> 4) & 0xFu]);
            uart_putc(hx[op & 0xFu]);
            uart_puts(" len=0x");
            uart_putc(hx[(dlen >> 4) & 0xFu]);
            uart_putc(hx[dlen & 0xFu]);
            uart_putc('\n');
            sasi_is_write  = 1u;
            sasi_data_mode = 1u;
            sasi_rem_blks  = 0u;
            sasi_sense_key = 0u;
            sasi_send_resp(3u, dlen, 0x00u, 0u);
        } else {
            uart_puts("[SASI] op=0x");
            uart_putc(hx[(op >> 4) & 0xFu]);
            uart_putc(hx[op & 0xFu]);
            uart_putc('\n');
            sasi_send_resp(4u, 0u, 0x00u, 0u);
        }
    }
}

static void serve_sasi_data(void)
{
    if (sasi_data_mode == 1u) {
        sasi_data_mode = 0u;
        sasi_send_resp(4u, 0u, 0x00u, 0u);
        return;
    }
    if (sasi_data_mode == 2u) {
        for (uint32_t i = 0u; i < 512u; ++i)
            sasi_diag_buf[i] = REG8(NMB_SASI_BUF_BASE + i);
        sasi_data_mode = 0u;
        sasi_send_resp(4u, 0u, 0x00u, 0u);
        return;
    }
    if (sasi_is_write) {
        sasi_store_buf_to_sector(sasi_cur_base, sasi_cur_lba);
        if (sasi_custom_lun0_secs != 0u) {
            slot_mark_loaded(2u, sasi_cur_lba);
            wb_mark_dirty(2u, sasi_cur_lba);
            g_wb[2].last_io_us = SYS_TIME_LO;
        }
        sasi_cur_lba++;
        if (sasi_rem_blks > 0u)
            sasi_rem_blks--;
        if (sasi_rem_blks > 0u)
            sasi_send_resp(3u, 512u, 0x00u, 1u);
        else
            sasi_send_resp(4u, 0u, 0x00u, 0u);
    } else {
        if (sasi_rem_blks > 0u) {
            if (sasi_load_sector_to_buf(sasi_cur_base, sasi_cur_lba) != 0) {
                sasi_sense_key = 0x11u;
                sasi_rem_blks  = 0u;
                sasi_send_resp(4u, 0u, 0x02u, 0u);
                return;
            }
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
    uint8_t did_work = 0u;
    uint32_t st = NMB_STAT;
    if (st & NMB_STAT_FDC_REQ) {
        serve_fdc(st);
        did_work = 1u;
    }
    if (st & NMB_STAT_SASI_CDB) {
        serve_sasi_cdb();
        did_work = 1u;
    } else if (st & NMB_STAT_SASI_DAT) {
        serve_sasi_data();
        did_work = 1u;
    }

    uint32_t now = SYS_TIME_LO;

    /* Lazy idle write-back flush (up to WB_MAX_PER_POLL sectors per slot) */
    for (uint8_t slot = 0u; slot < 3u; ++slot) {
        disk_slot_t *wb = &g_wb[slot];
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
                did_work = 1u;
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

    /* Idle background lazy prefetch (up to PF_MAX_PER_POLL sectors, 1 slot per poll) */
    if (!did_work) {
        for (uint8_t slot = 0u; slot < 3u; ++slot) {
            disk_slot_t *s = &g_wb[slot];
            if (!s->valid || !s->lazy_active)
                continue;
            if ((uint32_t)(now - s->last_io_us) < PF_IDLE_DELAY_US)
                continue;
            uint8_t *lbm = ld_bm_ptr(slot);
            uint32_t prefetched = 0u;
            while (prefetched < PF_MAX_PER_POLL && s->lazy_active) {
                while (s->pf_cursor < s->total_secs) {
                    if ((s->pf_cursor & 7u) == 0u && lbm[s->pf_cursor >> 3] == 0xFFu) {
                        s->pf_cursor += 8u;
                        continue;
                    }
                    if (!slot_is_loaded(slot, s->pf_cursor))
                        break;
                    s->pf_cursor++;
                }
                if (s->pf_cursor >= s->total_secs) {
                    s->lazy_active = 0u;
                    break;
                }
                uint32_t lba = s->pf_cursor++;
                if (slot_load_one_sector(slot, lba) != 0) {
                    s->lazy_active = 0u;
                    uart_puts("[LD] Read error!\n");
                    break;
                }
                prefetched++;
            }
            break;
        }
    }
}
