/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus Block Server: WD2793 Floppy (DDR2 PCM/Raw) & SASI/SCSI Hard Disk (DDR2) */

#include "regs.h"

static uint32_t sasi_cur_lba;
static uint32_t sasi_rem_blks;
static uint8_t  sasi_is_write;
static uint8_t  sasi_sense_key;

void blk_init(void)
{
    sasi_cur_lba   = 0u;
    sasi_rem_blks  = 0u;
    sasi_is_write  = 0u;
    sasi_sense_key = 0u;
}

int blk_mount_floppy_from_buf(uint8_t drv, const uint8_t *src, uint32_t len, const char *name)
{
    if (drv > 1u || !src || len < 512u)
        return -1;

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
    if (drv == 0u && name) {
        uint32_t k = 0u;
        for (; name[k] && k < 23u; ++k) g_pn.drv_a_name[k] = name[k];
        g_pn.drv_a_name[k] = '\0';
    }
    nmb_apply_ctrl();
    return 0;
}

int blk_mount_sasi_from_ddr2(uint32_t byte_len)
{
    g_pn.sasi_sectors = byte_len >> 9;
    return (g_pn.sasi_sectors > 0u) ? 0 : -1;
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

static void sasi_load_sector_to_buf(uint32_t lba)
{
    uint32_t base = DDR2_SASI_HD + (lba << 9);
    for (uint32_t w = 0u; w < 128u; ++w) {
        uint32_t v = REG32(base + (w << 2));
        uint32_t b = w << 2;
        REG8(NMB_SASI_BUF_BASE + b + 0u) = (uint8_t)(v & 0xFFu);
        REG8(NMB_SASI_BUF_BASE + b + 1u) = (uint8_t)((v >> 8) & 0xFFu);
        REG8(NMB_SASI_BUF_BASE + b + 2u) = (uint8_t)((v >> 16) & 0xFFu);
        REG8(NMB_SASI_BUF_BASE + b + 3u) = (uint8_t)((v >> 24) & 0xFFu);
    }
}

static void sasi_store_buf_to_sector(uint32_t lba)
{
    uint32_t base = DDR2_SASI_HD + (lba << 9);
    for (uint32_t w = 0u; w < 128u; ++w) {
        uint32_t b = w << 2;
        uint32_t v = (uint32_t)REG8(NMB_SASI_BUF_BASE + b + 0u)
                   | ((uint32_t)REG8(NMB_SASI_BUF_BASE + b + 1u) << 8)
                   | ((uint32_t)REG8(NMB_SASI_BUF_BASE + b + 2u) << 16)
                   | ((uint32_t)REG8(NMB_SASI_BUF_BASE + b + 3u) << 24);
        REG32(base + (w << 2)) = v;
    }
}

static void serve_sasi_cdb(void)
{
    uint32_t w0 = NMB_SASI_CDB0;
    uint32_t w1 = NMB_SASI_CDB1;
    uint32_t w2 = NMB_SASI_CDB2;
    uint8_t cdb[10];
    cdb[0] = (uint8_t)(w0);       cdb[1] = (uint8_t)(w0 >> 8);
    cdb[2] = (uint8_t)(w0 >> 16); cdb[3] = (uint8_t)(w0 >> 24);
    cdb[4] = (uint8_t)(w1);       cdb[5] = (uint8_t)(w1 >> 8);
    cdb[6] = (uint8_t)(w1 >> 16); cdb[7] = (uint8_t)(w1 >> 24);
    cdb[8] = (uint8_t)(w2);       cdb[9] = (uint8_t)(w2 >> 8);

    if (g_pn.sasi_sectors == 0u) {
        sasi_sense_key = 0x02u; /* Not Ready */
        sasi_send_resp(4u, 0u, 0x02u, 0u);
        return;
    }

    uint8_t op = cdb[0];
    if (op == 0x00u) {
        /* TEST UNIT READY */
        sasi_sense_key = 0u;
        sasi_send_resp(4u, 0u, 0x00u, 0u);
    } else if (op == 0x03u) {
        /* REQUEST SENSE (4 bytes SASI) */
        REG8(NMB_SASI_BUF_BASE + 0u) = sasi_sense_key;
        REG8(NMB_SASI_BUF_BASE + 1u) = 0u;
        REG8(NMB_SASI_BUF_BASE + 2u) = 0u;
        REG8(NMB_SASI_BUF_BASE + 3u) = 0u;
        sasi_sense_key = 0u;
        sasi_send_resp(2u, 4u, 0x00u, 0u);
    } else if (op == 0x08u || op == 0x28u) {
        /* READ(6) / READ(10) */
        uint32_t lba = (op == 0x08u)
            ? (((uint32_t)(cdb[1] & 0x1Fu) << 16) | ((uint32_t)cdb[2] << 8) | cdb[3])
            : (((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) | ((uint32_t)cdb[4] << 8) | cdb[5]);
        uint32_t cnt = (op == 0x08u)
            ? (cdb[4] ? (uint32_t)cdb[4] : 256u)
            : (((uint32_t)cdb[7] << 8) | cdb[8]);
        if (cnt == 0u || lba + cnt > g_pn.sasi_sectors) {
            sasi_sense_key = 0x21u;
            sasi_send_resp(4u, 0u, 0x02u, 0u);
            return;
        }
        sasi_cur_lba  = lba;
        sasi_rem_blks = cnt;
        sasi_is_write = 0u;
        sasi_load_sector_to_buf(sasi_cur_lba);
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
        if (cnt == 0u || lba + cnt > g_pn.sasi_sectors) {
            sasi_sense_key = 0x21u;
            sasi_send_resp(4u, 0u, 0x02u, 0u);
            return;
        }
        sasi_cur_lba  = lba;
        sasi_rem_blks = cnt;
        sasi_is_write = 1u;
        sasi_send_resp(3u, 512u, 0x00u, 1u);
    } else if (op == 0x12u) {
        /* INQUIRY (36 bytes) */
        static const uint8_t inq[36] = {
            0x00, 0x00, 0x01, 0x01, 31, 0, 0, 0,
            'P','a','n','o','N','i','m','b',
            'S','A','S','I',' ','H','a','r','d',' ','D','i','s','k',' ',' ',
            '0','1','0','0'
        };
        for (uint32_t i = 0; i < 36u; ++i)
            REG8(NMB_SASI_BUF_BASE + i) = inq[i];
        sasi_send_resp(2u, 36u, 0x00u, 0u);
    } else if (op == 0x25u) {
        /* READ CAPACITY(10) */
        uint32_t last = g_pn.sasi_sectors - 1u;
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
    if (sasi_is_write) {
        sasi_store_buf_to_sector(sasi_cur_lba);
        sasi_cur_lba++;
        if (sasi_rem_blks > 0u)
            sasi_rem_blks--;
        if (sasi_rem_blks > 0u)
            sasi_send_resp(3u, 512u, 0x00u, 1u);
        else
            sasi_send_resp(4u, 0u, 0x00u, 0u);
    } else {
        if (sasi_rem_blks > 0u) {
            sasi_load_sector_to_buf(sasi_cur_lba);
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
}
