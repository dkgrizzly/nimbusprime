/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus SPI Flash Driver: PNRM Multi-BIOS Pack, PNCF Persistent NVRAM, Factory MAC
 * Policy: Floppy/HD images are NEVER stored in SPI flash (loaded from USB FAT32 or Ethernet). */

#include "regs.h"

#define SPI_CMD_WREN  0x06u
#define SPI_CMD_RDSR  0x05u
#define SPI_CMD_READ  0x03u
#define SPI_CMD_PP    0x02u
#define SPI_CMD_SE    0xD8u

static void spi_wait(void)
{
    while ((SPI_STAT & 1u) != 0u) {
    }
}

static uint8_t spi_xfer(uint8_t b)
{
    SPI_TX = b;
    spi_wait();
    return (uint8_t)(SPI_TX & 0xFFu);
}

static void spi_cs(int en)
{
    SPI_CTRL = en ? 1u : 0u; /* clk_div=0 -> 25 MHz @ 50 MHz SoC (M25P128 max 75 MHz) */
}

static void spi_wait_wip(void)
{
    for (uint32_t t = 0; t < 500000u; ++t) {
        spi_cs(1);
        spi_xfer(SPI_CMD_RDSR);
        uint8_t sr = spi_xfer(0xFFu);
        spi_cs(0);
        if ((sr & 1u) == 0u)
            break;
    }
}

void spi_flash_read(uint32_t addr, uint8_t *dst, uint32_t len)
{
    spi_cs(1);
    spi_xfer(SPI_CMD_READ);
    spi_xfer((uint8_t)(addr >> 16));
    spi_xfer((uint8_t)(addr >> 8));
    spi_xfer((uint8_t)(addr));
    for (uint32_t i = 0; i < len; ++i)
        dst[i] = spi_xfer(0xFFu);
    spi_cs(0);
}

void spi_flash_erase_sector(uint32_t addr)
{
    spi_cs(1); spi_xfer(SPI_CMD_WREN); spi_cs(0);
    spi_cs(1);
    spi_xfer(SPI_CMD_SE);
    spi_xfer((uint8_t)(addr >> 16));
    spi_xfer((uint8_t)(addr >> 8));
    spi_xfer((uint8_t)(addr));
    spi_cs(0);
    spi_wait_wip();
}

void spi_flash_write_page(uint32_t addr, const uint8_t *src, uint32_t len)
{
    if (len > 256u)
        len = 256u;
    spi_cs(1); spi_xfer(SPI_CMD_WREN); spi_cs(0);
    spi_cs(1);
    spi_xfer(SPI_CMD_PP);
    spi_xfer((uint8_t)(addr >> 16));
    spi_xfer((uint8_t)(addr >> 8));
    spi_xfer((uint8_t)(addr));
    for (uint32_t i = 0; i < len; ++i)
        spi_xfer(src[i]);
    spi_cs(0);
    spi_wait_wip();
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t calc_sum32(const uint8_t *p, uint32_t n)
{
    uint32_t h = 0x811C9DC5u;
    for (uint32_t i = 0; i < n; ++i)
        h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static uint32_t spi_bios_pack_base(void)
{
#ifdef TARGET_G1
    return 0x000E0000u;
#else
    return (SYS_ID == SYS_ID_G2C) ? 0x005C0000u : 0x00900000u;
#endif
}

static uint32_t spi_cfg_base(void)
{
#ifdef TARGET_G1
    return 0x000D0000u;
#else
    return (SYS_ID == SYS_ID_G2C) ? 0x00600000u : 0x00940000u;
#endif
}

#ifndef TARGET_G1
static int mac_valid(const uint8_t m[6])
{
    if ((m[0] & 1u) != 0u)
        return 0;
    uint8_t o = 0u, a = 0xFFu;
    for (int i = 0; i < 6; ++i) { o |= m[i]; a &= m[i]; }
    return (o != 0u) && (a != 0xFFu);
}
#endif

void spi_load_factory_mac(uint8_t mac_out[6])
{
#ifdef TARGET_G1
    /* G1 has no locked factory MAC sector; use RFC-safe locally administered MAC */
    mac_out[0] = 0x02u; mac_out[1] = 0x50u; mac_out[2] = 0x4Eu;
    mac_out[3] = 0x01u; mac_out[4] = 0x01u; mac_out[5] = 0x01u;
#else
    /* Read Panologic factory MAC sector (never modified!) */
    uint32_t off0 = (SYS_ID == SYS_ID_G2C) ? 0x006B0000u : 0x008C0000u;
    uint32_t off1 = (SYS_ID == SYS_ID_G2C) ? 0x007F0000u : 0x00FF0000u;
    uint8_t buf[6];
    spi_flash_read(off0, buf, 6u);
    if (!mac_valid(buf))
        spi_flash_read(off1, buf, 6u);
    if (mac_valid(buf)) {
        for (int i = 0; i < 6; ++i) mac_out[i] = buf[i];
    } else {
        /* Locally-administered RFC-safe fallback MAC */
        mac_out[0] = 0x02u; mac_out[1] = 0x50u; mac_out[2] = 0x4Eu;
        mac_out[3] = 0x00u; mac_out[4] = 0x01u; mac_out[5] = 0x86u;
    }
#endif
}

/* PNRM Header (16 B) + up to 4 x 24 B Slot Entries:
 *   Header: [0..3]="PNRM" (LE 0x504E524D), [4]=count, [5]=default_slot, [6..15]=reserved
 *   Entry : [0..7]=name, [8..11]=rel_offset, [12..15]=length (65536), [16..19]=crc, [20..23]=flags */
int spi_load_bios_slot(uint8_t slot)
{
    uint32_t base = spi_bios_pack_base();
    uint8_t hdr[16 + 4 * 24];
    spi_flash_read(base, hdr, sizeof(hdr));

    if (rd_le32(hdr) != PNRM_MAGIC) {
        uart_puts("[SPI] No PNRM BIOS pack @ 0x");
        uart_puthex(base);
        uart_puts("\n");
        return -1;
    }

    uint8_t count = hdr[4];
    if (count == 0u || count > 4u)
        return -1;
    g_pn.bios_count = count;
    for (uint8_t i = 0; i < count; ++i) {
        const uint8_t *e = hdr + 16u + (uint32_t)i * 24u;
        for (int k = 0; k < 7; ++k) g_pn.bios_names[i][k] = (char)e[k];
        g_pn.bios_names[i][7] = '\0';
    }

    if (slot >= count)
        slot = (hdr[5] < count) ? hdr[5] : 0u;
    g_pn.bios_slot = slot;

    const uint8_t *ent = hdr + 16u + (uint32_t)slot * 24u;
    uint32_t rel_off = rd_le32(ent + 8u);
    uint32_t length  = rd_le32(ent + 12u);
    if (length == 0u || length > 65536u)
        return -1;

    /* Hold 80186 in reset while streaming 64 KB BIOS into BRAM */
    NMB_CTRL |= NMB_CTRL_HOLD_RST;
    uint8_t chunk[64];
    uint32_t off = 0u;
    while (off < length) {
        uint32_t n = length - off;
        if (n > 64u) n = 64u;
        spi_flash_read(base + rel_off + off, chunk, n);
        for (uint32_t i = 0; i < n; i += 4u) {
#ifdef TARGET_G1
            REG32(NMB_BIOS_DDR + off + i) = rd_le32(chunk + i);
#else
            NMB_ROM_WORD((off + i) >> 2) = rd_le32(chunk + i);
#endif
        }
        off += n;
    }

    uart_puts("[SPI] Loaded BIOS slot ");
    uart_putc((char)('0' + slot));
    uart_puts(" (");
    uart_puts(g_pn.bios_names[slot]);
    uart_puts(")\n");
    return 0;
}

/* PNCF Persistent ER59256 NVRAM + Config Sector (48 bytes):
 *   [0..3]=PNCF_MAGIC, [4]=ver(1), [5]=bios_slot, [6]=flags(bit0=pace_8mhz, bit1=ram_1536k),
 *   [7]=0, [8..39]=16 x uint16_t NVRAM words, [40..43]=FNV-1a checksum */
void spi_load_nvram_and_cfg(void)
{
    uint8_t buf[44];
    spi_flash_read(spi_cfg_base(), buf, sizeof(buf));
    if (rd_le32(buf) == PNCF_MAGIC && rd_le32(buf + 40u) == calc_sum32(buf, 40u)) {
        g_pn.bios_slot = buf[5];
        g_pn.pace_8mhz = (buf[6] & 1u) ? 1u : 0u;
        g_pn.ram_1536k = (buf[6] & 2u) ? 1u : 0u;
        for (uint32_t i = 0; i < 16u; ++i) {
            uint16_t w = (uint16_t)buf[8u + i * 2u] | ((uint16_t)buf[9u + i * 2u] << 8);
            NMB_NVRAM(i) = w;
        }
        NMB_NV_CLR_DIRTY = 1u;
        uart_puts("[SPI] Loaded PNCF NVRAM & config\n");
    } else {
        uart_puts("[SPI] Using default ER59256 NVRAM\n");
    }
}

void spi_save_nvram_and_cfg(void)
{
    uint8_t buf[44];
    wr_le32(buf, PNCF_MAGIC);
    buf[4] = 1u;
    buf[5] = g_pn.bios_slot;
    buf[6] = (uint8_t)((g_pn.pace_8mhz ? 1u : 0u) | (g_pn.ram_1536k ? 2u : 0u));
    buf[7] = 0u;
    for (uint32_t i = 0; i < 16u; ++i) {
        uint16_t w = (uint16_t)(NMB_NVRAM(i) & 0xFFFFu);
        buf[8u + i * 2u] = (uint8_t)(w & 0xFFu);
        buf[9u + i * 2u] = (uint8_t)(w >> 8);
    }
    wr_le32(buf + 40u, calc_sum32(buf, 40u));

    uint32_t base = spi_cfg_base();
    spi_flash_erase_sector(base);
    spi_flash_write_page(base, buf, sizeof(buf));
    NMB_NV_CLR_DIRTY = 1u;
    uart_puts("[SPI] Saved PNCF NVRAM to flash\n");
}
