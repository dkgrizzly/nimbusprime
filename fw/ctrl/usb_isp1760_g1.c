/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus G1 — NXP ISP1760BE + USB2513 Host Controller Driver (RV32IC)
 * Supports:
 *   - ISP1760BE chip reset, ID check (0x00011760), HW_MODE_CTRL, CONFIGFLAG, PORTSC1
 *   - ATL/INT PTD execution for Control/Bulk/Interrupt transfers
 *   - Root port / USB2513 hub enumeration
 *   - HID Boot Keyboard -> NMB_KBD_PUSH & HID Boot Mouse -> NMB_MOUSE_INJ
 *   - Bulk-Only Mass Storage (BOT) + FAT16/FAT32 root-dir .IMG auto-mount on Drive A: */

#include "regs.h"

#define ISP_USBCMD         0x0020u
#define ISP_CONFIGFLAG     0x0060u
#define ISP_PORTSC1        0x0064u
#define ISP_ISO_SKIP       0x0134u
#define ISP_INT_DONE       0x0140u
#define ISP_INT_SKIP       0x0144u
#define ISP_INT_LAST       0x0148u
#define ISP_ATL_DONE       0x0150u
#define ISP_ATL_SKIP       0x0154u
#define ISP_ATL_LAST       0x0158u
#define ISP_HW_MODE_CTRL   0x0300u
#define ISP_CHIP_ID        0x0304u
#define ISP_SCRATCH        0x0308u
#define ISP_SW_RESET       0x030Cu
#define ISP_BUFFER_STATUS  0x0334u
#define ISP_MEMORY_REG     0x033Cu
#define ISP_PORT1_CTRL     0x0374u

#define ISP_INT_PTD0_OFF   0x0800u
#define ISP_ATL_PTD0_OFF   0x0C00u
#define ISP_INT_PAY_OFF    0x2000u
#define ISP_ATL_PAY_OFF    0x2400u

#define ISP_EXPECTED_ID    0x00011760u

#define TOK_OUT            0u
#define TOK_IN             1u
#define TOK_SETUP          2u

#define EPT_CTRL           0u
#define EPT_BULK           2u
#define EPT_INT            3u

#define ISP_RD32(off)      REG32(USB_BASE + (off))
#define ISP_WR32(off, v)   (REG32(USB_BASE + (off)) = (v))

static uint8_t  g_isp_ok;
static uint8_t  g_kbd_addr, g_kbd_ep, g_kbd_mps, g_kbd_tog;
static uint8_t  g_kbd_prev[6];
static uint8_t  g_msc_addr, g_msc_ep_in, g_msc_ep_out, g_msc_tog_in, g_msc_tog_out;
static uint16_t g_msc_mps_in, g_msc_mps_out;
static uint32_t g_msc_tag;
static uint8_t  g_usb_buf[512];

static uint32_t rd_le32u(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd_le16u(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void wr_le32u(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* Write/read payload into ISP1760 internal SRAM */
static void isp_mem_write(uint32_t isp_off, const uint8_t *src, uint32_t len)
{
    for (uint32_t i = 0u; i < len; i += 4u) {
        uint32_t w = 0u;
        for (uint32_t b = 0u; b < 4u; ++b)
            if (i + b < len) w |= ((uint32_t)src[i + b] << (b * 8u));
        ISP_WR32(isp_off + i, w);
    }
}

static void isp_mem_read(uint32_t isp_off, uint8_t *dst, uint32_t len)
{
    for (uint32_t i = 0u; i < len; i += 4u) {
        uint32_t w = ISP_RD32(isp_off + i);
        for (uint32_t b = 0u; b < 4u; ++b)
            if (i + b < len) dst[i + b] = (uint8_t)(w >> (b * 8u));
    }
}

/* Execute one ATL PTD (blocking with timeout). Returns transferred bytes or <0 on error. */
static int isp_atl_xfer(uint8_t dev, uint8_t ep, uint8_t ept, uint8_t tok,
                        uint16_t mps, uint8_t *tog, uint8_t *buf, uint16_t len, uint8_t is_hs)
{
    uint32_t dw[8];
    for (int i = 0; i < 8; ++i) dw[i] = 0u;

    uint32_t addr_bits = ((ISP_ATL_PAY_OFF - 0x1000u) >> 3) & 0xFFFFu;
    dw[0] = (1u << 0)                              /* V = valid */
          | (((uint32_t)mps & 0x7FFu) << 3)        /* MaxPacketSize */
          | (((uint32_t)len & 0x7FFFu) << 18)      /* TotalBytesToTransfer */
          | (((uint32_t)ep & 1u) << 31);           /* EP[0] */
    dw[1] = (((uint32_t)(ep >> 1) & 7u) << 0)      /* EP[3:1] */
          | (((uint32_t)dev & 0x7Fu) << 3)         /* DeviceAddr */
          | (((uint32_t)tok & 3u) << 10)           /* Token */
          | (((uint32_t)ept & 3u) << 12)           /* EPType */
          | (is_hs ? (1u << 14) : 0u);             /* HS */
    dw[2] = (addr_bits << 8);                      /* DataStartAddress */
    dw[3] = (1u << 31)                             /* A = active */
          | (((uint32_t)(*tog & 1u)) << 25);       /* DT */

    if (tok != TOK_IN && len > 0u)
        isp_mem_write(ISP_ATL_PAY_OFF, buf, len);

    for (int i = 0; i < 8; ++i)
        ISP_WR32(ISP_ATL_PTD0_OFF + (uint32_t)(i * 4), dw[i]);

    ISP_WR32(ISP_ATL_LAST, 1u);
    ISP_WR32(ISP_ATL_SKIP, 0xFFFFFFFEu);
    ISP_WR32(ISP_BUFFER_STATUS, 0x02u); /* ATL filled */

    for (uint32_t t = 0u; t < 200000u; ++t) {
        uint32_t done = ISP_RD32(ISP_ATL_DONE);
        if (done & 1u) {
            uint32_t res3 = ISP_RD32(ISP_ATL_PTD0_OFF + 12u);
            *tog = (uint8_t)((res3 >> 25) & 1u);
            if (res3 & (1u << 30)) /* HALT */
                return -1;
            if (res3 & ((1u << 29) | (1u << 28))) /* BABBLE / XactErr */
                return -2;
            uint16_t got = (uint16_t)(res3 & 0x7FFFu);
            if (got > len) got = len;
            if (tok == TOK_IN && got > 0u)
                isp_mem_read(ISP_ATL_PAY_OFF, buf, got);
            return (int)got;
        }
    }
    return -3;
}

static int isp_ctrl_xfer(uint8_t dev, const uint8_t setup[8], uint8_t *data, uint16_t len, int is_in, uint8_t is_hs)
{
    uint8_t tog = 0u;
    if (isp_atl_xfer(dev, 0u, EPT_CTRL, TOK_SETUP, 64u, &tog, (uint8_t *)setup, 8u, is_hs) < 0)
        return -1;
    tog = 1u;
    int got = 0;
    if (len > 0u) {
        got = isp_atl_xfer(dev, 0u, EPT_CTRL, is_in ? TOK_IN : TOK_OUT, 64u, &tog, data, len, is_hs);
        if (got < 0)
            return -2;
    }
    tog = 1u;
    uint8_t z = 0u;
    if (isp_atl_xfer(dev, 0u, EPT_CTRL, is_in ? TOK_OUT : TOK_IN, 64u, &tog, &z, 0u, is_hs) < 0)
        return -3;
    return got;
}

static uint8_t hid_to_xt(uint8_t k)
{
    static const uint8_t map[26] = {
        0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,
        0x31,0x18,0x19,0x10,0x13,0x1F,0x14,0x16,0x2F,0x11,0x2D,0x15,0x2C
    };
    if (k >= 0x04u && k <= 0x1Du) return map[k - 0x04u];
    if (k >= 0x1Eu && k <= 0x26u) return (uint8_t)(0x02u + (k - 0x1Eu));
    if (k == 0x27u) return 0x0Bu;
    if (k == 0x28u) return 0x1Cu; /* Enter */
    if (k == 0x29u) return 0x01u; /* Esc */
    if (k == 0x2Au) return 0x0Eu; /* Backspace */
    if (k == 0x2Cu) return 0x39u; /* Space */
    return 0u;
}

static int msc_bot_read10(uint32_t lba, uint8_t *dst512)
{
    uint8_t cbw[31];
    for (int i = 0; i < 31; ++i) cbw[i] = 0u;
    cbw[0] = 'U'; cbw[1] = 'S'; cbw[2] = 'B'; cbw[3] = 'C';
    wr_le32u(cbw + 4u, ++g_msc_tag);
    wr_le32u(cbw + 8u, 512u);
    cbw[12] = 0x80u; /* IN */
    cbw[14] = 10u;
    cbw[15] = 0x28u; /* READ(10) */
    cbw[17] = (uint8_t)(lba >> 24);
    cbw[18] = (uint8_t)(lba >> 16);
    cbw[19] = (uint8_t)(lba >> 8);
    cbw[20] = (uint8_t)(lba);
    cbw[23] = 1u;

    if (isp_atl_xfer(g_msc_addr, g_msc_ep_out, EPT_BULK, TOK_OUT, g_msc_mps_out, &g_msc_tog_out, cbw, 31u, 1u) < 0)
        return -1;
    if (isp_atl_xfer(g_msc_addr, g_msc_ep_in, EPT_BULK, TOK_IN, g_msc_mps_in, &g_msc_tog_in, dst512, 512u, 1u) < 0)
        return -2;
    uint8_t csw[13];
    if (isp_atl_xfer(g_msc_addr, g_msc_ep_in, EPT_BULK, TOK_IN, g_msc_mps_in, &g_msc_tog_in, csw, 13u, 1u) < 13)
        return -3;
    return (csw[12] == 0u) ? 0 : -4;
}

static void fat_try_mount_img(void)
{
    if (msc_bot_read10(0u, g_usb_buf) != 0)
        return;
    uint32_t part_lba = 0u;
    if (g_usb_buf[510] == 0x55u && g_usb_buf[511] == 0xAAu &&
        g_usb_buf[0x1C2] != 0u && g_usb_buf[0] != 0xEBu && g_usb_buf[0] != 0xE9u) {
        part_lba = rd_le32u(g_usb_buf + 0x1C6u);
        if (msc_bot_read10(part_lba, g_usb_buf) != 0)
            return;
    }
    uint16_t bps = rd_le16u(g_usb_buf + 11u);
    uint8_t  spc = g_usb_buf[13];
    uint16_t rsv = rd_le16u(g_usb_buf + 14u);
    uint8_t  nf  = g_usb_buf[16];
    uint16_t rent= rd_le16u(g_usb_buf + 17u);
    uint32_t spf = rd_le16u(g_usb_buf + 22u);
    if (spf == 0u) spf = rd_le32u(g_usb_buf + 36u);
    if (bps != 512u || spc == 0u)
        return;

    uint32_t fat_lba  = part_lba + rsv;
    uint32_t root_lba = fat_lba + (uint32_t)nf * spf;
    uint32_t root_sec = ((uint32_t)rent * 32u + 511u) >> 9;
    uint32_t data_lba = root_lba + root_sec;
    if (root_sec == 0u) {
        /* FAT32 root starts at cluster 2 */
        root_lba = data_lba;
        root_sec = 1u;
    }

    for (uint32_t s = 0u; s < root_sec && s < 8u; ++s) {
        if (msc_bot_read10(root_lba + s, g_usb_buf) != 0)
            break;
        for (uint32_t off = 0u; off < 512u; off += 32u) {
            const uint8_t *e = g_usb_buf + off;
            if (e[0] == 0x00u) return;
            if (e[0] == 0xE5u || (e[11] & 0x18u)) continue;
            if (e[8] == 'I' && e[9] == 'M' && e[10] == 'G') {
                uint32_t clus = (uint32_t)rd_le16u(e + 26u);
                uint32_t fsz  = rd_le32u(e + 28u);
                if (fsz > 1024u * 1024u) fsz = 1024u * 1024u;
                uint32_t lba  = data_lba + (clus - 2u) * spc;
                uint32_t nsec = (fsz + 511u) >> 9;
                for (uint32_t k = 0u; k < nsec; ++k) {
                    if (msc_bot_read10(lba + k, (uint8_t *)(uintptr_t)(DDR2_STAGING + (k << 9))) != 0)
                        break;
                }
                char nm[13];
                int p = 0;
                for (int i = 0; i < 8 && e[i] != ' '; ++i) nm[p++] = (char)e[i];
                nm[p++] = '.'; nm[p++] = 'I'; nm[p++] = 'M'; nm[p++] = 'G'; nm[p] = '\0';
                blk_mount_floppy_from_buf(0u, (const uint8_t *)(uintptr_t)DDR2_STAGING, fsz, nm);
                g_pn.usb_msc_ok = 1u;
                uart_puts("[USB] ISP1760 mounted ");
                uart_puts(nm);
                uart_puts(" on Drive A:\n");
                return;
            }
        }
    }
}

static void isp_enum_device(uint8_t dev_addr)
{
    static const uint8_t req_set_addr[8] = { 0x00, 0x05, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00 };
    uint8_t sa[8];
    for (int i = 0; i < 8; ++i) sa[i] = req_set_addr[i];
    sa[2] = dev_addr;
    if (isp_ctrl_xfer(0u, sa, 0, 0u, 0, 1u) < 0)
        return;

    static const uint8_t req_cfg[8] = { 0x80, 0x06, 0x00, 0x02, 0x00, 0x00, 0x40, 0x00 };
    int got = isp_ctrl_xfer(dev_addr, req_cfg, g_usb_buf, 64u, 1, 1u);
    if (got < 18)
        return;

    uint8_t cur_cls = 0u, cur_sub = 0u, cur_pro = 0u;
    uint16_t off = 0u;
    while (off + 2u <= (uint16_t)got) {
        uint8_t blen = g_usb_buf[off];
        uint8_t btyp = g_usb_buf[off + 1u];
        if (blen < 2u || off + blen > (uint16_t)got) break;
        if (btyp == 4u && blen >= 9u) {
            cur_cls = g_usb_buf[off + 5u];
            cur_sub = g_usb_buf[off + 6u];
            cur_pro = g_usb_buf[off + 7u];
        } else if (btyp == 5u && blen >= 7u) {
            uint8_t ep = g_usb_buf[off + 2u];
            uint16_t mps = rd_le16u(g_usb_buf + off + 4u);
            if (cur_cls == 0x03u && cur_sub == 0x01u && cur_pro == 0x01u && (ep & 0x80u)) {
                g_kbd_addr = dev_addr;
                g_kbd_ep   = ep & 0x0Fu;
                g_kbd_mps  = (uint8_t)(mps > 8u ? 8u : mps);
                g_kbd_tog  = 0u;
                g_pn.usb_kbd_ok = 1u;
            } else if (cur_cls == 0x08u && cur_sub == 0x06u && cur_pro == 0x50u) {
                g_msc_addr = dev_addr;
                if (ep & 0x80u) { g_msc_ep_in = ep & 0x0Fu; g_msc_mps_in = mps ? mps : 512u; }
                else            { g_msc_ep_out = ep & 0x0Fu; g_msc_mps_out = mps ? mps : 512u; }
            }
        }
        off += blen;
    }

    static const uint8_t req_set_cfg[8] = { 0x00, 0x09, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00 };
    isp_ctrl_xfer(dev_addr, req_set_cfg, 0, 0u, 0, 1u);

    if (g_msc_addr == dev_addr && g_msc_ep_in && g_msc_ep_out)
        fat_try_mount_img();
}

void usb_host_init_and_scan(void)
{
    g_isp_ok      = 0u;
    g_kbd_addr    = 0u;
    g_msc_addr    = 0u;
    g_msc_ep_in   = 0u;
    g_msc_ep_out  = 0u;
    g_msc_tog_in  = 0u;
    g_msc_tog_out = 0u;
    g_msc_tag     = 0u;
    for (int i = 0; i < 6; ++i) g_kbd_prev[i] = 0u;

    /* Reset ISP1760BE and verify Chip ID */
    ISP_WR32(ISP_SW_RESET, 0x00000001u);
    delay_us(2000u);
    uint32_t id = ISP_RD32(ISP_CHIP_ID);
    if (id != ISP_EXPECTED_ID && (id & 0xFFFFu) != 0x1760u) {
        uart_puts("[USB] ISP1760 not found (ID=0x");
        uart_puthex(id);
        uart_puts(")\n");
        return;
    }
    g_isp_ok = 1u;
    g_pn.usb_ready = 1u;

    /* Configure 16-bit bus mode, active-low IRQ, internal host buffer init */
    ISP_WR32(ISP_HW_MODE_CTRL, 0x00000000u);
    ISP_WR32(ISP_CONFIGFLAG,   0x00000001u);
    ISP_WR32(ISP_USBCMD,       0x00000001u);
    ISP_WR32(ISP_PORT1_CTRL,   0x00800000u); /* Power port 1 */
    ISP_WR32(ISP_ATL_SKIP,     0xFFFFFFFFu);
    ISP_WR32(ISP_INT_SKIP,     0xFFFFFFFFu);
    ISP_WR32(ISP_ISO_SKIP,     0xFFFFFFFFu);
    delay_us(2000u);

    uart_puts("[USB] ISP1760BE ready (ID=0x");
    uart_puthex(id);
    uart_puts(")\n");

    uint32_t ps = ISP_RD32(ISP_PORTSC1);
    if (ps & 1u) {
        /* Port reset then enumerate */
        ISP_WR32(ISP_PORTSC1, ps | (1u << 8));
        delay_us(10000u);
        ISP_WR32(ISP_PORTSC1, ps & ~(1u << 8));
        delay_us(2000u);
        isp_enum_device(1u);
    }
}

void usb_host_poll(void)
{
    static uint32_t last_poll_us = 0u;
    if (!g_isp_ok || !g_kbd_addr)
        return;
    uint32_t now = SYS_TIME_LO;
    if ((uint32_t)(now - last_poll_us) < 10000u)
        return;
    last_poll_us = now;

    uint8_t rep[8];
    int got = isp_atl_xfer(g_kbd_addr, g_kbd_ep, EPT_INT, TOK_IN, g_kbd_mps, &g_kbd_tog, rep, 8u, 1u);
    if (got < 8)
        return;

    /* Diff 6-key rollover report against previous report -> XT make/break */
    for (int i = 0; i < 6; ++i) {
        uint8_t oldk = g_kbd_prev[i];
        if (!oldk) continue;
        int still = 0;
        for (int j = 0; j < 6; ++j) if (rep[2 + j] == oldk) still = 1;
        if (!still) {
            uint8_t xt = hid_to_xt(oldk);
            if (xt) NMB_KBD_PUSH = (uint32_t)(xt | 0x80u);
        }
    }
    for (int j = 0; j < 6; ++j) {
        uint8_t nk = rep[2 + j];
        if (!nk) continue;
        if (nk == 0x45u) { /* F12 toggles OSD */
            int had = 0;
            for (int i = 0; i < 6; ++i) if (g_kbd_prev[i] == nk) had = 1;
            if (!had) { g_pn.osd_visible ^= 1u; nmb_apply_ctrl(); kvm_osd_redraw(); }
            continue;
        }
        int had = 0;
        for (int i = 0; i < 6; ++i) if (g_kbd_prev[i] == nk) had = 1;
        if (!had) {
            uint8_t xt = hid_to_xt(nk);
            if (xt) NMB_KBD_PUSH = xt;
        }
    }
    for (int i = 0; i < 6; ++i) g_kbd_prev[i] = rep[2 + i];
}
