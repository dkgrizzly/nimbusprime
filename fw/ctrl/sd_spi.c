/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Core MicroSD SPI Driver + Shared FAT16/FAT32 Automounter (MicroSD & USB MSC) */

#include "regs.h"

static uint8_t  g_sd_sdhc    = 0u;
static uint32_t g_sd_div     = 63u;
static uint32_t g_sd_sectors = 0u;

static void sd_wait(void)
{
    while ((SD_SPI_STAT & 1u) != 0u) {
    }
}

static uint8_t sd_xfer(uint8_t b)
{
    SD_SPI_TX = b;
    sd_wait();
    return (uint8_t)(SD_SPI_TX & 0xFFu);
}

static void sd_cs(int en)
{
    SD_SPI_CTRL = ((g_sd_div & 0xFFu) << 8) | (en ? 1u : 0u);
}

static uint8_t sd_cmd(uint8_t cmd, uint32_t arg, uint8_t crc)
{
    sd_cs(1);
    (void)sd_xfer(0xFFu);
    (void)sd_xfer((uint8_t)(0x40u | (cmd & 0x3Fu)));
    (void)sd_xfer((uint8_t)(arg >> 24));
    (void)sd_xfer((uint8_t)(arg >> 16));
    (void)sd_xfer((uint8_t)(arg >> 8));
    (void)sd_xfer((uint8_t)arg);
    (void)sd_xfer(crc);
    uint8_t r = 0xFFu;
    for (int i = 0; i < 16; ++i) {
        r = sd_xfer(0xFFu);
        if ((r & 0x80u) == 0u)
            break;
    }
    return r;
}

int sd_card_read_sector(uint32_t lba, uint8_t *dst512)
{
    if (!g_pn.sd_ok || !dst512)
        return -1;
    uint32_t addr = g_sd_sdhc ? lba : (lba << 9);
    if (sd_cmd(17u, addr, 0xFFu) != 0x00u) {
        sd_cs(0);
        (void)sd_xfer(0xFFu);
        return -1;
    }
    uint8_t tok = 0xFFu;
    uint32_t t0 = SYS_TIME_LO;
    while ((uint32_t)(SYS_TIME_LO - t0) < 200000u) {
        tok = sd_xfer(0xFFu);
        if (tok == 0xFEu)
            break;
        if (tok != 0xFFu) {
            sd_cs(0);
            (void)sd_xfer(0xFFu);
            return -1;
        }
    }
    if (tok != 0xFEu) {
        sd_cs(0);
        (void)sd_xfer(0xFFu);
        return -1;
    }
    for (uint32_t i = 0u; i < 512u; ++i)
        dst512[i] = sd_xfer(0xFFu);
    (void)sd_xfer(0xFFu);
    (void)sd_xfer(0xFFu);
    sd_cs(0);
    (void)sd_xfer(0xFFu);
    return 0;
}

int sd_card_write_sector(uint32_t lba, const uint8_t *src512)
{
    if (!g_pn.sd_ok || !src512)
        return -1;
    uint32_t addr = g_sd_sdhc ? lba : (lba << 9);
    if (sd_cmd(24u, addr, 0xFFu) != 0x00u) {
        sd_cs(0);
        (void)sd_xfer(0xFFu);
        return -1;
    }
    (void)sd_xfer(0xFFu);
    (void)sd_xfer(0xFEu); /* Single-block write start token */
    for (uint32_t i = 0u; i < 512u; ++i)
        (void)sd_xfer(src512[i]);
    (void)sd_xfer(0xFFu); /* Dummy CRC */
    (void)sd_xfer(0xFFu);
    uint8_t resp = sd_xfer(0xFFu);
    if ((resp & 0x1Fu) != 0x05u) {
        sd_cs(0);
        (void)sd_xfer(0xFFu);
        return -1;
    }
    uint32_t t0 = SYS_TIME_LO;
    while ((uint32_t)(SYS_TIME_LO - t0) < 500000u) {
        if (sd_xfer(0xFFu) == 0xFFu) {
            sd_cs(0);
            (void)sd_xfer(0xFFu);
            return 0;
        }
    }
    sd_cs(0);
    (void)sd_xfer(0xFFu);
    return -1;
}

static uint32_t sd_read_csd_sectors(void)
{
    if (sd_cmd(9u, 0u, 0xFFu) != 0x00u) {
        sd_cs(0);
        (void)sd_xfer(0xFFu);
        return 0u;
    }
    uint8_t tok = 0xFFu;
    for (int i = 0; i < 2048; ++i) {
        tok = sd_xfer(0xFFu);
        if (tok == 0xFEu)
            break;
        if (tok != 0xFFu)
            break;
    }
    if (tok != 0xFEu) {
        sd_cs(0);
        (void)sd_xfer(0xFFu);
        return 0u;
    }
    uint8_t csd[16];
    for (int i = 0; i < 16; ++i)
        csd[i] = sd_xfer(0xFFu);
    (void)sd_xfer(0xFFu);
    (void)sd_xfer(0xFFu);
    sd_cs(0);
    (void)sd_xfer(0xFFu);

    uint8_t csd_ver = (uint8_t)(csd[0] >> 6);
    if (csd_ver == 1u) {
        uint32_t c_size = ((uint32_t)(csd[7] & 0x3Fu) << 16)
                        | ((uint32_t)csd[8] << 8)
                        | (uint32_t)csd[9];
        return (c_size + 1u) * 1024u;
    }
    uint32_t read_bl_len = (uint32_t)(csd[5] & 0x0Fu);
    uint32_t c_size = ((uint32_t)(csd[6] & 0x03u) << 10)
                    | ((uint32_t)csd[7] << 2)
                    | (uint32_t)(csd[8] >> 6);
    uint32_t c_size_mult = ((uint32_t)(csd[9] & 0x03u) << 1)
                         | (uint32_t)(csd[10] >> 7);
    uint32_t blocknr = (c_size + 1u) << (c_size_mult + 2u);
    if (read_bl_len >= 9u)
        return blocknr << (read_bl_len - 9u);
    return blocknr >> (9u - read_bl_len);
}

uint32_t sd_card_get_sectors(void)
{
    return g_sd_sectors;
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int name_eq_83(const uint8_t *d, const char *n8, const char *e3)
{
    for (int i = 0; i < 8; ++i) {
        char c = n8[i] ? n8[i] : ' ';
        if ((char)d[i] != c)
            return 0;
    }
    for (int i = 0; i < 3; ++i) {
        char c = e3[i] ? e3[i] : ' ';
        if ((char)d[8 + i] != c)
            return 0;
    }
    return 1;
}

static int fat_stream_file(blk_rd_sec_fn rd_sec, uint32_t fat_lba, uint32_t data_lba,
                           uint8_t spc, uint8_t is_f32, uint32_t start_clus,
                           uint32_t dst_addr, uint32_t fsize, uint32_t max_bytes)
{
    if (fsize == 0u || fsize > max_bytes)
        return -1;
    uint32_t rem = fsize;
    uint32_t dst = dst_addr;
    uint32_t c   = start_clus;
    uint32_t eoc = is_f32 ? 0x0FFFFFF8u : 0xFFF8u;
    uint8_t  fsec[512];

    while (rem > 0u && c >= 2u && c < eoc) {
        uint32_t cl_lba = data_lba + (c - 2u) * spc;
        for (uint32_t s = 0u; s < spc && rem > 0u; ++s) {
            if (rd_sec(cl_lba + s, fsec) != 0)
                return -1;
            uint32_t take = (rem > 512u) ? 512u : rem;
            for (uint32_t w = 0u; w < ((take + 3u) >> 2); ++w)
                REG32(dst + (w << 2)) = rd32(fsec + (w << 2));
            dst += take;
            rem -= take;
        }
        if (rem == 0u)
            break;
        uint32_t fat_off = is_f32 ? (c * 4u) : (c * 2u);
        if (rd_sec(fat_lba + (fat_off >> 9), fsec) != 0)
            return -1;
        c = is_f32 ? (rd32(fsec + (fat_off & 511u)) & 0x0FFFFFFFu)
                   : (uint32_t)rd16(fsec + (fat_off & 511u));
    }
    return (rem == 0u) ? 0 : -1;
}

int fat_automount(blk_rd_sec_fn rd_sec, const char *src_tag)
{
    uint8_t sec[512];
    if (!rd_sec || rd_sec(0u, sec) != 0)
        return -1;
    if (sec[510] != 0x55u || sec[511] != 0xAAu)
        return -1;

    uint32_t part_lba = 0u;
    if (sec[0] != 0xEBu && sec[0] != 0xE9u) {
        uint8_t ptype = sec[446 + 4];
        if (ptype == 0x04u || ptype == 0x06u || ptype == 0x0Bu || ptype == 0x0Cu || ptype == 0x0Eu) {
            part_lba = rd32(sec + 446 + 8);
            if (rd_sec(part_lba, sec) != 0)
                return -1;
        } else {
            return -1;
        }
    }

    uint16_t bps      = rd16(sec + 11);
    uint8_t  spc      = sec[13];
    uint16_t rsvd     = rd16(sec + 14);
    uint8_t  nfats    = sec[16];
    uint16_t root_ent = rd16(sec + 17);
    uint32_t fat_sz   = rd16(sec + 22);
    uint8_t  is_f32   = 0u;
    if (fat_sz == 0u) {
        fat_sz = rd32(sec + 36);
        is_f32 = 1u;
    }
    if (bps != 512u || spc == 0u || nfats == 0u)
        return -1;

    uint32_t fat_lba   = part_lba + rsvd;
    uint32_t root_secs = ((uint32_t)root_ent * 32u + 511u) >> 9;
    uint32_t data_lba  = fat_lba + (uint32_t)nfats * fat_sz + root_secs;
    uint32_t root_lba  = fat_lba + (uint32_t)nfats * fat_sz;
    uint32_t root_clus = rd32(sec + 44);

    uint8_t mounted_drva = 0u, mounted_drvb = 0u, mounted_sasi = 0u, mounted_bios = 0u;
    uint32_t fallback_img_clus = 0u, fallback_img_size = 0u;
    char fallback_name[13];
    fallback_name[0] = '\0';

    /* Scan up to 4 root directory sectors (64 entries) */
    uint32_t max_rsec = is_f32 ? ((spc > 4u) ? 4u : spc) : ((root_secs > 4u) ? 4u : root_secs);
    uint32_t base_rsec = is_f32 ? (data_lba + (root_clus - 2u) * spc) : root_lba;

    for (uint32_t rs = 0u; rs < max_rsec; ++rs) {
        if (rd_sec(base_rsec + rs, sec) != 0)
            break;
        for (uint32_t e = 0u; e < 16u; ++e) {
            const uint8_t *d = sec + (e * 32u);
            if (d[0] == 0x00u) {
                rs = max_rsec;
                break;
            }
            if (d[0] == 0xE5u || (d[11] & 0x18u))
                continue;
            uint32_t clus  = ((uint32_t)rd16(d + 20) << 16) | rd16(d + 26);
            uint32_t fsize = rd32(d + 28);
            if (clus < 2u || fsize < 512u)
                continue;

            if (!mounted_drva && name_eq_83(d, "DRVA    ", "IMG") && fsize <= (FLOPPY_RAW_SIZE + 64u)) {
                if (fat_stream_file(rd_sec, fat_lba, data_lba, spc, is_f32, clus, DDR2_STAGING, fsize, DDR2_STAGING_MAX) == 0) {
                    blk_mount_floppy_from_buf(0u, (const uint8_t *)(uintptr_t)DDR2_STAGING, fsize, "DRVA.IMG");
                    mounted_drva = 1u;
                    uart_puts("["); uart_puts(src_tag); uart_puts("] Mounted DRVA.IMG on A:\n");
                }
            } else if (!mounted_drvb && name_eq_83(d, "DRVB    ", "IMG") && fsize <= (FLOPPY_RAW_SIZE + 64u)) {
                if (fat_stream_file(rd_sec, fat_lba, data_lba, spc, is_f32, clus, DDR2_STAGING, fsize, DDR2_STAGING_MAX) == 0) {
                    blk_mount_floppy_from_buf(1u, (const uint8_t *)(uintptr_t)DDR2_STAGING, fsize, "DRVB.IMG");
                    mounted_drvb = 1u;
                    uart_puts("["); uart_puts(src_tag); uart_puts("] Mounted DRVB.IMG on B:\n");
                }
            } else if (!mounted_sasi && name_eq_83(d, "SASI    ", "IMG") && fsize > (FLOPPY_RAW_SIZE + 64u) && fsize <= RAMDISK_BYTES) {
                if (fat_stream_file(rd_sec, fat_lba, data_lba, spc, is_f32, clus, DDR2_RAMDISK, fsize, RAMDISK_BYTES) == 0) {
                    blk_mount_sasi_from_ddr2(fsize);
                    mounted_sasi = 1u;
                    uart_puts("["); uart_puts(src_tag); uart_puts("] Mounted SASI.IMG\n");
                }
            } else if (!mounted_bios && name_eq_83(d, "BIOS    ", "ROM") && fsize == 65536u) {
                if (fat_stream_file(rd_sec, fat_lba, data_lba, spc, is_f32, clus, DDR2_STAGING, fsize, 65536u) == 0) {
                    NMB_CTRL |= NMB_CTRL_HOLD_RST;
                    for (uint32_t w = 0u; w < 16384u; ++w)
                        REG32(NMB_BIOS_DDR + (w << 2)) = REG32(DDR2_STAGING + (w << 2));
                    mounted_bios = 1u;
                    uart_puts("["); uart_puts(src_tag); uart_puts("] Loaded BIOS.ROM\n");
                }
            } else if (!fallback_img_clus && d[8] == 'I' && d[9] == 'M' && d[10] == 'G' &&
                       fsize <= (FLOPPY_RAW_SIZE + 64u)) {
                fallback_img_clus = clus;
                fallback_img_size = fsize;
                int p = 0;
                for (int k = 0; k < 8 && d[k] != ' '; ++k) fallback_name[p++] = (char)d[k];
                fallback_name[p++] = '.';
                for (int k = 8; k < 11 && d[k] != ' '; ++k) fallback_name[p++] = (char)d[k];
                fallback_name[p] = '\0';
            }
        }
    }

    if (!mounted_drva && fallback_img_clus != 0u) {
        if (fat_stream_file(rd_sec, fat_lba, data_lba, spc, is_f32, fallback_img_clus,
                            DDR2_STAGING, fallback_img_size, DDR2_STAGING_MAX) == 0) {
            blk_mount_floppy_from_buf(0u, (const uint8_t *)(uintptr_t)DDR2_STAGING,
                                      fallback_img_size, fallback_name);
            mounted_drva = 1u;
            uart_puts("["); uart_puts(src_tag); uart_puts("] Mounted ");
            uart_puts(fallback_name); uart_puts(" on A:\n");
        }
    }

    return (mounted_drva || mounted_drvb || mounted_sasi || mounted_bios) ? 0 : -1;
}

void sd_card_init_and_scan(void)
{
    g_pn.sd_ok   = 0u;
    g_sd_sdhc    = 0u;
    g_sd_sectors = 0u;

    if ((GPIO_IN & GPIO_SD_CD_N) != 0u) {
        uart_puts("[SD] No card detected\n");
        return;
    }

    /* ~195 kHz init clock (25 MHz / (2*(63+1))) */
    g_sd_div = 63u;
    sd_cs(0);
    for (int i = 0; i < 10; ++i)
        (void)sd_xfer(0xFFu);

    uint8_t r = sd_cmd(0u, 0u, 0x95u);
    sd_cs(0);
    (void)sd_xfer(0xFFu);
    if (r != 0x01u) {
        uart_puts("[SD] CMD0 failed (0x"); uart_puthex(r); uart_puts(")\n");
        return;
    }

    /* Check SD v2 voltage range (CMD8) */
    uint8_t r7[4] = {0u, 0u, 0u, 0u};
    r = sd_cmd(8u, 0x000001AAu, 0x87u);
    if (r == 0x01u) {
        for (int i = 0; i < 4; ++i) r7[i] = sd_xfer(0xFFu);
    }
    sd_cs(0);
    (void)sd_xfer(0xFFu);
    uint8_t is_v2 = (r == 0x01u && r7[2] == 0x01u && r7[3] == 0xAAu) ? 1u : 0u;

    uint32_t t0 = SYS_TIME_LO;
    uint8_t ok = 0u;
    while ((uint32_t)(SYS_TIME_LO - t0) < 500000u) {
        (void)sd_cmd(55u, 0u, 0xFFu);
        sd_cs(0);
        r = sd_cmd(41u, is_v2 ? 0x40000000u : 0u, 0xFFu);
        sd_cs(0);
        (void)sd_xfer(0xFFu);
        if (r == 0x00u) {
            ok = 1u;
            break;
        }
        delay_us(1000u);
    }
    if (!ok) {
        uart_puts("[SD] ACMD41 init timeout\n");
        return;
    }

    if (is_v2) {
        r = sd_cmd(58u, 0u, 0xFFu);
        if (r == 0x00u) {
            uint8_t ocr0 = sd_xfer(0xFFu);
            (void)sd_xfer(0xFFu); (void)sd_xfer(0xFFu); (void)sd_xfer(0xFFu);
            g_sd_sdhc = (ocr0 & 0x40u) ? 1u : 0u;
        }
        sd_cs(0);
        (void)sd_xfer(0xFFu);
    }
    if (!g_sd_sdhc) {
        (void)sd_cmd(16u, 512u, 0xFFu);
        sd_cs(0);
        (void)sd_xfer(0xFFu);
    }

    /* Switch to 12.5 MHz full-speed SPI clock (clk_div = 0) */
    g_sd_div = 0u;
    g_pn.sd_ok = 1u;
    g_sd_sectors = sd_read_csd_sectors();
    uart_puts(g_sd_sdhc ? "[SD] SDHC card ready @ 12.5 MHz\n" : "[SD] SDSC card ready @ 12.5 MHz\n");
    (void)fat_automount(sd_card_read_sector, "SD");
}

void sd_card_rescan(void)
{
    sd_card_init_and_scan();
}
