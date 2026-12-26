/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus DDC2 UART KVM Console & 80x32 Hardware OSD Menu */

#include "regs.h"

static uint8_t g_uart_esc = 0u;

static void osd_put_cell(uint32_t row, uint32_t col, char ch, uint8_t attr)
{
    if (row >= 32u || col >= 80u)
        return;
    NMB_OSD_CELL(row * 80u + col) = ((uint32_t)attr << 8) | (uint8_t)ch;
}

static void osd_puts_at(uint32_t row, uint32_t col, const char *s, uint8_t attr)
{
    while (*s && col < 80u)
        osd_put_cell(row, col++, *s++, attr);
}

static void osd_puthex16(uint32_t row, uint32_t col, uint16_t v, uint8_t attr)
{
    static const char h[16] = "0123456789ABCDEF";
    for (int i = 3; i >= 0; --i)
        osd_put_cell(row, col++, h[(v >> (i * 4)) & 0xFu], attr);
}

void kvm_osd_init(void)
{
#ifdef TARGET_G1
    const uint32_t cells = 80u * 25u;
#else
    const uint32_t cells = 80u * 32u;
#endif
    for (uint32_t c = 0u; c < cells; ++c)
        NMB_OSD_CELL(c) = 0x0020u; /* Transparent */
}

void kvm_osd_redraw(void)
{
    /* Clear OSD window area (rows 4..18, cols 10..69) */
    const uint8_t bg  = 0x1Fu; /* White on Blue */
    const uint8_t hdr = 0x4Fu; /* White on Red/Yellow banner */
    const uint8_t hi  = 0x1Eu; /* Yellow on Blue */

    for (uint32_t r = 4u; r <= 20u; ++r) {
        for (uint32_t c = 10u; c < 70u; ++c)
            osd_put_cell(r, c, ' ', (r == 4u) ? hdr : bg);
    }

    osd_puts_at(4u, 12u, "PanoNimbus PC-186 Control OSD (1280x1024 DVI-I/VGA)", hdr);

    osd_puts_at(6u, 12u, "Board : ", bg);
#ifdef TARGET_G1
    osd_puts_at(6u, 20u, "Panologic G1 (XC3S1600E)", hi);
#else
    osd_puts_at(6u, 20u, (SYS_ID == SYS_ID_G2C) ? "Panologic G2 Rev C (LX100)" : "Panologic G2 Rev B (LX150)", hi);
#endif

    osd_puts_at(7u, 12u, "BIOS  : ", bg);
    osd_puts_at(7u, 20u, g_pn.bios_names[g_pn.bios_slot][0] ? g_pn.bios_names[g_pn.bios_slot] : "v1.32f", hi);

    osd_puts_at(8u, 12u, "Speed : ", bg);
    osd_puts_at(8u, 20u, g_pn.pace_8mhz ? "8.000 MHz (Stock)" : "25.000 MHz (Turbo)", hi);

    osd_puts_at(9u, 12u, "RAM   : ", bg);
    osd_puts_at(9u, 20u, g_pn.ram_1536k ? "1536 KB" : "1024 KB", hi);

    osd_puts_at(10u, 12u, "Drv A : ", bg);
    osd_puts_at(10u, 20u, g_pn.drv_present[0] ? (g_pn.drv_a_name[0] ? g_pn.drv_a_name : "Mounted (DDR2)") : "(Empty)", hi);

    osd_puts_at(11u, 12u, "RAMDsk: ", bg);
#ifdef TARGET_G1
    osd_puts_at(11u, 20u, g_pn.ramdisk_mode ? "24 MB (1x24M SASI)" : "24 MB (2x12M SASI)", hi);
#else
    osd_puts_at(11u, 20u, g_pn.ramdisk_mode ? "64 MB (1x64M SASI)" : "64 MB (2x32M SASI)", hi);
#endif

    osd_puts_at(12u, 12u, "8087  : ", bg);
    osd_puts_at(12u, 20u, g_pn.fpu_en ? "ON " : "OFF", hi);
    osd_puts_at(12u, 28u, "IBM Util: ", bg);
    osd_puts_at(12u, 38u, g_pn.util_en ? "ON (PN20162)" : "OFF", hi);

    osd_puts_at(13u, 12u, "USB   : ", bg);
    osd_puts_at(13u, 20u, g_pn.usb_ready ? (g_pn.usb_msc_ok ? "HS Hub + MSC" : "HS Hub Ready") : "No Device", hi);

    osd_puts_at(14u, 12u, "Net   : ", bg);
    osd_puts_at(14u, 20u, g_pn.eth_link ? "192.0.2.186 (TFTP/HTTP/SIOB)" : "Down", hi);

    uint32_t csip = NMB_DBG_CSIP;
    osd_puts_at(15u, 12u, "CS:IP : ", bg);
    osd_puthex16(15u, 20u, (uint16_t)(csip >> 16), hi);
    osd_put_cell(15u, 24u, ':', hi);
    osd_puthex16(15u, 25u, (uint16_t)(csip & 0xFFFFu), hi);

    osd_puts_at(17u, 12u, "Keys (~cmd on UART / F12 on USB):", bg);
    osd_puts_at(18u, 12u, "  ~m OSD   ~1/2/3 BIOS   ~t 8MHz/Turbo   ~d RAMDisk", hi);
    osd_puts_at(19u, 12u, "  ~f 8087  ~u IBM Util   ~s Save NVRAM   ~r Reset", hi);
}

static uint8_t ascii_to_xt(uint8_t c)
{
    if (c == '\r' || c == '\n') return 0x1Cu;
    if (c == 0x1Bu) return 0x01u;
    if (c == ' ')   return 0x39u;
    if (c == 0x08u || c == 0x7Fu) return 0x0Eu;
    if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32u);
    static const uint8_t alpha[26] = {
        0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,
        0x31,0x18,0x19,0x10,0x13,0x1F,0x14,0x16,0x2F,0x11,0x2D,0x15,0x2C
    };
    if (c >= 'a' && c <= 'z') return alpha[c - 'a'];
    if (c >= '1' && c <= '9') return (uint8_t)(0x02u + (c - '1'));
    if (c == '0') return 0x0Bu;
    return 0u;
}

void kvm_osd_poll(void)
{
    int ch = uart_getc_nb();
    if (ch < 0)
        return;

    uint8_t c = (uint8_t)ch;
    if (!g_uart_esc) {
        if (c == '~') {
            g_uart_esc = 1u;
            return;
        }
        /* Direct KVM keyboard injection to Nimbus SIO Ch A */
        uint8_t xt = ascii_to_xt(c);
        if (xt) {
            NMB_KBD_PUSH = xt;
            NMB_KBD_PUSH = (uint32_t)(xt | 0x80u);
        }
        return;
    }

    g_uart_esc = 0u;
    if (c == 'm') {
        g_pn.osd_visible ^= 1u;
        nmb_apply_ctrl();
        kvm_osd_redraw();
        uart_puts(g_pn.osd_visible ? "[OSD] ON\n" : "[OSD] OFF\n");
    } else if (c == '1' || c == '2' || c == '3') {
        uint8_t slot = (uint8_t)(c - '1');
        if (spi_load_bios_slot(slot) == 0) {
            nmb_reset_pulse();
            kvm_osd_redraw();
        }
    } else if (c == 't') {
        g_pn.pace_8mhz ^= 1u;
        nmb_apply_ctrl();
        kvm_osd_redraw();
        uart_puts(g_pn.pace_8mhz ? "[CPU] 8MHz\n" : "[CPU] Turbo\n");
    } else if (c == 'd') {
        blk_ramdisk_set_mode(g_pn.ramdisk_mode ^ 1u);
        kvm_osd_redraw();
#ifdef TARGET_G1
        uart_puts(g_pn.ramdisk_mode ? "[DSK] 1x24M\n" : "[DSK] 2x12M\n");
#else
        uart_puts(g_pn.ramdisk_mode ? "[DSK] 1x64M\n" : "[DSK] 2x32M\n");
#endif
    } else if (c == 'f') {
        g_pn.fpu_en ^= 1u;
        nmb_apply_ctrl();
        kvm_osd_redraw();
        uart_puts(g_pn.fpu_en ? "[FPU] ON\n" : "[FPU] OFF\n");
    } else if (c == 'u') {
        g_pn.util_en ^= 1u;
        nmb_apply_ctrl();
        kvm_osd_redraw();
        uart_puts(g_pn.util_en ? "[UTIL] ON\n" : "[UTIL] OFF\n");
    } else if (c == 's') {
        spi_save_nvram_and_cfg();
    } else if (c == 'r') {
        nmb_reset_pulse();
        uart_puts("[CPU] Reset\n");
    } else if (c == '?') {
        uart_puts("[STAT] CS:IP=0x");
        uart_puthex(NMB_DBG_CSIP);
        uart_puts(" DRV_A=");
        uart_putc(g_pn.drv_present[0] ? '1' : '0');
        uart_puts(" BIOS=");
        uart_putc((char)('0' + g_pn.bios_slot));
        uart_puts("\n");
    }
}
