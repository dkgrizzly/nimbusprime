/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime USB 2.0 Host Driver (USB3317 ULPI: Direct FS/LS Logitech Unifying 046d:c52b + USB 2.0 Hub) */

#include "regs.h"

#define PID_OUT   0x1u
#define PID_ACK   0x2u
#define PID_DATA0 0x3u
#define PID_PING  0x4u
#define PID_NYET  0x6u
#define PID_IN    0x9u
#define PID_NAK   0xAu
#define PID_DATA1 0xBu
#define PID_SETUP 0xDu

typedef struct {
    uint8_t  valid;
    uint8_t  addr;
    uint8_t  ep;
    uint8_t  if_num;
    uint8_t  mps;
    uint8_t  use_split;
    uint8_t  port;
    uint8_t  is_ls;
    uint8_t  dt;
} usb_hid_dev_t;

static uint8_t       g_usb_fsm_inited = 0u;
static uint8_t       g_root_hs        = 0u;
static uint8_t       g_hub_addr      = 0u;
static uint8_t       g_msc_addr      = 0u;
static uint8_t       g_msc_ep_in     = 1u;
static uint8_t       g_msc_ep_out    = 2u;
static uint16_t      g_msc_mps       = 512u;
static uint8_t       g_msc_use_split = 0u;
static uint8_t       g_msc_port      = 0u;
static uint8_t       g_msc_dt_in     = 0u;
static uint8_t       g_msc_dt_out    = 0u;
static uint32_t      g_msc_tag       = 1u;
static uint32_t      g_msc_sectors   = 0u;

static usb_hid_dev_t g_kbd;
static usb_hid_dev_t g_mouse;
static uint8_t       g_prev_mod       = 0u;
static uint8_t       g_prev_keys[6];
static uint8_t       g_prev_mouse_btn = 0u;
static uint32_t      g_last_hid_us    = 0u;
static uint32_t      g_last_hp_us     = 0u;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int ulpi_wait(uint32_t tmo_us)
{
    uint32_t t0 = SYS_TIME_LO;
    while ((USB_STAT & 1u) != 0u) {
        if ((uint32_t)(SYS_TIME_LO - t0) > tmo_us)
            return -1;
    }
    return 0;
}

static int ulpi_phy_wr(uint8_t addr, uint8_t val)
{
    if (ulpi_wait(5000u) != 0)
        return -1;
    USB_PHY = (((uint32_t)addr & 0x3Fu) << 8) | val;
    return ulpi_wait(5000u);
}

static int ulpi_phy_rd(uint8_t addr)
{
    if (ulpi_wait(5000u) != 0)
        return -1;
    USB_PHY = (1u << 14) | (((uint32_t)addr & 0x3Fu) << 8);
    if (ulpi_wait(5000u) != 0)
        return -1;
    return (int)(USB_PHY & 0xFFu);
}

static void uart_puthex8(uint8_t v)
{
    static const char hex[16] = "0123456789ABCDEF";
    uart_putc(hex[(v >> 4) & 0xFu]);
    uart_putc(hex[v & 0xFu]);
}

static uint8_t ulpi_read_linestate(int *dbg_out)
{
    int dbg = ulpi_phy_rd(0x15u);
    if (dbg_out)
        *dbg_out = dbg;
    uint8_t dbg_ls  = (dbg >= 0) ? (uint8_t)(dbg & 3u) : 0u;
    uint8_t stat_ls = (uint8_t)((USB_STAT >> 1) & 3u);
    return dbg_ls ? dbg_ls : stat_ls;
}

static void ulpi_wr_tx(const uint8_t *buf, uint32_t len)
{
    uint32_t words = (len + 3u) >> 2;
    for (uint32_t w = 0u; w < words; ++w) {
        uint32_t i = w << 2;
        uint32_t v = ((i + 0u < len) ? (uint32_t)buf[i + 0u] : 0u)
                   | ((i + 1u < len) ? ((uint32_t)buf[i + 1u] << 8)  : 0u)
                   | ((i + 2u < len) ? ((uint32_t)buf[i + 2u] << 16) : 0u)
                   | ((i + 3u < len) ? ((uint32_t)buf[i + 3u] << 24) : 0u);
        USB_TX_BUF(w) = v;
    }
}

static void ulpi_rd_rx(uint8_t *buf, uint32_t len)
{
    uint32_t words = (len + 3u) >> 2;
    for (uint32_t w = 0u; w < words; ++w) {
        uint32_t v = USB_RX_BUF(w);
        uint32_t i = w << 2;
        if (i + 0u < len) buf[i + 0u] = (uint8_t)(v & 0xFFu);
        if (i + 1u < len) buf[i + 1u] = (uint8_t)((v >> 8) & 0xFFu);
        if (i + 2u < len) buf[i + 2u] = (uint8_t)((v >> 16) & 0xFFu);
        if (i + 3u < len) buf[i + 3u] = (uint8_t)((v >> 24) & 0xFFu);
    }
}

static void ulpi_set_ls_pre(uint8_t en)
{
    uint32_t c = USB_CTRL & ~((1u << 3) | (1u << 5));
    if (en)
        c |= (1u << 3);
    USB_CTRL = c;
}

static uint32_t ulpi_tx_pkt(uint8_t addr, uint8_t ep, uint8_t pid,
                            uint16_t tx_len, uint8_t data1, uint8_t has_data,
                            uint8_t send_ack, uint8_t use_split)
{
    if (ulpi_wait(5000u) != 0)
        return 0u;
    uint32_t cmd = ((uint32_t)(tx_len & 0x7Fu))
                 | (((uint32_t)(ep & 0xFu)) << 7)
                 | (((uint32_t)(addr & 0x7Fu)) << 11)
                 | (((uint32_t)(pid & 0xFu)) << 18)
                 | (data1 ? (1u << 22) : 0u)
                 | (has_data ? (1u << 23) : 0u)
                 | (send_ack ? (1u << 24) : 0u)
                 | (((uint32_t)((tx_len >> 7) & 7u)) << 25)
                 | (use_split ? (1u << 28) : 0u);
    USB_XFER = cmd;
    if (ulpi_wait(5000u) != 0)
        return 0u;
    return USB_STAT;
}

static void ulpi_set_split(uint8_t hub, uint8_t sc, uint8_t port, uint8_t ls, uint8_t et)
{
    USB_SPLIT = ((uint32_t)(hub & 0x7Fu))
              | (sc ? (1u << 7) : 0u)
              | (((uint32_t)(port & 0x7Fu)) << 8)
              | (ls ? (1u << 16) : 0u)
              | (((uint32_t)(et & 3u)) << 17);
}

static uint8_t  stat_pid(uint32_t st) { return (uint8_t)((st >> 8) & 0xFu); }
static uint16_t stat_rxlen(void)     { return (uint16_t)(USB_STAT2 & 0x3FFu); }

/* Control transfer honoring exact ep0_mps (8/16/32/64 B) for both Direct FS/HS & Hub SPLIT */
static int usb_ctrl_ep0(uint8_t addr, uint8_t ep0_mps, uint8_t use_split, uint8_t port, uint8_t ls,
                        uint8_t bmReq, uint8_t bReq, uint16_t wVal, uint16_t wIdx,
                        uint8_t *data, uint16_t wLen)
{
    if (ep0_mps < 8u)
        ep0_mps = 8u;

    uint8_t use_pre = (!g_root_hs && !use_split && g_pn.usb_is_hub && ls) ? 1u : 0u;
    ulpi_set_ls_pre(use_pre);

    uint8_t setup[8];
    setup[0] = bmReq;
    setup[1] = bReq;
    setup[2] = (uint8_t)(wVal);
    setup[3] = (uint8_t)(wVal >> 8);
    setup[4] = (uint8_t)(wIdx);
    setup[5] = (uint8_t)(wIdx >> 8);
    setup[6] = (uint8_t)(wLen);
    setup[7] = (uint8_t)(wLen >> 8);

    ulpi_wr_tx(setup, 8u);
    if (use_split) {
        ulpi_set_split(g_hub_addr, 0u, port, ls, 0u);
        uint32_t st = ulpi_tx_pkt(addr, 0u, PID_SETUP, 8u, 0u, 1u, 0u, 1u);
        if (stat_pid(st) != PID_ACK) {
            ulpi_set_ls_pre(0u);
            return -1;
        }
        ulpi_set_split(g_hub_addr, 1u, port, ls, 0u);
        for (int r = 0; r < 16; ++r) {
            st = ulpi_tx_pkt(addr, 0u, PID_SETUP, 0u, 0u, 0u, 0u, 1u);
            if (stat_pid(st) == PID_ACK)
                break;
            if (stat_pid(st) != PID_NYET) {
                ulpi_set_ls_pre(0u);
                return -1;
            }
        }
    } else {
        uint32_t st = 0u;
        int ok = 0;
        for (int sr = 0; sr < 3; ++sr) {
            ulpi_wr_tx(setup, 8u);
            st = ulpi_tx_pkt(addr, 0u, PID_SETUP, 8u, 0u, 1u, 0u, 0u);
            if (stat_pid(st) == PID_ACK) {
                ok = 1;
                break;
            }
            uart_puts("[USB]  SETUP fail st=");
            uart_puthex(st);
            uart_puts(" phy=");
            uart_puthex(USB_PHY);
            uart_puts(" raw=");
            uart_puthex(USB_RX_BUF(0u));
            uart_puts("\n");
            delay_us(500u);
        }
        if (!ok) {
            ulpi_set_ls_pre(0u);
            return -1;
        }
    }

    uint16_t got = 0u;
    uint8_t  dt  = 1u;

    if ((bmReq & 0x80u) && wLen > 0u) {
        while (got < wLen) {
            uint32_t st = 0u;
            uint8_t  p  = 0u;
            if (use_split) {
                for (int r = 0; r < 32; ++r) {
                    ulpi_set_split(g_hub_addr, 0u, port, ls, 0u);
                    st = ulpi_tx_pkt(addr, 0u, PID_IN, 0u, 0u, 0u, 0u, 1u);
                    if (stat_pid(st) != PID_ACK) {
                        ulpi_set_ls_pre(0u);
                        return -1;
                    }
                    ulpi_set_split(g_hub_addr, 1u, port, ls, 0u);
                    for (int cr = 0; cr < 16; ++cr) {
                        st = ulpi_tx_pkt(addr, 0u, PID_IN, 0u, dt, 0u, 0u, 1u);
                        p = stat_pid(st);
                        if (p == PID_DATA0 || p == PID_DATA1 || p == PID_NAK)
                            break;
                        if (p != PID_NYET) {
                            ulpi_set_ls_pre(0u);
                            return -1;
                        }
                    }
                    if (p == PID_DATA0 || p == PID_DATA1)
                        break;
                    delay_us(200u);
                }
            } else {
                for (int r = 0; r < 256; ++r) {
                    st = ulpi_tx_pkt(addr, 0u, PID_IN, 0u, dt, 0u, 1u, 0u);
                    p = stat_pid(st);
                    if (p == PID_DATA0 || p == PID_DATA1)
                        break;
                    if (p != PID_NAK) {
                        ulpi_set_ls_pre(0u);
                        return -1;
                    }
                    delay_us(100u);
                }
            }
            if (p != PID_DATA0 && p != PID_DATA1) {
                if (!use_split) {
                    uart_puts("[USB]  IN fail p=");
                    uart_puthex8(p);
                    uart_puts(" st=");
                    uart_puthex(st);
                    uart_puts(" phy=");
                    uart_puthex(USB_PHY);
                    uart_puts(" raw=");
                    uart_puthex(USB_RX_BUF(0u));
                    uart_puts("\n");
                }
                ulpi_set_ls_pre(0u);
                return -1;
            }
            uint16_t n = stat_rxlen();
            if (n > (wLen - got))
                n = (uint16_t)(wLen - got);
            if (n > 0u && data)
                ulpi_rd_rx(data + got, n);
            got = (uint16_t)(got + n);
            dt ^= 1u;
            if (n < ep0_mps)
                break;
        }
        /* Status OUT ZLP */
        if (use_split) {
            ulpi_set_split(g_hub_addr, 0u, port, ls, 0u);
            ulpi_tx_pkt(addr, 0u, PID_OUT, 0u, 1u, 1u, 0u, 1u);
            ulpi_set_split(g_hub_addr, 1u, port, ls, 0u);
            for (int r = 0; r < 16; ++r) {
                uint32_t st = ulpi_tx_pkt(addr, 0u, PID_OUT, 0u, 1u, 0u, 0u, 1u);
                if (stat_pid(st) == PID_ACK)
                    break;
            }
        } else {
            for (int r = 0; r < 16; ++r) {
                uint32_t st = ulpi_tx_pkt(addr, 0u, PID_OUT, 0u, 1u, 1u, 0u, 0u);
                uint8_t p = stat_pid(st);
                if (p == PID_ACK || p == PID_NYET)
                    break;
                delay_us(100u);
            }
        }
    } else {
        /* Status IN ZLP */
        if (use_split) {
            for (int r = 0; r < 32; ++r) {
                ulpi_set_split(g_hub_addr, 0u, port, ls, 0u);
                ulpi_tx_pkt(addr, 0u, PID_IN, 0u, 0u, 0u, 0u, 1u);
                ulpi_set_split(g_hub_addr, 1u, port, ls, 0u);
                uint8_t p = 0u;
                for (int cr = 0; cr < 16; ++cr) {
                    uint32_t st = ulpi_tx_pkt(addr, 0u, PID_IN, 0u, 1u, 0u, 0u, 1u);
                    p = stat_pid(st);
                    if (p == PID_DATA1 || p == PID_DATA0 || p == PID_NAK)
                        break;
                }
                if (p == PID_DATA1 || p == PID_DATA0)
                    break;
                delay_us(200u);
            }
        } else {
            for (int r = 0; r < 256; ++r) {
                uint32_t st = ulpi_tx_pkt(addr, 0u, PID_IN, 0u, 1u, 0u, 1u, 0u);
                uint8_t p = stat_pid(st);
                if (p == PID_DATA1 || p == PID_DATA0)
                    break;
                if (p != PID_NAK)
                    break;
                delay_us(100u);
            }
        }
    }

    ulpi_set_ls_pre(0u);
    return (int)got;
}

static int usb_bulk_out(const uint8_t *buf, uint32_t len)
{
    uint32_t off = 0u;
    while (off < len) {
        uint16_t chunk = (uint16_t)((len - off > g_msc_mps) ? g_msc_mps : (len - off));
        ulpi_wr_tx(buf + off, chunk);
        if (g_msc_use_split) {
            ulpi_set_split(g_hub_addr, 0u, g_msc_port, 0u, 2u);
            uint32_t st = ulpi_tx_pkt(g_msc_addr, g_msc_ep_out, PID_OUT, chunk, g_msc_dt_out, 1u, 0u, 1u);
            if (stat_pid(st) != PID_ACK)
                return -1;
            ulpi_set_split(g_hub_addr, 1u, g_msc_port, 0u, 2u);
            for (int r = 0; r < 16; ++r) {
                st = ulpi_tx_pkt(g_msc_addr, g_msc_ep_out, PID_OUT, 0u, g_msc_dt_out, 0u, 0u, 1u);
                if (stat_pid(st) == PID_ACK)
                    break;
                if (stat_pid(st) != PID_NYET && stat_pid(st) != PID_NAK)
                    return -1;
            }
        } else {
            uint32_t st = ulpi_tx_pkt(g_msc_addr, g_msc_ep_out, PID_OUT, chunk, g_msc_dt_out, 1u, 0u, 0u);
            uint8_t p = stat_pid(st);
            if (p == PID_NYET) {
                for (int r = 0; r < 16; ++r) {
                    st = ulpi_tx_pkt(g_msc_addr, g_msc_ep_out, PID_PING, 0u, 0u, 0u, 0u, 0u);
                    if (stat_pid(st) == PID_ACK)
                        break;
                }
            } else if (p != PID_ACK) {
                return -1;
            }
        }
        g_msc_dt_out ^= 1u;
        off += chunk;
    }
    return 0;
}

static int usb_bulk_in(uint8_t *buf, uint32_t len)
{
    uint32_t off = 0u;
    while (off < len) {
        uint8_t p = 0u;
        if (g_msc_use_split) {
            for (int r = 0; r < 32; ++r) {
                ulpi_set_split(g_hub_addr, 0u, g_msc_port, 0u, 2u);
                uint32_t st = ulpi_tx_pkt(g_msc_addr, g_msc_ep_in, PID_IN, 0u, 0u, 0u, 0u, 1u);
                if (stat_pid(st) != PID_ACK)
                    return -1;
                ulpi_set_split(g_hub_addr, 1u, g_msc_port, 0u, 2u);
                for (int cr = 0; cr < 16; ++cr) {
                    st = ulpi_tx_pkt(g_msc_addr, g_msc_ep_in, PID_IN, 0u, g_msc_dt_in, 0u, 0u, 1u);
                    p = stat_pid(st);
                    if (p == PID_DATA0 || p == PID_DATA1 || p == PID_NAK)
                        break;
                    if (p != PID_NYET)
                        return -1;
                }
                if (p == PID_DATA0 || p == PID_DATA1)
                    break;
            }
        } else {
            for (int r = 0; r < 32; ++r) {
                uint32_t st = ulpi_tx_pkt(g_msc_addr, g_msc_ep_in, PID_IN, 0u, g_msc_dt_in, 0u, 1u, 0u);
                p = stat_pid(st);
                if (p == PID_DATA0 || p == PID_DATA1)
                    break;
                if (p != PID_NAK)
                    return -1;
            }
        }
        if (p != PID_DATA0 && p != PID_DATA1)
            return -1;
        uint16_t n = stat_rxlen();
        if (n > (len - off))
            n = (uint16_t)(len - off);
        if (n > 0u)
            ulpi_rd_rx(buf + off, n);
        g_msc_dt_in ^= 1u;
        off += n;
        if (n < g_msc_mps)
            break;
    }
    return (int)off;
}

int usb_msc_read_sector(uint32_t lba, uint8_t *dst512)
{
    if (!g_pn.usb_msc_ok || !dst512)
        return -1;
    uint8_t cbw[31];
    for (int i = 0; i < 31; ++i)
        cbw[i] = 0u;
    cbw[0] = 'U'; cbw[1] = 'S'; cbw[2] = 'B'; cbw[3] = 'C';
    uint32_t tag = g_msc_tag++;
    cbw[4] = (uint8_t)(tag);
    cbw[5] = (uint8_t)(tag >> 8);
    cbw[6] = (uint8_t)(tag >> 16);
    cbw[7] = (uint8_t)(tag >> 24);
    cbw[8] = 0x00u; cbw[9] = 0x02u; /* 512 bytes */
    cbw[12] = 0x80u;                 /* Data IN */
    cbw[14] = 10u;                   /* CDB length */
    cbw[15] = 0x28u;                 /* SCSI READ(10) */
    cbw[17] = (uint8_t)(lba >> 24);
    cbw[18] = (uint8_t)(lba >> 16);
    cbw[19] = (uint8_t)(lba >> 8);
    cbw[20] = (uint8_t)(lba);
    cbw[23] = 1u;                    /* 1 sector */

    if (usb_bulk_out(cbw, 31u) != 0)
        return -1;
    if (usb_bulk_in(dst512, 512u) < 512)
        return -1;
    uint8_t csw[13];
    if (usb_bulk_in(csw, 13u) < 13)
        return -1;
    return (csw[0] == 'U' && csw[1] == 'S' && csw[2] == 'B' && csw[3] == 'S' && csw[12] == 0u) ? 0 : -1;
}

int usb_msc_write_sector(uint32_t lba, const uint8_t *src512)
{
    if (!g_pn.usb_msc_ok || !src512)
        return -1;
    uint8_t cbw[31];
    for (int i = 0; i < 31; ++i)
        cbw[i] = 0u;
    cbw[0] = 'U'; cbw[1] = 'S'; cbw[2] = 'B'; cbw[3] = 'C';
    uint32_t tag = g_msc_tag++;
    cbw[4] = (uint8_t)(tag);
    cbw[5] = (uint8_t)(tag >> 8);
    cbw[6] = (uint8_t)(tag >> 16);
    cbw[7] = (uint8_t)(tag >> 24);
    cbw[8] = 0x00u; cbw[9] = 0x02u; /* 512 bytes */
    cbw[12] = 0x00u;                 /* Data OUT */
    cbw[14] = 10u;                   /* CDB length */
    cbw[15] = 0x2Au;                 /* SCSI WRITE(10) */
    cbw[17] = (uint8_t)(lba >> 24);
    cbw[18] = (uint8_t)(lba >> 16);
    cbw[19] = (uint8_t)(lba >> 8);
    cbw[20] = (uint8_t)(lba);
    cbw[23] = 1u;                    /* 1 sector */

    if (usb_bulk_out(cbw, 31u) != 0)
        return -1;
    if (usb_bulk_out(src512, 512u) != 0)
        return -1;
    uint8_t csw[13];
    if (usb_bulk_in(csw, 13u) < 13)
        return -1;
    return (csw[0] == 'U' && csw[1] == 'S' && csw[2] == 'B' && csw[3] == 'S' && csw[12] == 0u) ? 0 : -1;
}

static uint32_t usb_msc_read_capacity(void)
{
    uint8_t cbw[31];
    for (int i = 0; i < 31; ++i)
        cbw[i] = 0u;
    cbw[0] = 'U'; cbw[1] = 'S'; cbw[2] = 'B'; cbw[3] = 'C';
    uint32_t tag = g_msc_tag++;
    cbw[4] = (uint8_t)(tag);
    cbw[5] = (uint8_t)(tag >> 8);
    cbw[6] = (uint8_t)(tag >> 16);
    cbw[7] = (uint8_t)(tag >> 24);
    cbw[8] = 8u;     /* 8 bytes response */
    cbw[12] = 0x80u; /* Data IN */
    cbw[14] = 10u;
    cbw[15] = 0x25u; /* SCSI READ CAPACITY(10) */

    if (usb_bulk_out(cbw, 31u) != 0)
        return 0u;
    uint8_t cap[8];
    if (usb_bulk_in(cap, 8u) < 8)
        return 0u;
    uint8_t csw[13];
    if (usb_bulk_in(csw, 13u) < 13)
        return 0u;
    if (csw[0] != 'U' || csw[1] != 'S' || csw[2] != 'B' || csw[3] != 'S' || csw[12] != 0u)
        return 0u;
    uint32_t last_lba = ((uint32_t)cap[0] << 24) | ((uint32_t)cap[1] << 16)
                      | ((uint32_t)cap[2] << 8)  | (uint32_t)cap[3];
    return (last_lba == 0xFFFFFFFFu) ? 0xFFFFFFFFu : (last_lba + 1u);
}

uint32_t usb_msc_get_sectors(void)
{
    return g_msc_sectors;
}

static void usb_configure_and_bind(uint8_t addr, uint8_t ep0_mps, uint8_t use_split,
                                   uint8_t port, uint8_t is_ls, uint16_t vid, uint16_t pid)
{
    uint8_t cfg[512];
    int got = usb_ctrl_ep0(addr, ep0_mps, use_split, port, is_ls, 0x80u, 0x06u, 0x0200u, 0u, cfg, 9u);
    if (got < 9) {
        uart_puts("[USB] cfg9 fail\n");
        return;
    }
    uint8_t  cfg_val = cfg[5] ? cfg[5] : 1u;
    uint16_t tot     = rd16(cfg + 2);
    if (tot > (uint16_t)sizeof(cfg))
        tot = (uint16_t)sizeof(cfg);
    if (tot > 9u) {
        got = usb_ctrl_ep0(addr, ep0_mps, use_split, port, is_ls, 0x80u, 0x06u, 0x0200u, 0u, cfg, tot);
        if (got < 9) {
            uart_puts("[USB] cfg full fail\n");
            return;
        }
    }
    if (usb_ctrl_ep0(addr, ep0_mps, use_split, port, is_ls, 0x00u, 0x09u, cfg_val, 0u, 0, 0u) < 0) {
        uart_puts("[USB] set_cfg fail\n");
        return;
    }

    uart_puts("[USB] ");
    uart_puthex(((uint32_t)vid << 16) | pid);
    uart_puts(" cfg=");
    uart_puthex8(cfg_val);
    uart_puts(" tot=");
    uart_puthex((uint32_t)tot);
    uart_puts("\n");

    uint8_t  cur_if   = 0u, cur_cls = 0u, cur_sub = 0u, cur_proto = 0u;
    uint8_t  msc_in   = 0u, msc_out = 0u;
    uint16_t msc_mps  = 64u;
    uint16_t off      = 0u;

    while ((uint16_t)(off + 2u) <= (uint16_t)got) {
        uint8_t dlen  = cfg[off];
        uint8_t dtype = cfg[off + 1u];
        if (dlen < 2u || (uint16_t)(off + dlen) > (uint16_t)got)
            break;

        if (dtype == 0x04u && dlen >= 9u) {
            cur_if    = cfg[off + 2u];
            cur_cls   = cfg[off + 5u];
            cur_sub   = cfg[off + 6u];
            cur_proto = cfg[off + 7u];
            uart_puts("[USB]  IF=");
            uart_puthex8(cur_if);
            uart_puts(" c=");
            uart_puthex8(cur_cls);
            uart_puts(" s=");
            uart_puthex8(cur_sub);
            uart_puts(" p=");
            uart_puthex8(cur_proto);
            uart_puts("\n");
        } else if (dtype == 0x05u && dlen >= 7u) {
            uint8_t  ep_addr = cfg[off + 2u];
            uint8_t  ep_attr = cfg[off + 3u] & 3u;
            uint16_t ep_mps  = rd16(cfg + off + 4u);

            if (cur_cls == 0x03u && (ep_addr & 0x80u) != 0u && ep_attr == 3u) {
                uart_puts("[USB]   HID EP=");
                uart_puthex8(ep_addr);
                uart_puts(" mps=");
                uart_puthex8((uint8_t)(ep_mps & 0xFFu));
                uart_puts("\n");
                if (cur_sub == 1u && cur_proto == 1u && !g_kbd.valid) {
                    g_kbd.valid     = 1u;
                    g_kbd.addr      = addr;
                    g_kbd.ep        = ep_addr & 0x0Fu;
                    g_kbd.if_num    = cur_if;
                    g_kbd.mps       = (uint8_t)(ep_mps > 64u ? 64u : ep_mps);
                    g_kbd.use_split = use_split;
                    g_kbd.port      = port;
                    g_kbd.is_ls     = is_ls;
                    g_kbd.dt        = 0u;
                    (void)usb_ctrl_ep0(addr, ep0_mps, use_split, port, is_ls,
                                       0x21u, 0x0Bu, 0u, cur_if, 0, 0u); /* SET_PROTOCOL(Boot) */
                    (void)usb_ctrl_ep0(addr, ep0_mps, use_split, port, is_ls,
                                       0x21u, 0x0Au, 0u, cur_if, 0, 0u); /* SET_IDLE(0) */
                    g_pn.usb_kbd_ok = 1u;
                } else if (cur_sub == 1u && cur_proto == 2u && !g_mouse.valid) {
                    g_mouse.valid     = 1u;
                    g_mouse.addr      = addr;
                    g_mouse.ep        = ep_addr & 0x0Fu;
                    g_mouse.if_num    = cur_if;
                    g_mouse.mps       = (uint8_t)(ep_mps > 64u ? 64u : ep_mps);
                    g_mouse.use_split = use_split;
                    g_mouse.port      = port;
                    g_mouse.is_ls     = is_ls;
                    g_mouse.dt        = 0u;
                    (void)usb_ctrl_ep0(addr, ep0_mps, use_split, port, is_ls,
                                       0x21u, 0x0Bu, 0u, cur_if, 0, 0u);
                    (void)usb_ctrl_ep0(addr, ep0_mps, use_split, port, is_ls,
                                       0x21u, 0x0Au, 0u, cur_if, 0, 0u);
                    g_pn.usb_mouse_ok = 1u;
                }
            } else if (cur_cls == 0x08u && ep_attr == 2u) {
                if ((ep_addr & 0x80u) != 0u && msc_in == 0u) {
                    msc_in = ep_addr & 0x0Fu;
                    if (ep_mps >= 64u && ep_mps <= 512u)
                        msc_mps = ep_mps;
                } else if ((ep_addr & 0x80u) == 0u && msc_out == 0u) {
                    msc_out = ep_addr & 0x0Fu;
                }
            }
        }
        off = (uint16_t)(off + dlen);
    }

    uart_puts("[USB] ");
    uart_puthex(((uint32_t)vid << 16) | pid);
    if (g_kbd.valid && g_kbd.addr == addr)     uart_puts(" Kbd");
    if (g_mouse.valid && g_mouse.addr == addr) uart_puts(" Mouse");

    if (msc_in != 0u && msc_out != 0u && !g_pn.usb_msc_ok) {
        g_msc_addr      = addr;
        g_msc_ep_in     = msc_in;
        g_msc_ep_out    = msc_out;
        g_msc_mps       = msc_mps;
        g_msc_use_split = use_split;
        g_msc_port      = port;
        g_msc_dt_in     = 0u;
        g_msc_dt_out    = 0u;
        g_pn.usb_msc_ok = 1u;
        g_msc_sectors   = usb_msc_read_capacity();
        uart_puts(" MSC");
        uart_puts("\n");
        (void)fat_automount(usb_msc_read_sector, "USB");
    } else {
        uart_puts("\n");
    }
}

static void usb_enum_leaf(uint8_t new_addr, uint8_t use_split, uint8_t port, uint8_t is_ls)
{
    uint8_t desc[18];
    if (usb_ctrl_ep0(0u, 8u, use_split, port, is_ls, 0x80u, 0x06u, 0x0100u, 0u, desc, 8u) < 8)
        return;
    uint8_t ep0_mps = (desc[7] >= 8u) ? desc[7] : 8u;

    if (usb_ctrl_ep0(0u, ep0_mps, use_split, port, is_ls, 0x00u, 0x05u, new_addr, 0u, 0, 0u) < 0)
        return;
    delay_us(5000u);

    if (usb_ctrl_ep0(new_addr, ep0_mps, use_split, port, is_ls, 0x80u, 0x06u, 0x0100u, 0u, desc, 18u) < 18)
        return;

    uint16_t vid = rd16(desc + 8);
    uint16_t pid = rd16(desc + 10);
    usb_configure_and_bind(new_addr, ep0_mps, use_split, port, is_ls, vid, pid);
}

static int usb_enum_root(uint8_t is_ls)
{
    uint8_t desc[18];
    if (usb_ctrl_ep0(0u, 8u, 0u, 0u, is_ls, 0x80u, 0x06u, 0x0100u, 0u, desc, 8u) < 8) {
        uart_puts("[USB] Enum fail: dev8 st=");
        uart_puthex(USB_STAT);
        uart_puts("\n");
        return -1;
    }
    uint8_t ep0_mps = (desc[7] >= 8u) ? desc[7] : 8u;

    if (usb_ctrl_ep0(0u, ep0_mps, 0u, 0u, is_ls, 0x00u, 0x05u, 1u, 0u, 0, 0u) < 0) {
        uart_puts("[USB] Enum fail: setaddr st=");
        uart_puthex(USB_STAT);
        uart_puts("\n");
        return -1;
    }
    delay_us(10000u);

    if (usb_ctrl_ep0(1u, ep0_mps, 0u, 0u, is_ls, 0x80u, 0x06u, 0x0100u, 0u, desc, 18u) < 18) {
        uart_puts("[USB] Enum fail: dev18 st=");
        uart_puthex(USB_STAT);
        uart_puts("\n");
        return -1;
    }

    uint16_t vid = rd16(desc + 8);
    uint16_t pid = rd16(desc + 10);

    if (desc[4] == 0x09u) {
        /* USB 2.0 Hub */
        g_hub_addr     = 1u;
        g_pn.usb_is_hub = 1u;
        if (usb_ctrl_ep0(1u, ep0_mps, 0u, 0u, is_ls, 0x00u, 0x09u, 1u, 0u, 0, 0u) < 0)
            return -1;

        uint8_t hdesc[9];
        uint8_t nports = 4u;
        if (usb_ctrl_ep0(1u, ep0_mps, 0u, 0u, is_ls, 0xA0u, 0x06u, 0x2900u, 0u, hdesc, 9u) >= 3 &&
            hdesc[2] >= 1u && hdesc[2] <= 8u)
            nports = hdesc[2];

        for (uint8_t p = 1u; p <= nports; ++p)
            (void)usb_ctrl_ep0(1u, ep0_mps, 0u, 0u, is_ls, 0x23u, 0x03u, 8u, p, 0, 0u); /* PORT_POWER */
        delay_us(50000u);

        uint8_t next_addr = 2u;
        for (uint8_t p = 1u; p <= nports; ++p) {
            uint8_t pst[4];
            if (usb_ctrl_ep0(1u, ep0_mps, 0u, 0u, is_ls, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            if ((pst[0] & 1u) == 0u)
                continue;

            (void)usb_ctrl_ep0(1u, ep0_mps, 0u, 0u, is_ls, 0x23u, 0x03u, 4u, p, 0, 0u); /* PORT_RESET */
            delay_us(20000u);
            if (usb_ctrl_ep0(1u, ep0_mps, 0u, 0u, is_ls, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            (void)usb_ctrl_ep0(1u, ep0_mps, 0u, 0u, is_ls, 0x23u, 0x01u, 20u, p, 0, 0u); /* C_PORT_RESET */
            if ((pst[0] & 1u) == 0u)
                continue;

            uint8_t child_hs    = (g_root_hs && ((pst[1] & 0x04u) != 0u)) ? 1u : 0u;
            uint8_t child_ls    = ((pst[1] & 0x02u) != 0u) ? 1u : 0u;
            uint8_t child_split = (g_root_hs && !child_hs) ? 1u : 0u;
            usb_enum_leaf(next_addr++, child_split, p, child_ls);
        }
    } else {
        /* Direct device (e.g. Logitech Unifying 046d:c52b, Flash Drive, HID) */
        g_pn.usb_is_hub = 0u;
        usb_configure_and_bind(1u, ep0_mps, 0u, 0u, is_ls, vid, pid);
    }
    return 0;
}

void usb_host_init_and_scan(void)
{
    g_root_hs         = 0u;
    g_hub_addr        = 0u;
    g_msc_addr        = 0u;
    g_msc_sectors     = 0u;
    g_kbd.valid       = 0u;
    g_mouse.valid     = 0u;
    g_prev_mod        = 0u;
    g_prev_mouse_btn  = 0u;
    for (int i = 0; i < 6; ++i)
        g_prev_keys[i] = 0u;
    g_pn.usb_ready    = 0u;
    g_pn.usb_is_hub   = 0u;
    g_pn.usb_kbd_ok   = 0u;
    g_pn.usb_mouse_ok = 0u;
    g_pn.usb_msc_ok   = 0u;

    if (USB_ID != 0x554C5049u)
        return;

    /* Reset ULPI PHY FSM only on first init so hotplug rescans keep cached u_line_st */
    if (!g_usb_fsm_inited) {
        USB_CTRL = 0u;
        delay_us(20u);
        USB_CTRL = 1u;
        delay_us(20u);
        g_usb_fsm_inited = 1u;
    } else {
        USB_CTRL = 0x01u;
        delay_us(20u);
    }

    int vid_lo = ulpi_phy_rd(0x00u);
    if (vid_lo < 0)
        return;
    int vid_hi = ulpi_phy_rd(0x01u);
    int pid_lo = ulpi_phy_rd(0x02u);
    int pid_hi = ulpi_phy_rd(0x03u);

    /* Configure USB3317 FS Host Idle + VBUS drive & D+/D- pulldowns, wait for attach debounce */
    (void)ulpi_phy_wr(0x04u, 0x45u); /* SuspendM=1, TermSelect=1, XcvrSelect=01, OpMode=00 */
    (void)ulpi_phy_wr(0x0Au, 0x66u); /* DrvVbusExternal | DrvVbus | DmPulldown | DpPulldown */
    delay_us(20000u);

    int dbg15 = 0;
    uint8_t line_st = ulpi_read_linestate(&dbg15);
    uint8_t rxcmd0 = (uint8_t)((USB_PHY >> 8) & 0xFFu);
    uart_puts("[USB] PHY=");
    uart_puthex8((vid_hi >= 0) ? (uint8_t)vid_hi : 0xFFu);
    uart_puthex8((uint8_t)vid_lo);
    uart_putc(':');
    uart_puthex8((pid_hi >= 0) ? (uint8_t)pid_hi : 0xFFu);
    uart_puthex8((pid_lo >= 0) ? (uint8_t)pid_lo : 0xFFu);
    uart_puts(" dbg=");
    uart_puthex8((dbg15 >= 0) ? (uint8_t)dbg15 : 0xFFu);
    uart_puts(" rx=");
    uart_puthex8(rxcmd0);
    uart_puts("\n");

    if (line_st == 0u) {
        uart_puts("[USB] Root port idle (st=");
        uart_puthex(USB_STAT);
        uart_puts(")\n");
        return;
    }

    g_pn.usb_ready = 1u;
    if (line_st == 2u) {
        /* Direct Low-Speed attach */
        (void)ulpi_phy_wr(0x04u, 0x50u); /* SE0 bus reset */
        delay_us(15000u);
        (void)ulpi_phy_wr(0x04u, 0x46u); /* LS Normal: TermSelect=1, XcvrSelect=10 */
        USB_CTRL = 0x05u;                /* phy_rst_n=1, sof_en=1, hs_mode=0 */
        delay_us(15000u);
        g_root_hs = 0u;
        uart_puts("[USB] Direct LS attach\n");
        usb_enum_root(1u);
    } else {
        /* Full-Speed or High-Speed attach -> attempt HS Chirp */
        USB_CTRL = 0x01u;
        (void)ulpi_phy_wr(0x04u, 0x50u);
        USB_CTRL = 0x21u; /* CHIRP_GO without premature sof_en */
        (void)ulpi_wait(60000u);

        if ((USB_STAT & (1u << 7)) != 0u) {
            USB_CTRL = 0x15u; /* HS Normal (480M) */
            delay_us(15000u);
            g_root_hs = 1u;
            uart_puts("[USB] Root HS (480M) attach\n");
            if (usb_enum_root(0u) != 0) {
                uart_puts("[USB] HS enum failed, trying FS (12M)\n");
                USB_CTRL = 0x01u;                /* Clear sof_en, hs_mode, u_hs_auto */
                (void)ulpi_phy_wr(0x04u, 0x50u); /* True SE0 USB reset (XcvrSelect=00, TermSelect=0, OpMode=10) */
                delay_us(20000u);
                (void)ulpi_phy_wr(0x04u, 0x45u); /* FS Normal (SuspendM=1, OpMode=00, TermSelect=1, XcvrSelect=01) */
                USB_CTRL = 0x05u;                /* phy_rst_n=1, sof_en=1, hs_mode=0 */
                delay_us(25000u);
                int fs_dbg = ulpi_phy_rd(0x15u);
                uint8_t fs_rx = (uint8_t)((USB_PHY >> 8) & 0xFFu);
                uart_puts("[USB] Root FS (12M) fallback dbg=");
                uart_puthex8((fs_dbg >= 0) ? (uint8_t)fs_dbg : 0xFFu);
                uart_puts(" rx=");
                uart_puthex8(fs_rx);
                uart_puts("\n");
                g_root_hs = 0u;
                (void)usb_enum_root(0u);
            }
        } else {
            /* Clean fallback to Full-Speed (12M, e.g. Logitech Unifying 046d:c52b) */
            delay_us(15000u);
            (void)ulpi_phy_wr(0x04u, 0x45u); /* SuspendM=1, TermSelect=1, XcvrSelect=01 */
            USB_CTRL = 0x05u;                /* phy_rst_n=1, sof_en=1, hs_mode=0 -> clears u_hs_auto */
            delay_us(15000u);
            g_root_hs = 0u;
            uart_puts("[USB] Root FS (12M) attach\n");
            (void)usb_enum_root(0u);
        }
    }
}

static int usb_int_in(usb_hid_dev_t *dev, uint8_t *buf, uint16_t max_len)
{
    uint8_t use_pre = (!g_root_hs && !dev->use_split && g_pn.usb_is_hub && dev->is_ls) ? 1u : 0u;
    ulpi_set_ls_pre(use_pre);

    uint32_t st;
    if (dev->use_split) {
        ulpi_set_split(g_hub_addr, 0u, dev->port, dev->is_ls, 3u);
        st = ulpi_tx_pkt(dev->addr, dev->ep, PID_IN, 0u, 0u, 0u, 0u, 1u);
        if (stat_pid(st) != PID_ACK) {
            ulpi_set_ls_pre(0u);
            return 0;
        }
        ulpi_set_split(g_hub_addr, 1u, dev->port, dev->is_ls, 3u);
        st = ulpi_tx_pkt(dev->addr, dev->ep, PID_IN, 0u, dev->dt, 0u, 0u, 1u);
    } else {
        st = ulpi_tx_pkt(dev->addr, dev->ep, PID_IN, 0u, dev->dt, 0u, 1u, 0u);
    }

    ulpi_set_ls_pre(0u);
    uint8_t p = stat_pid(st);
    if (p != PID_DATA0 && p != PID_DATA1)
        return 0;

    dev->dt ^= 1u;
    uint16_t n = stat_rxlen();
    if (n > max_len)
        n = max_len;
    if (n > 0u)
        ulpi_rd_rx(buf, n);
    return (int)n;
}

void usb_host_poll(void)
{
    uint32_t now = SYS_TIME_LO;

    /* Hotplug / detach monitor (500 ms) */
    if ((uint32_t)(now - g_last_hp_us) >= 500000u) {
        g_last_hp_us = now;
        if (g_pn.usb_ready) {
            uint8_t detached;
            if (g_root_hs) {
                detached = (((USB_PHY >> 12) & 3u) == 2u) ? 1u : 0u; /* RXCMD.RxEvent == HostDisconnect */
            } else {
                detached = (ulpi_read_linestate(0) == 0u) ? 1u : 0u;
            }
            if (detached) {
                blk_detach_dev_writeback(1u);
                g_pn.usb_ready    = 0u;
                g_pn.usb_is_hub   = 0u;
                g_pn.usb_kbd_ok   = 0u;
                g_pn.usb_mouse_ok = 0u;
                g_pn.usb_msc_ok   = 0u;
                g_msc_sectors     = 0u;
                g_root_hs         = 0u;
                g_kbd.valid       = 0u;
                g_mouse.valid     = 0u;
                USB_CTRL = 0x01u;
                (void)ulpi_phy_wr(0x04u, 0x45u);
                (void)ulpi_phy_wr(0x0Au, 0x66u);
                uart_puts("[USB] Detached\n");
                kvm_osd_redraw();
                return;
            }
        } else if (ulpi_read_linestate(0) != 0u) {
            usb_host_init_and_scan();
            kvm_osd_redraw();
            return;
        }
    }

    if ((uint32_t)(now - g_last_hid_us) < 8000u)
        return;
    g_last_hid_us = now;

    if (g_kbd.valid) {
        uint8_t rep[8];
        if (usb_int_in(&g_kbd, rep, 8u) >= 8) {
            static const uint8_t mod_xt[8] = {
                0x1Du, 0x2Au, 0x38u, 0x00u, 0x1Du, 0x36u, 0x38u, 0x00u
            };
            uint8_t mod_chg = rep[0] ^ g_prev_mod;
            if (!g_pn.osd_visible) {
                for (int b = 0; b < 8; ++b) {
                    if ((mod_chg & (1u << b)) != 0u && mod_xt[b] != 0u) {
                        uint8_t down = (rep[0] & (1u << b)) ? 1u : 0u;
                        NMB_KBD_PUSH = down ? mod_xt[b] : (uint32_t)(mod_xt[b] | 0x80u);
                    }
                }
            }
            g_prev_mod = rep[0];

            for (int i = 2; i < 8; ++i) {
                if (rep[i] != 0u) {
                    int seen = 0;
                    for (int j = 0; j < 6; ++j) {
                        if (g_prev_keys[j] == rep[i])
                            seen = 1;
                    }
                    if (!seen && !kvm_osd_handle_hid_key(rep[i], 1u, rep[0])) {
                        uint8_t xt = hid_usage_to_xt(rep[i]);
                        if (xt)
                            NMB_KBD_PUSH = xt;
                    }
                }
            }
            for (int j = 0; j < 6; ++j) {
                if (g_prev_keys[j] != 0u) {
                    int still = 0;
                    for (int i = 2; i < 8; ++i) {
                        if (rep[i] == g_prev_keys[j])
                            still = 1;
                    }
                    if (!still && !kvm_osd_handle_hid_key(g_prev_keys[j], 0u, rep[0])) {
                        uint8_t xt = hid_usage_to_xt(g_prev_keys[j]);
                        if (xt)
                            NMB_KBD_PUSH = (uint32_t)(xt | 0x80u);
                    }
                }
                g_prev_keys[j] = rep[2 + j];
            }
        }
    }

    if (g_mouse.valid) {
        uint8_t rep[8];
        if (usb_int_in(&g_mouse, rep, 8u) >= 3) {
            uint8_t btn = rep[0] & 0x07u;
            uint8_t dx  = rep[1];
            uint8_t dy  = rep[2];
            if (dx != 0u || dy != 0u || btn != g_prev_mouse_btn) {
                NMB_MOUSE_INJ = ((uint32_t)btn << 16) | ((uint32_t)dy << 8) | (uint32_t)dx;
                g_prev_mouse_btn = btn;
            }
        }
    }
}
