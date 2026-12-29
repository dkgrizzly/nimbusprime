/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Floating 70x21 Hardware OSD Menu & DDC2 UART KVM Console */

#include "fat_fs.h"
#include "regs.h"

/* PanoMac-compatible framed binary UART KVM protocol (7 bytes: 0xA5,type,d0..d3,chk) */
#define UART_KVM_SYNC       0xA5u
#define UART_KVM_PKT_ABS    0x01u
#define UART_KVM_PKT_REL    0x02u
#define UART_KVM_PKT_KEY    0x03u
#define UART_KVM_PKT_CTRL   0x04u
#define UART_KVM_CTRL_REL   0x00u
#define UART_KVM_CTRL_PWR   0x01u
#define UART_KVM_CTRL_CMDOP 0x02u

#define KVM_HELD_MAX        12u

/* Floating 70x21 Window inside 80x25 Hardware OSD Grid */
#define OSD_COLS            80u
#define OSD_ROWS            25u
#define WIN_COL             5u
#define WIN_ROW             2u
#define WIN_W               70u
#define WIN_H               21u
#define WIN_INNER_COL       (WIN_COL + 2u)
#define WIN_INNER_W         (WIN_W - 4u)
#define ROW_HDR             (WIN_ROW + 0u)   /* row 2  */
#define ROW_SUB             (WIN_ROW + 1u)   /* row 3  */
#define ROW_DIV1            (WIN_ROW + 2u)   /* row 4  */
#define ROW_BODY            (WIN_ROW + 3u)   /* rows 5..19 (15 rows) */
#define BODY_ROWS           15u
#define ROW_DIV2            (WIN_ROW + 18u)  /* row 20 */
#define ROW_MSG             (WIN_ROW + 19u)  /* row 21 */
#define ROW_FTR             (WIN_ROW + 20u)  /* row 22 */

/* Attribute palette (IGRB {I,G,R,B}: bg in [6:4], fg in [3:0]) */
#define ATTR_TRANSP         0x00u
#define ATTR_BG             0x1Fu  /* White on Blue */
#define ATTR_HI             0x1Eu  /* Yellow on Blue */
#define ATTR_DIM            0x1Bu  /* Cyan on Blue */
#define ATTR_SEL            0x70u  /* Black on Light Grey */
#define ATTR_HDR            0x4Fu  /* White on Red */
#define ATTR_SUB            0x30u  /* Black on Cyan */
#define ATTR_FTR            0x70u  /* Black on Light Grey */
#define ATTR_OK             0x1Au  /* Bright Green on Blue */
#define ATTR_WARN           0x1Cu  /* Bright Red on Blue */

/* Menu pages */
enum {
    OSD_PAGE_MAIN = 0,
    OSD_PAGE_DISKS,
    OSD_PAGE_BROWSE,
    OSD_PAGE_AUDIO,
    OSD_PAGE_SETTINGS,
    OSD_PAGE_RTC_NVRAM,
    OSD_PAGE_CPU_MON,
    OSD_PAGE_NET_INFO
};

/* Browse target */
enum {
    BROWSE_TGT_DRVA = 0,
    BROWSE_TGT_DRVB = 1,
    BROWSE_TGT_SASI = 2,
    BROWSE_TGT_BIOS = 3,
    BROWSE_TGT_VIEW = 4
};

#define BROWSE_MAX_ENTRIES  48u
#define BROWSE_MAX_DEPTH    8u

static uint8_t  g_uart_esc = 0u;
static uint8_t  g_kvm_buf[7];
static uint8_t  g_kvm_pos = 0u;
static uint8_t  g_kvm_held[KVM_HELD_MAX];
static uint8_t  g_kvm_held_cnt = 0u;
static uint8_t  g_kvm_abs_valid = 0u;
static int16_t  g_kvm_last_nx = 0;
static int16_t  g_kvm_last_ny = 0;

/* OSD UI State */
static uint8_t      g_osd_page      = OSD_PAGE_MAIN;
static uint8_t      g_osd_cursor    = 0u;
static uint8_t      g_osd_scroll    = 0u;
static uint8_t      g_browse_tgt    = BROWSE_TGT_DRVA;
static fat_dev_t    g_browse_dev    = FAT_DEV_SD;
static fat_vol_t    g_browse_vol;
static uint32_t     g_dir_stack[BROWSE_MAX_DEPTH];
static char         g_dir_names[BROWSE_MAX_DEPTH][13];
static uint8_t      g_dir_depth     = 0u;
static fat_dirent_t g_dir_ents[BROWSE_MAX_ENTRIES];
static uint16_t     g_dir_count     = 0u;
static uint8_t      g_browse_ok     = 0u;
static uint32_t     g_mon_addr      = 0x000000u;
static uint8_t      g_mon_preset    = 0u;
static uint32_t     g_last_mon_us   = 0u;
static uint16_t     g_rtc_yr        = 1989u;
static uint8_t      g_rtc_mo        = 3u;
static uint8_t      g_rtc_da        = 14u;
static uint8_t      g_rtc_hh        = 12u;
static uint8_t      g_rtc_mi        = 0u;
static uint8_t      g_rtc_ss        = 0u;

/* ------------------------------------------------------------------------- */
/* Small string / number helpers                                              */
/* ------------------------------------------------------------------------- */
static void osd_set_msg(const char *s)
{
    uint32_t i = 0u;
    if (s) {
        while (s[i] && i < (sizeof(g_pn.status_msg) - 1u)) {
            g_pn.status_msg[i] = s[i];
            ++i;
        }
    }
    g_pn.status_msg[i] = '\0';
}

static uint32_t fmt_u32(char *dst, uint32_t v)
{
    char tmp[10];
    uint32_t n = 0u;
    if (v == 0u) {
        dst[0] = '0';
        return 1u;
    }
    while (v > 0u) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    for (uint32_t i = 0u; i < n; ++i)
        dst[i] = tmp[n - 1u - i];
    return n;
}

static uint32_t fmt_u2(char *dst, uint8_t v)
{
    dst[0] = (char)('0' + ((v / 10u) % 10u));
    dst[1] = (char)('0' + (v % 10u));
    return 2u;
}

static uint32_t app_str(char *dst, uint32_t pos, uint32_t cap, const char *s)
{
    if (!s)
        return pos;
    while (*s && pos + 1u < cap)
        dst[pos++] = *s++;
    dst[pos] = '\0';
    return pos;
}

static uint32_t app_hex(char *dst, uint32_t pos, uint32_t cap, uint32_t v, uint8_t digits)
{
    static const char h[16] = "0123456789ABCDEF";
    for (int i = (int)digits - 1; i >= 0 && pos + 1u < cap; --i)
        dst[pos++] = h[(v >> (i * 4)) & 0xFu];
    dst[pos] = '\0';
    return pos;
}

static uint32_t app_size(char *dst, uint32_t pos, uint32_t cap, uint32_t bytes)
{
    char num[12];
    uint32_t n;
    if (bytes >= 1024u * 1024u) {
        n = fmt_u32(num, bytes >> 20);
        num[n++] = 'M';
        num[n] = '\0';
    } else if (bytes >= 1024u) {
        n = fmt_u32(num, bytes >> 10);
        num[n++] = 'K';
        num[n] = '\0';
    } else {
        n = fmt_u32(num, bytes);
        num[n++] = 'B';
        num[n] = '\0';
    }
    return app_str(dst, pos, cap, num);
}

static uint8_t bcd_to_bin(uint8_t b)
{
    return (uint8_t)(((b >> 4) * 10u) + (b & 0x0Fu));
}

static uint8_t bin_to_bcd(uint8_t v)
{
    return (uint8_t)(((v / 10u) << 4) | (v % 10u));
}

static uint8_t vol_percent(void)
{
    if (g_pn.audio_mute)
        return 0u;
    uint32_t gain = 16u - (uint32_t)(g_pn.audio_atten & 0x0Fu);
    return (uint8_t)((gain * 100u + 8u) / 16u);
}

static uint8_t str_has_ext_ci(const char *s, const char *ext)
{
    uint32_t sl = 0u, el = 0u;
    while (s[sl]) ++sl;
    while (ext[el]) ++el;
    if (sl < el)
        return 0u;
    for (uint32_t i = 0u; i < el; ++i) {
        char a = s[sl - el + i];
        char b = ext[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (a != b)
            return 0u;
    }
    return 1u;
}

/* ------------------------------------------------------------------------- */
/* OSD cell drawing primitives                                                */
/* ------------------------------------------------------------------------- */
static void osd_put_cell(uint32_t row, uint32_t col, char ch, uint8_t attr)
{
    if (row >= OSD_ROWS || col >= OSD_COLS)
        return;
    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 32);
    NMB_OSD_CELL(row * OSD_COLS + col) = ((uint32_t)attr << 8) | (uint8_t)ch;
}

static void osd_fill_win_row(uint32_t row, char ch, uint8_t attr)
{
    for (uint32_t c = WIN_COL; c < WIN_COL + WIN_W; ++c)
        osd_put_cell(row, c, ch, attr);
}

static void osd_puts_clip(uint32_t row, uint32_t col, uint32_t max_col, const char *s, uint8_t attr)
{
    while (*s && col < max_col)
        osd_put_cell(row, col++, *s++, attr);
}

static void osd_draw_item(uint32_t row, uint8_t selected, const char *label)
{
    uint8_t a = selected ? ATTR_SEL : ATTR_BG;
    osd_fill_win_row(row, ' ', a);
    osd_puts_clip(row, WIN_INNER_COL, WIN_INNER_COL + 2u, selected ? "> " : "  ", a);
    osd_puts_clip(row, WIN_INNER_COL + 2u, WIN_COL + WIN_W - 1u, label, a);
}

static void osd_clear_frame(void)
{
    /* Clear area outside floating 70x21 window to transparent */
    for (uint32_t r = 0u; r < OSD_ROWS; ++r) {
        if (r < WIN_ROW || r >= WIN_ROW + WIN_H) {
            for (uint32_t c = 0u; c < OSD_COLS; ++c)
                NMB_OSD_CELL(r * OSD_COLS + c) = 0x0020u;
        } else {
            for (uint32_t c = 0u; c < WIN_COL; ++c)
                NMB_OSD_CELL(r * OSD_COLS + c) = 0x0020u;
            for (uint32_t c = WIN_COL + WIN_W; c < OSD_COLS; ++c)
                NMB_OSD_CELL(r * OSD_COLS + c) = 0x0020u;
        }
    }
    for (uint32_t r = WIN_ROW; r < WIN_ROW + WIN_H; ++r)
        osd_fill_win_row(r, ' ', ATTR_BG);
    osd_fill_win_row(ROW_HDR, ' ', ATTR_HDR);
    osd_fill_win_row(ROW_SUB, ' ', ATTR_SUB);
    osd_fill_win_row(ROW_DIV1, '-', ATTR_DIM);
    osd_fill_win_row(ROW_DIV2, '-', ATTR_DIM);
    osd_fill_win_row(ROW_MSG, ' ', ATTR_HI);
    osd_fill_win_row(ROW_FTR, ' ', ATTR_FTR);
}

static void osd_draw_chrome(const char *title, const char *sub, const char *ftr)
{
    osd_clear_frame();
    osd_puts_clip(ROW_HDR, WIN_INNER_COL, WIN_COL + WIN_W - 1u, title, ATTR_HDR);
    if (sub)
        osd_puts_clip(ROW_SUB, WIN_INNER_COL, WIN_COL + WIN_W - 1u, sub, ATTR_SUB);
    if (g_pn.status_msg[0])
        osd_puts_clip(ROW_MSG, WIN_INNER_COL, WIN_COL + WIN_W - 1u, g_pn.status_msg, ATTR_HI);
    if (ftr)
        osd_puts_clip(ROW_FTR, WIN_INNER_COL, WIN_COL + WIN_W - 1u, ftr, ATTR_FTR);
}

void uart_put_ip(const uint8_t ip[4])
{
    for (int i = 0; i < 4; ++i) {
        uint8_t v = ip[i];
        if (v >= 100u) {
            uart_putc((char)('0' + (v / 100u)));
            v = (uint8_t)(v % 100u);
            uart_putc((char)('0' + (v / 10u)));
            v = (uint8_t)(v % 10u);
        } else if (v >= 10u) {
            uart_putc((char)('0' + (v / 10u)));
            v = (uint8_t)(v % 10u);
        }
        uart_putc((char)('0' + v));
        if (i < 3)
            uart_putc('.');
    }
}

/* ------------------------------------------------------------------------- */
/* RTC helpers                                                                */
/* ------------------------------------------------------------------------- */
static void rtc_load_from_hw(void)
{
    uint32_t tm = NMB_RTC_TIME;
    uint32_t dt = NMB_RTC_DATE;
    g_rtc_hh = bcd_to_bin((uint8_t)(tm & 0xFFu));
    g_rtc_mi = bcd_to_bin((uint8_t)((tm >> 8) & 0xFFu));
    g_rtc_ss = (uint8_t)((tm >> 16) & 0x3Fu);
    g_rtc_da = bcd_to_bin((uint8_t)(dt & 0xFFu));
    g_rtc_mo = bcd_to_bin((uint8_t)((dt >> 8) & 0xFFu));
    uint8_t yb = (uint8_t)((dt >> 16) & 0xFFu);
    g_rtc_yr = (uint16_t)(1900u + yb);
    if (g_rtc_mo < 1u || g_rtc_mo > 12u) g_rtc_mo = 3u;
    if (g_rtc_da < 1u || g_rtc_da > 31u) g_rtc_da = 14u;
    if (g_rtc_hh > 23u) g_rtc_hh = 12u;
    if (g_rtc_mi > 59u) g_rtc_mi = 0u;
    if (g_rtc_ss > 59u) g_rtc_ss = 0u;
}

static void rtc_apply_to_hw(void)
{
    uint8_t yr_off = (g_rtc_yr >= 1900u && g_rtc_yr <= 2155u) ? (uint8_t)(g_rtc_yr - 1900u) : 89u;
    uint32_t tm = ((uint32_t)g_rtc_ss << 16)
                | ((uint32_t)bin_to_bcd(g_rtc_mi) << 8)
                | (uint32_t)bin_to_bcd(g_rtc_hh);
    uint32_t dt = ((uint32_t)bin_to_bcd(g_rtc_mo) << 24)
                | ((uint32_t)yr_off << 16)
                | ((uint32_t)bin_to_bcd(g_rtc_mo) << 8)
                | (uint32_t)bin_to_bcd(g_rtc_da);
    NMB_RTC_TIME = tm;
    NMB_RTC_DATE = dt;
    osd_set_msg("RTC updated.");
}

/* ------------------------------------------------------------------------- */
/* Hierarchical SD / USB browser                                              */
/* ------------------------------------------------------------------------- */
static void browse_refresh(void)
{
    g_dir_count = 0u;
    g_browse_ok = 0u;
    if (fat_mount(&g_browse_vol, g_browse_dev) != 0) {
        osd_set_msg(g_browse_dev == FAT_DEV_SD ? "No FAT SD card ready." : "No FAT USB drive ready.");
        return;
    }
    uint32_t cur_clus = g_dir_stack[g_dir_depth];
    int n = fat_list_dir(&g_browse_vol, cur_clus, g_dir_ents, BROWSE_MAX_ENTRIES);
    if (n < 0) {
        osd_set_msg("Directory read failed.");
        return;
    }
    g_dir_count = (uint16_t)n;
    g_browse_ok = 1u;
}

static void browse_open(uint8_t target)
{
    g_browse_tgt = target;
    if (g_browse_dev == FAT_DEV_SD && !g_pn.sd_ok && g_pn.usb_msc_ok)
        g_browse_dev = FAT_DEV_USB;
    else if (g_browse_dev == FAT_DEV_USB && !g_pn.usb_msc_ok && g_pn.sd_ok)
        g_browse_dev = FAT_DEV_SD;
    g_dir_depth = 0u;
    g_dir_stack[0] = 0u;
    g_dir_names[0][0] = '/';
    g_dir_names[0][1] = '\0';
    g_osd_cursor = 0u;
    g_osd_scroll = 0u;
    g_osd_page = OSD_PAGE_BROWSE;
    osd_set_msg("");
    browse_refresh();
}

static uint16_t browse_total_items(void)
{
    /* Item 0: Source toggle, Item 1: Rescan, Item 2 (if depth>0): [..], then entries */
    return (uint16_t)(2u + (g_dir_depth > 0u ? 1u : 0u) + g_dir_count);
}

static void browse_mount_entry(const fat_dirent_t *ent)
{
    uint32_t dst_max = (g_browse_tgt == BROWSE_TGT_SASI) ? RAMDISK_BYTES
                     : (g_browse_tgt == BROWSE_TGT_BIOS) ? 65536u
                     : (FLOPPY_RAW_SIZE + 64u);
    uint32_t dst_addr = (g_browse_tgt == BROWSE_TGT_SASI) ? DDR2_RAMDISK : DDR2_STAGING;

    if (ent->size == 0u || ent->size > dst_max) {
        osd_set_msg("File size invalid for target slot.");
        return;
    }

    if (g_browse_tgt == BROWSE_TGT_VIEW) {
        /* Quick smart-mount from Storage Browser */
        if (str_has_ext_ci(ent->name, ".ROM") && ent->size == 65536u)
            g_browse_tgt = BROWSE_TGT_BIOS;
        else if (ent->size > (FLOPPY_RAW_SIZE + 64u) && ent->size <= RAMDISK_BYTES)
            g_browse_tgt = BROWSE_TGT_SASI;
        else if (str_has_ext_ci(ent->name, ".IMG") || str_has_ext_ci(ent->name, ".RAW") ||
                 str_has_ext_ci(ent->name, ".DSK"))
            g_browse_tgt = BROWSE_TGT_DRVA;
        else {
            osd_set_msg("Select .IMG/.RAW/.DSK or 64K .ROM.");
            return;
        }
        dst_max  = (g_browse_tgt == BROWSE_TGT_SASI) ? RAMDISK_BYTES
                 : (g_browse_tgt == BROWSE_TGT_BIOS) ? 65536u
                 : (FLOPPY_RAW_SIZE + 64u);
        dst_addr = (g_browse_tgt == BROWSE_TGT_SASI) ? DDR2_RAMDISK : DDR2_STAGING;
    }

    osd_set_msg("Loading file...");
    kvm_osd_redraw();

    if (fat_read_file_to_addr(&g_browse_vol, ent->first_clus, ent->size, dst_addr, dst_max) != 0) {
        osd_set_msg("Read error while loading file.");
        return;
    }

    if (g_browse_tgt == BROWSE_TGT_DRVA || g_browse_tgt == BROWSE_TGT_DRVB) {
        uint8_t drv = (g_browse_tgt == BROWSE_TGT_DRVA) ? 0u : 1u;
        blk_mount_floppy_from_buf(drv, (const uint8_t *)(uintptr_t)DDR2_STAGING, ent->size, ent->name);
        g_pn.drv_src[drv] = (g_browse_dev == FAT_DEV_USB) ? 2u : 1u;
        char msg[48];
        uint32_t p = app_str(msg, 0u, sizeof(msg), drv == 0u ? "Mounted A: " : "Mounted B: ");
        (void)app_str(msg, p, sizeof(msg), ent->name);
        osd_set_msg(msg);
        g_osd_page = OSD_PAGE_DISKS;
        g_osd_cursor = (drv == 0u) ? 0u : 4u;
        g_osd_scroll = 0u;
    } else if (g_browse_tgt == BROWSE_TGT_SASI) {
        blk_mount_sasi_from_ddr2(ent->size);
        g_pn.sasi_src = (g_browse_dev == FAT_DEV_USB) ? 2u : 1u;
        uint32_t k = 0u;
        while (ent->name[k] && k < 23u) { g_pn.sasi_name[k] = ent->name[k]; ++k; }
        g_pn.sasi_name[k] = '\0';
        char msg[48];
        uint32_t p = app_str(msg, 0u, sizeof(msg), "Mounted SASI: ");
        (void)app_str(msg, p, sizeof(msg), ent->name);
        osd_set_msg(msg);
        g_osd_page = OSD_PAGE_DISKS;
        g_osd_cursor = 8u;
        g_osd_scroll = 0u;
    } else if (g_browse_tgt == BROWSE_TGT_BIOS) {
        NMB_CTRL |= NMB_CTRL_HOLD_RST;
        for (uint32_t w = 0u; w < 16384u; ++w)
            REG32(NMB_BIOS_DDR + (w << 2)) = REG32(DDR2_STAGING + (w << 2));
        nmb_reset_pulse();
        osd_set_msg("Loaded BIOS ROM and reset Nimbus.");
        g_osd_page = OSD_PAGE_DISKS;
        g_osd_cursor = 10u;
        g_osd_scroll = 0u;
    }
}

/* ------------------------------------------------------------------------- */
/* Page renderers                                                             */
/* ------------------------------------------------------------------------- */
static void render_page_main(void)
{
    char sub[72];
    uint32_t p = 0u;
    const char *bn = g_pn.bios_names[g_pn.bios_slot][0] ? g_pn.bios_names[g_pn.bios_slot] : "v1.32f";
    p = app_str(sub, p, sizeof(sub), bn);
    p = app_str(sub, p, sizeof(sub), g_pn.pace_8mhz ? "  8MHZ  VOL:" : "  TURBO VOL:");
    if (g_pn.audio_mute) {
        p = app_str(sub, p, sizeof(sub), "MUTE");
    } else {
        char nb[12];
        uint32_t n = fmt_u32(nb, vol_percent());
        nb[n] = '\0';
        p = app_str(sub, p, sizeof(sub), nb);
        p = app_str(sub, p, sizeof(sub), " PCT");
    }
    p = app_str(sub, p, sizeof(sub), "  IP:");
    if (g_pn.ip[0]) {
        for (int i = 0; i < 4; ++i) {
            char nb[6];
            uint32_t n = fmt_u32(nb, g_pn.ip[i]);
            nb[n] = '\0';
            p = app_str(sub, p, sizeof(sub), nb);
            if (i < 3) p = app_str(sub, p, sizeof(sub), ".");
        }
    } else {
        p = app_str(sub, p, sizeof(sub), "WAIT");
    }

    osd_draw_chrome("NimbusPrime PC-186 System Menu (640x512 HDMI)",
                    sub,
                    "UP/DN:Move  ENTER:Open  F12/ESC:Close  SHIFT+F10/11/12:Audio");

    static const char *const k_items[9] = {
        "Floppy and SASI Disk Drives (Mount/Eject/Blank)",
        "Audio Volume and Output Mute (PT8211 + Amp)",
        "System Settings (BIOS, Speed, RAM, 8087, Util)",
        "RTC Clock and ER59256 NVRAM Editor",
        "CPU Status and DDR3 Memory Hex Monitor",
        "Storage Browser (MicroSD / USB MSC)",
        "Network and Hardware Information",
        "Save Config and NVRAM to Flash (PNCF v2)",
        "Reset RM Nimbus PC-186 CPU"
    };
    for (uint32_t i = 0u; i < 9u; ++i)
        osd_draw_item(ROW_BODY + 1u + i, (g_osd_cursor == i), k_items[i]);

    char line[72];
    p = app_str(line, 0u, sizeof(line), "A:");
    p = app_str(line, p, sizeof(line), g_pn.drv_present[0] ? (g_pn.drv_a_name[0] ? g_pn.drv_a_name : "MOUNTED") : "EMPTY");
    p = app_str(line, p, sizeof(line), "   B:");
    p = app_str(line, p, sizeof(line), g_pn.drv_present[1] ? (g_pn.drv_b_name[0] ? g_pn.drv_b_name : "MOUNTED") : "EMPTY");
    osd_puts_clip(ROW_BODY + 12u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, line, ATTR_DIM);
}

static void render_page_disks(void)
{
    osd_draw_chrome("Floppy and SASI Disk Drives",
                    "Mount from MicroSD / USB MSC, Eject, Write-Protect, or Blank",
                    "UP/DN:Move  ENTER:Select  ESC:Back");

    char lines[11][68];
    uint32_t p;

    p = app_str(lines[0], 0u, 68u, "Drive A Mount : ");
    p = app_str(lines[0], p, 68u, g_pn.drv_present[0] ? (g_pn.drv_a_name[0] ? g_pn.drv_a_name : "MOUNTED") : "EMPTY");
    if (g_pn.drv_present[0] && g_pn.drv_wp[0]) (void)app_str(lines[0], p, 68u, " [WP]");

    (void)app_str(lines[1], 0u, 68u, "Drive A Eject");
    p = app_str(lines[2], 0u, 68u, "Drive A Write-Protect : ");
    (void)app_str(lines[2], p, 68u, g_pn.drv_wp[0] ? "ON" : "OFF");
    (void)app_str(lines[3], 0u, 68u, "Drive A Create Blank 720K FAT12");

    p = app_str(lines[4], 0u, 68u, "Drive B Mount : ");
    p = app_str(lines[4], p, 68u, g_pn.drv_present[1] ? (g_pn.drv_b_name[0] ? g_pn.drv_b_name : "MOUNTED") : "EMPTY");
    if (g_pn.drv_present[1] && g_pn.drv_wp[1]) (void)app_str(lines[4], p, 68u, " [WP]");

    (void)app_str(lines[5], 0u, 68u, "Drive B Eject");
    p = app_str(lines[6], 0u, 68u, "Drive B Write-Protect : ");
    (void)app_str(lines[6], p, 68u, g_pn.drv_wp[1] ? "ON" : "OFF");
    (void)app_str(lines[7], 0u, 68u, "Drive B Create Blank 720K FAT12");

    p = app_str(lines[8], 0u, 68u, "SASI HD Mount .IMG : ");
    (void)app_str(lines[8], p, 68u, g_pn.sasi_name[0] ? g_pn.sasi_name : (g_pn.ramdisk_mode ? "RAMDISK 1x64M" : "RAMDISK 2x32M"));

    p = app_str(lines[9], 0u, 68u, "SASI HD Reformat RAMDisk : ");
    (void)app_str(lines[9], p, 68u, g_pn.ramdisk_mode ? "1x64M" : "2x32M");

    (void)app_str(lines[10], 0u, 68u, "Load Custom 64K BIOS.ROM...");

    for (uint32_t i = 0u; i < 11u; ++i)
        osd_draw_item(ROW_BODY + 1u + i, (g_osd_cursor == i), lines[i]);
}

static void render_page_browse(void)
{
    char title[72], sub[72];
    uint32_t p = app_str(title, 0u, sizeof(title), "Browse ");
    p = app_str(title, p, sizeof(title), g_browse_dev == FAT_DEV_SD ? "MicroSD" : "USB MSC");
    p = app_str(title, p, sizeof(title), " -> ");
    (void)app_str(title, p, sizeof(title),
                  g_browse_tgt == BROWSE_TGT_DRVA ? "Drive A:" :
                  g_browse_tgt == BROWSE_TGT_DRVB ? "Drive B:" :
                  g_browse_tgt == BROWSE_TGT_SASI ? "SASI HD" :
                  g_browse_tgt == BROWSE_TGT_BIOS ? "BIOS.ROM" : "Auto-Mount");

    p = app_str(sub, 0u, sizeof(sub), "PATH: ");
    for (uint8_t d = 0u; d <= g_dir_depth; ++d) {
        if (d > 1u) p = app_str(sub, p, sizeof(sub), "/");
        p = app_str(sub, p, sizeof(sub), g_dir_names[d]);
    }
    if (g_browse_ok) {
        p = app_str(sub, p, sizeof(sub), g_browse_vol.is_fat32 ? "  [FAT32]" : "  [FAT16]");
    }

    osd_draw_chrome(title, sub, "UP/DN:Move  ENTER:Open/Mount  TAB:SD/USB  ESC:Back");

    uint16_t tot = browse_total_items();
    if (g_osd_cursor < g_osd_scroll)
        g_osd_scroll = g_osd_cursor;
    if (g_osd_cursor >= g_osd_scroll + BODY_ROWS)
        g_osd_scroll = (uint8_t)(g_osd_cursor - BODY_ROWS + 1u);

    for (uint32_t r = 0u; r < BODY_ROWS; ++r) {
        uint16_t idx = (uint16_t)(g_osd_scroll + r);
        if (idx >= tot)
            break;
        char row[68];
        if (idx == 0u) {
            uint32_t q = app_str(row, 0u, sizeof(row), "[Switch Source] Currently: ");
            (void)app_str(row, q, sizeof(row), g_browse_dev == FAT_DEV_SD ? "MicroSD" : "USB MSC");
        } else if (idx == 1u) {
            (void)app_str(row, 0u, sizeof(row), "[Rescan Media]");
        } else if (g_dir_depth > 0u && idx == 2u) {
            (void)app_str(row, 0u, sizeof(row), "[..] Parent Directory");
        } else {
            uint16_t ei = (uint16_t)(idx - 2u - (g_dir_depth > 0u ? 1u : 0u));
            const fat_dirent_t *ent = &g_dir_ents[ei];
            if (ent->attr & 0x10u) {
                uint32_t q = app_str(row, 0u, sizeof(row), "[DIR] ");
                (void)app_str(row, q, sizeof(row), ent->name);
            } else {
                uint32_t q = app_str(row, 0u, sizeof(row), "      ");
                q = app_str(row, q, sizeof(row), ent->name);
                while (q < 26u) row[q++] = ' ';
                row[q] = '\0';
                (void)app_size(row, q, sizeof(row), ent->size);
            }
        }
        osd_draw_item(ROW_BODY + r, (g_osd_cursor == idx), row);
    }
    if (!g_browse_ok) {
        osd_puts_clip(ROW_BODY + 4u, WIN_INNER_COL, WIN_COL + WIN_W - 1u,
                      "No FAT16/FAT32 volume detected on selected device.", ATTR_WARN);
    }
}

static void render_page_audio(void)
{
    osd_draw_chrome("Audio Volume and Output Mute (PT8211 + LPA4809)",
                    "Hardware PCM scaling (16 steps) + Amp PA_EN gate",
                    "LT/RT:Adjust  ENTER:Toggle  ESC:Back");

    char bar[68];
    uint32_t p = app_str(bar, 0u, sizeof(bar), "Master Volume : [");
    uint32_t gain = g_pn.audio_mute ? 0u : (16u - (uint32_t)(g_pn.audio_atten & 0x0Fu));
    for (uint32_t i = 0u; i < 16u; ++i)
        bar[p++] = (i < gain) ? '=' : '-';
    bar[p] = '\0';
    p = app_str(bar, p, sizeof(bar), "] ");
    char nb[12];
    uint32_t n = fmt_u32(nb, vol_percent());
    nb[n] = '\0';
    p = app_str(bar, p, sizeof(bar), nb);
    (void)app_str(bar, p, sizeof(bar), " PCT");

    osd_draw_item(ROW_BODY + 2u, (g_osd_cursor == 0u), bar);
    osd_draw_item(ROW_BODY + 4u, (g_osd_cursor == 1u),
                  g_pn.audio_mute ? "Audio Mute (DAC + PA_EN) : ON  [MUTED]"
                                  : "Audio Mute (DAC + PA_EN) : OFF [ACTIVE]");
    osd_draw_item(ROW_BODY + 6u, (g_osd_cursor == 2u),
                  "Save Audio Settings to Flash (PNCF v2)");

    char step[68];
    p = app_str(step, 0u, sizeof(step), "Attenuation step: ");
    n = fmt_u32(nb, g_pn.audio_atten);
    nb[n] = '\0';
    p = app_str(step, p, sizeof(step), nb);
    (void)app_str(step, p, sizeof(step), " / 15  (0 = 100 PCT, 15 = MIN)");
    osd_puts_clip(ROW_BODY + 9u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, step, ATTR_DIM);
    osd_puts_clip(ROW_BODY + 11u, WIN_INNER_COL, WIN_COL + WIN_W - 1u,
                  "Global hotkeys: SHIFT+F10 Mute, SHIFT+F11 Vol-, SHIFT+F12 Vol+", ATTR_DIM);
}

static void render_page_settings(void)
{
    osd_draw_chrome("System Settings and BIOS",
                    "Changes apply immediately; Save to persist in PNCF v2",
                    "UP/DN:Move  LT/RT/ENTER:Change  ESC:Back");

    char lines[7][68];
    uint32_t p;

    p = app_str(lines[0], 0u, 68u, "BIOS Slot        : ");
    (void)app_str(lines[0], p, 68u,
                  g_pn.bios_names[g_pn.bios_slot][0] ? g_pn.bios_names[g_pn.bios_slot] : "v1.32f");

    p = app_str(lines[1], 0u, 68u, "CPU Clock Speed  : ");
    (void)app_str(lines[1], p, 68u, g_pn.pace_8mhz ? "8.000 MHz (Stock)" : "Turbo (Max)");

    p = app_str(lines[2], 0u, 68u, "Main RAM Size    : ");
    (void)app_str(lines[2], p, 68u, g_pn.ram_1536k ? "1536 KB" : "1024 KB");

    p = app_str(lines[3], 0u, 68u, "SASI RAMDisk     : ");
    (void)app_str(lines[3], p, 68u, g_pn.ramdisk_mode ? "1 x 64 MB (LUN 0)" : "2 x 32 MB (LUN 0/1)");

    p = app_str(lines[4], 0u, 68u, "Intel 8087 FPU   : ");
    (void)app_str(lines[4], p, 68u, g_pn.fpu_en ? "ON" : "OFF");

    p = app_str(lines[5], 0u, 68u, "IBM Util PN20162 : ");
    (void)app_str(lines[5], p, 68u, g_pn.util_en ? "ON" : "OFF");

    (void)app_str(lines[6], 0u, 68u, "Save Settings and NVRAM to Flash (PNCF v2)");

    for (uint32_t i = 0u; i < 7u; ++i)
        osd_draw_item(ROW_BODY + 1u + i, (g_osd_cursor == i), lines[i]);
}

static void render_page_rtc_nvram(void)
{
    osd_draw_chrome("RTC Clock (PCF8573) and ER59256 NVRAM",
                    "Edit fields with LT/RT; Apply writes Utility Board RTC",
                    "UP/DN:Move  LT/RT:Adjust  ENTER:Apply/Run  ESC:Back");

    char lines[9][68];
    char nb[12];
    uint32_t n, p;

    n = fmt_u32(nb, g_rtc_yr); nb[n] = '\0';
    p = app_str(lines[0], 0u, 68u, "Year   : "); (void)app_str(lines[0], p, 68u, nb);

    (void)fmt_u2(nb, g_rtc_mo); nb[2] = '\0';
    p = app_str(lines[1], 0u, 68u, "Month  : "); (void)app_str(lines[1], p, 68u, nb);

    (void)fmt_u2(nb, g_rtc_da); nb[2] = '\0';
    p = app_str(lines[2], 0u, 68u, "Day    : "); (void)app_str(lines[2], p, 68u, nb);

    (void)fmt_u2(nb, g_rtc_hh); nb[2] = '\0';
    p = app_str(lines[3], 0u, 68u, "Hour   : "); (void)app_str(lines[3], p, 68u, nb);

    (void)fmt_u2(nb, g_rtc_mi); nb[2] = '\0';
    p = app_str(lines[4], 0u, 68u, "Minute : "); (void)app_str(lines[4], p, 68u, nb);

    (void)fmt_u2(nb, g_rtc_ss); nb[2] = '\0';
    p = app_str(lines[5], 0u, 68u, "Second : "); (void)app_str(lines[5], p, 68u, nb);

    (void)app_str(lines[6], 0u, 68u, "Apply Date/Time to PCF8573 RTC");
    (void)app_str(lines[7], 0u, 68u, "Reset ER59256 NVRAM to Defaults");
    (void)app_str(lines[8], 0u, 68u, "Save NVRAM and Config to Flash");

    for (uint32_t i = 0u; i < 9u; ++i)
        osd_draw_item(ROW_BODY + i, (g_osd_cursor == i), lines[i]);

    osd_puts_clip(ROW_BODY + 10u, WIN_INNER_COL, WIN_COL + WIN_W - 1u,
                  "ER59256 NVRAM Words (00-0F):", ATTR_DIM);
    for (uint32_t row = 0u; row < 2u; ++row) {
        char nv[68];
        p = app_str(nv, 0u, sizeof(nv), row == 0u ? "00: " : "08: ");
        for (uint32_t i = 0u; i < 8u; ++i) {
            uint16_t w = (uint16_t)(NMB_NVRAM(row * 8u + i) & 0xFFFFu);
            p = app_hex(nv, p, sizeof(nv), w, 4u);
            if (i < 7u) p = app_str(nv, p, sizeof(nv), " ");
        }
        osd_puts_clip(ROW_BODY + 11u + row, WIN_INNER_COL, WIN_COL + WIN_W - 1u, nv, ATTR_OK);
    }
}

static const uint32_t k_mon_presets[5] = {
    0x000000u, /* IVT */
    0x000400u, /* BIOS Data */
    0x010000u, /* DOS / User */
    0x080000u, /* HiRAM */
    0x180000u  /* BIOS ROM */
};

static void render_page_cpu_mon(void)
{
    osd_draw_chrome("CPU Status and DDR3 Memory Monitor (5 Hz)",
                    "Direct view of 1.5 MB Nimbus RAM + 64 KB BIOS ROM",
                    "UP/DN:128B  PGUP/PGDN:4K  LT/RT:Preset  ESC:Back");

    uint32_t csip = NMB_DBG_CSIP;
    uint32_t sys  = NMB_DBG_SYS;
    uint32_t st   = NMB_STAT;
    char l[72], nb[12];
    uint32_t p, n;

    p = app_str(l, 0u, sizeof(l), "CS:IP ");
    p = app_hex(l, p, sizeof(l), csip >> 16, 4u);
    p = app_str(l, p, sizeof(l), ":");
    p = app_hex(l, p, sizeof(l), csip & 0xFFFFu, 4u);
    p = app_str(l, p, sizeof(l), (st & NMB_STAT_HALT) ? "  HALT:YES  " : "  HALT:NO   ");
    p = app_str(l, p, sizeof(l), "MCU80:");
    p = app_hex(l, p, sizeof(l), sys & 0xFFu, 2u);
    p = app_str(l, p, sizeof(l), "  IRQ92:");
    p = app_hex(l, p, sizeof(l), (sys >> 8) & 0xFFu, 2u);
    osd_puts_clip(ROW_BODY + 0u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_HI);

    p = app_str(l, 0u, sizeof(l), "FDC:");
    n = fmt_u32(nb, g_pn.fdc_ops); nb[n] = '\0'; p = app_str(l, p, sizeof(l), nb);
    p = app_str(l, p, sizeof(l), "  SASI:");
    n = fmt_u32(nb, g_pn.sasi_ops); nb[n] = '\0'; p = app_str(l, p, sizeof(l), nb);
    p = app_str(l, p, sizeof(l), "  FPU:");
    n = fmt_u32(nb, g_pn.fpu_ops); nb[n] = '\0'; p = app_str(l, p, sizeof(l), nb);
    p = app_str(l, p, sizeof(l), "  UMCS:");
    p = app_hex(l, p, sizeof(l), (sys >> 16) & 0x3FFu, 3u);
    osd_puts_clip(ROW_BODY + 1u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_OK);

    p = app_str(l, 0u, sizeof(l), "ADDR ");
    p = app_hex(l, p, sizeof(l), g_mon_addr, 6u);
    p = app_str(l, p, sizeof(l), g_mon_addr >= 0x180000u ? " [BIOS ROM]" : " [NIMBUS RAM]");
    osd_puts_clip(ROW_BODY + 3u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_DIM);

    /* 10 rows x 16 bytes = 160 bytes */
    for (uint32_t r = 0u; r < 10u; ++r) {
        uint32_t off = g_mon_addr + r * 16u;
        if (off >= 0x190000u)
            break;
        char row[72];
        char asc[17];
        p = app_hex(row, 0u, sizeof(row), off, 5u);
        p = app_str(row, p, sizeof(row), ": ");
        for (uint32_t w = 0u; w < 4u; ++w) {
            uint32_t v = REG32(DDR2_NIMBUS_RAM + off + (w << 2));
            for (uint32_t b = 0u; b < 4u; ++b) {
                uint8_t ch = (uint8_t)((v >> (b * 8u)) & 0xFFu);
                p = app_hex(row, p, sizeof(row), ch, 2u);
                asc[w * 4u + b] = (ch >= 0x20u && ch <= 0x7Eu) ? (char)ch : '.';
            }
            p = app_str(row, p, sizeof(row), " ");
        }
        asc[16] = '\0';
        p = app_str(row, p, sizeof(row), " ");
        (void)app_str(row, p, sizeof(row), asc);
        osd_puts_clip(ROW_BODY + 4u + r, WIN_INNER_COL, WIN_COL + WIN_W - 1u, row, ATTR_BG);
    }
}

static void render_page_net_info(void)
{
    osd_draw_chrome("Network and Hardware Information",
                    "Tang Primer 20K Dock (GW2A-LV18PG256C8/I7)",
                    "ESC/ENTER:Back");

    char l[72], nb[12];
    uint32_t p, n;

    osd_puts_clip(ROW_BODY + 1u, WIN_INNER_COL, WIN_COL + WIN_W - 1u,
                  "Video  : 640x512 at 60 Hz HDMI (640x500 active)", ATTR_HI);

    p = app_str(l, 0u, sizeof(l), "MAC    : ");
    for (int i = 0; i < 6; ++i) {
        p = app_hex(l, p, sizeof(l), g_pn.mac[i], 2u);
        if (i < 5) p = app_str(l, p, sizeof(l), ":");
    }
    osd_puts_clip(ROW_BODY + 3u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_BG);

    p = app_str(l, 0u, sizeof(l), "IP     : ");
    if (!g_pn.eth_link) {
        (void)app_str(l, p, sizeof(l), "Link Wait...");
    } else if (g_pn.ip[0] == 0u) {
        (void)app_str(l, p, sizeof(l), "DHCP Negotiating...");
    } else {
        for (int i = 0; i < 4; ++i) {
            n = fmt_u32(nb, g_pn.ip[i]); nb[n] = '\0';
            p = app_str(l, p, sizeof(l), nb);
            if (i < 3) p = app_str(l, p, sizeof(l), ".");
        }
    }
    osd_puts_clip(ROW_BODY + 4u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_OK);

    osd_puts_clip(ROW_BODY + 5u, WIN_INNER_COL, WIN_COL + WIN_W - 1u,
                  "Svcs   : HTTP:80   TFTP:69   SIO-B UDP:6186", ATTR_BG);

    p = app_str(l, 0u, sizeof(l), "USB    : ");
    if (!g_pn.usb_ready) {
        (void)app_str(l, p, sizeof(l), "No Device Attached");
    } else {
        p = app_str(l, p, sizeof(l), g_pn.usb_is_hub ? "HS Hub" : "Direct HID/MSC");
        if (g_pn.usb_kbd_ok) p = app_str(l, p, sizeof(l), " + KBD");
        if (g_pn.usb_mouse_ok) p = app_str(l, p, sizeof(l), " + MOUSE");
        if (g_pn.usb_msc_ok) (void)app_str(l, p, sizeof(l), " + MSC");
    }
    osd_puts_clip(ROW_BODY + 7u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_HI);

    p = app_str(l, 0u, sizeof(l), "SD Card: ");
    (void)app_str(l, p, sizeof(l), g_pn.sd_ok ? "Ready (SPI 12.5 MHz)" : "Not Detected");
    osd_puts_clip(ROW_BODY + 8u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_BG);

    p = app_str(l, 0u, sizeof(l), "Sys ID : 0x");
    (void)app_hex(l, p, sizeof(l), SYS_ID, 8u);
    osd_puts_clip(ROW_BODY + 10u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_DIM);
}

void kvm_osd_init(void)
{
    for (uint32_t c = 0u; c < OSD_COLS * OSD_ROWS; ++c)
        NMB_OSD_CELL(c) = 0x0020u;
}

void kvm_osd_redraw(void)
{
    if (!g_pn.osd_visible)
        return;
    switch (g_osd_page) {
        case OSD_PAGE_MAIN:      render_page_main();      break;
        case OSD_PAGE_DISKS:     render_page_disks();     break;
        case OSD_PAGE_BROWSE:    render_page_browse();    break;
        case OSD_PAGE_AUDIO:     render_page_audio();     break;
        case OSD_PAGE_SETTINGS:  render_page_settings();  break;
        case OSD_PAGE_RTC_NVRAM: render_page_rtc_nvram(); break;
        case OSD_PAGE_CPU_MON:   render_page_cpu_mon();   break;
        case OSD_PAGE_NET_INFO:  render_page_net_info();  break;
        default:                 g_osd_page = OSD_PAGE_MAIN; render_page_main(); break;
    }
}

/* ------------------------------------------------------------------------- */
/* Menu Navigation & Input Handling                                           */
/* ------------------------------------------------------------------------- */
static void audio_step(int8_t delta_atten)
{
    int v = (int)g_pn.audio_atten + (int)delta_atten;
    if (v < 0) v = 0;
    if (v > 15) v = 15;
    g_pn.audio_atten = (uint8_t)v;
    g_pn.audio_mute = 0u;
    nmb_apply_ctrl();
    uart_puts("[AUD] atten=");
    uart_puthex(g_pn.audio_atten);
    uart_puts("\n");
}

static void audio_toggle_mute(void)
{
    g_pn.audio_mute ^= 1u;
    nmb_apply_ctrl();
    uart_puts(g_pn.audio_mute ? "[AUD] Mute ON\n" : "[AUD] Mute OFF\n");
}

static void osd_go_back(void)
{
    osd_set_msg("");
    if (g_osd_page == OSD_PAGE_MAIN) {
        g_pn.osd_visible = 0u;
        nmb_apply_ctrl();
        uart_puts("[OSD] OFF\n");
    } else if (g_osd_page == OSD_PAGE_BROWSE && g_browse_tgt != BROWSE_TGT_VIEW) {
        g_osd_page = OSD_PAGE_DISKS;
        g_osd_cursor = 0u;
        g_osd_scroll = 0u;
    } else {
        g_osd_page = OSD_PAGE_MAIN;
        g_osd_cursor = 0u;
        g_osd_scroll = 0u;
    }
}

static uint8_t page_item_count(void)
{
    switch (g_osd_page) {
        case OSD_PAGE_MAIN:      return 9u;
        case OSD_PAGE_DISKS:     return 11u;
        case OSD_PAGE_BROWSE:    return (uint8_t)browse_total_items();
        case OSD_PAGE_AUDIO:     return 3u;
        case OSD_PAGE_SETTINGS:  return 7u;
        case OSD_PAGE_RTC_NVRAM: return 9u;
        default:                 return 1u;
    }
}

static void osd_handle_lr(int8_t dir)
{
    if (g_osd_page == OSD_PAGE_AUDIO) {
        if (g_osd_cursor == 0u) {
            audio_step((int8_t)(-dir)); /* RIGHT = louder (lower atten) */
            osd_set_msg("Volume adjusted.");
        } else if (g_osd_cursor == 1u) {
            audio_toggle_mute();
            osd_set_msg(g_pn.audio_mute ? "Audio muted." : "Audio unmuted.");
        }
    } else if (g_osd_page == OSD_PAGE_SETTINGS) {
        if (g_osd_cursor == 0u && g_pn.bios_count > 1u) {
            int s = ((int)g_pn.bios_slot + dir + g_pn.bios_count) % g_pn.bios_count;
            if (spi_load_bios_slot((uint8_t)s) == 0) {
                nmb_reset_pulse();
                osd_set_msg("Switched BIOS and reset Nimbus.");
            }
        } else if (g_osd_cursor == 1u) {
            g_pn.pace_8mhz ^= 1u; nmb_apply_ctrl();
            osd_set_msg(g_pn.pace_8mhz ? "CPU set to 8 MHz." : "CPU set to Turbo.");
        } else if (g_osd_cursor == 2u) {
            g_pn.ram_1536k ^= 1u; nmb_apply_ctrl();
            osd_set_msg(g_pn.ram_1536k ? "RAM set to 1536 KB." : "RAM set to 1024 KB.");
        } else if (g_osd_cursor == 3u) {
            blk_ramdisk_set_mode(g_pn.ramdisk_mode ^ 1u);
            g_pn.sasi_name[0] = '\0';
            osd_set_msg(g_pn.ramdisk_mode ? "RAMDisk reformatted 1x64M." : "RAMDisk reformatted 2x32M.");
        } else if (g_osd_cursor == 4u) {
            g_pn.fpu_en ^= 1u; nmb_apply_ctrl();
            osd_set_msg(g_pn.fpu_en ? "8087 FPU enabled." : "8087 FPU disabled.");
        } else if (g_osd_cursor == 5u) {
            g_pn.util_en ^= 1u; nmb_apply_ctrl();
            osd_set_msg(g_pn.util_en ? "IBM Util Board enabled." : "IBM Util Board disabled.");
        }
    } else if (g_osd_page == OSD_PAGE_RTC_NVRAM) {
        if (g_osd_cursor == 0u) {
            int y = (int)g_rtc_yr + dir;
            if (y < 1980) y = 1980;
            if (y > 2099) y = 2099;
            g_rtc_yr = (uint16_t)y;
        } else if (g_osd_cursor == 1u) {
            g_rtc_mo = (uint8_t)(((int)g_rtc_mo - 1 + dir + 12) % 12 + 1);
        } else if (g_osd_cursor == 2u) {
            g_rtc_da = (uint8_t)(((int)g_rtc_da - 1 + dir + 31) % 31 + 1);
        } else if (g_osd_cursor == 3u) {
            g_rtc_hh = (uint8_t)(((int)g_rtc_hh + dir + 24) % 24);
        } else if (g_osd_cursor == 4u) {
            g_rtc_mi = (uint8_t)(((int)g_rtc_mi + dir + 60) % 60);
        } else if (g_osd_cursor == 5u) {
            g_rtc_ss = (uint8_t)(((int)g_rtc_ss + dir + 60) % 60);
        }
    } else if (g_osd_page == OSD_PAGE_CPU_MON) {
        g_mon_preset = (uint8_t)(((int)g_mon_preset + dir + 5) % 5);
        g_mon_addr = k_mon_presets[g_mon_preset];
    }
}

static void osd_handle_enter(void)
{
    osd_set_msg("");
    if (g_osd_page == OSD_PAGE_MAIN) {
        switch (g_osd_cursor) {
            case 0u: g_osd_page = OSD_PAGE_DISKS; g_osd_cursor = 0u; break;
            case 1u: g_osd_page = OSD_PAGE_AUDIO; g_osd_cursor = 0u; break;
            case 2u: g_osd_page = OSD_PAGE_SETTINGS; g_osd_cursor = 0u; break;
            case 3u: rtc_load_from_hw(); g_osd_page = OSD_PAGE_RTC_NVRAM; g_osd_cursor = 0u; break;
            case 4u: g_osd_page = OSD_PAGE_CPU_MON; g_osd_cursor = 0u; g_last_mon_us = SYS_TIME_LO; break;
            case 5u: browse_open(BROWSE_TGT_VIEW); break;
            case 6u: g_osd_page = OSD_PAGE_NET_INFO; g_osd_cursor = 0u; break;
            case 7u: spi_save_nvram_and_cfg(); osd_set_msg("Saved PNCF v2 config and NVRAM."); break;
            case 8u: nmb_reset_pulse(); osd_set_msg("Nimbus PC-186 reset."); break;
            default: break;
        }
    } else if (g_osd_page == OSD_PAGE_DISKS) {
        switch (g_osd_cursor) {
            case 0u: browse_open(BROWSE_TGT_DRVA); break;
            case 1u: blk_eject_floppy(0u); osd_set_msg("Drive A ejected."); break;
            case 2u: g_pn.drv_wp[0] ^= 1u; nmb_apply_ctrl(); osd_set_msg(g_pn.drv_wp[0] ? "Drive A WP ON." : "Drive A WP OFF."); break;
            case 3u: blk_create_blank_floppy(0u); osd_set_msg("Created blank 720K FAT12 on A:."); break;
            case 4u: browse_open(BROWSE_TGT_DRVB); break;
            case 5u: blk_eject_floppy(1u); osd_set_msg("Drive B ejected."); break;
            case 6u: g_pn.drv_wp[1] ^= 1u; nmb_apply_ctrl(); osd_set_msg(g_pn.drv_wp[1] ? "Drive B WP ON." : "Drive B WP OFF."); break;
            case 7u: blk_create_blank_floppy(1u); osd_set_msg("Created blank 720K FAT12 on B:."); break;
            case 8u: browse_open(BROWSE_TGT_SASI); break;
            case 9u:
                blk_ramdisk_set_mode(g_pn.ramdisk_mode ^ 1u);
                g_pn.sasi_name[0] = '\0';
                osd_set_msg(g_pn.ramdisk_mode ? "RAMDisk set 1x64M." : "RAMDisk set 2x32M.");
                break;
            case 10u: browse_open(BROWSE_TGT_BIOS); break;
            default: break;
        }
    } else if (g_osd_page == OSD_PAGE_BROWSE) {
        if (g_osd_cursor == 0u) {
            g_browse_dev = (g_browse_dev == FAT_DEV_SD) ? FAT_DEV_USB : FAT_DEV_SD;
            g_dir_depth = 0u;
            g_dir_stack[0] = 0u;
            g_dir_names[0][0] = '/'; g_dir_names[0][1] = '\0';
            g_osd_cursor = 0u; g_osd_scroll = 0u;
            browse_refresh();
        } else if (g_osd_cursor == 1u) {
            if (g_browse_dev == FAT_DEV_SD)
                sd_card_rescan();
            browse_refresh();
            if (g_browse_ok) osd_set_msg("Rescanned media.");
        } else if (g_dir_depth > 0u && g_osd_cursor == 2u) {
            --g_dir_depth;
            g_osd_cursor = 0u; g_osd_scroll = 0u;
            browse_refresh();
        } else {
            uint16_t ei = (uint16_t)(g_osd_cursor - 2u - (g_dir_depth > 0u ? 1u : 0u));
            if (ei < g_dir_count) {
                const fat_dirent_t *ent = &g_dir_ents[ei];
                if (ent->attr & 0x10u) {
                    if (g_dir_depth + 1u < BROWSE_MAX_DEPTH) {
                        ++g_dir_depth;
                        g_dir_stack[g_dir_depth] = ent->first_clus;
                        for (int k = 0; k < 13; ++k) g_dir_names[g_dir_depth][k] = ent->name[k];
                        g_osd_cursor = 0u; g_osd_scroll = 0u;
                        browse_refresh();
                    }
                } else {
                    browse_mount_entry(ent);
                }
            }
        }
    } else if (g_osd_page == OSD_PAGE_AUDIO) {
        if (g_osd_cursor == 0u || g_osd_cursor == 1u) {
            audio_toggle_mute();
            osd_set_msg(g_pn.audio_mute ? "Audio muted." : "Audio unmuted.");
        } else if (g_osd_cursor == 2u) {
            spi_save_nvram_and_cfg();
            osd_set_msg("Saved audio settings to flash.");
        }
    } else if (g_osd_page == OSD_PAGE_SETTINGS) {
        if (g_osd_cursor == 6u) {
            spi_save_nvram_and_cfg();
            osd_set_msg("Saved PNCF v2 config and NVRAM.");
        } else {
            osd_handle_lr(1);
        }
    } else if (g_osd_page == OSD_PAGE_RTC_NVRAM) {
        if (g_osd_cursor < 6u) {
            osd_handle_lr(1);
        } else if (g_osd_cursor == 6u) {
            rtc_apply_to_hw();
        } else if (g_osd_cursor == 7u) {
            spi_reset_nvram_defaults();
            osd_set_msg("NVRAM reset to defaults.");
        } else if (g_osd_cursor == 8u) {
            spi_save_nvram_and_cfg();
            osd_set_msg("Saved NVRAM to flash.");
        }
    } else if (g_osd_page == OSD_PAGE_NET_INFO) {
        osd_go_back();
    }
}

/* ------------------------------------------------------------------------- */
/* Scancode / HID / UART handling                                             */
/* ------------------------------------------------------------------------- */
static uint8_t ascii_to_xt(uint8_t c, uint8_t *need_shift)
{
    static const uint8_t alpha[26] = {
        0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,
        0x31,0x18,0x19,0x10,0x13,0x1F,0x14,0x16,0x2F,0x11,0x2D,0x15,0x2C
    };
    *need_shift = 0u;
    if (c == '\r' || c == '\n') return 0x1Cu;
    if (c == '\t') return 0x0Fu;
    if (c == 0x1Bu) return 0x01u;
    if (c == ' ')   return 0x39u;
    if (c == 0x08u || c == 0x7Fu) return 0x0Eu;
    if (c >= 'A' && c <= 'Z') { *need_shift = 1u; return alpha[c - 'A']; }
    if (c >= 'a' && c <= 'z') return alpha[c - 'a'];
    if (c >= '1' && c <= '9') return (uint8_t)(0x02u + (c - '1'));
    if (c == '0') return 0x0Bu;
    switch (c) {
        case '.':  return 0x34u;
        case ',':  return 0x33u;
        case '/':  return 0x35u;
        case '\\': return 0x2Bu;
        case '-':  return 0x0Cu;
        case '=':  return 0x0Du;
        case ';':  return 0x27u;
        case '\'': return 0x28u;
        case '[':  return 0x1Au;
        case ']':  return 0x1Bu;
        case '`':  return 0x29u;
        case ':':  *need_shift = 1u; return 0x27u;
        case '*':  *need_shift = 1u; return 0x09u;
        case '?':  *need_shift = 1u; return 0x35u;
        case '+':  *need_shift = 1u; return 0x0Du;
        case '_':  *need_shift = 1u; return 0x0Cu;
        case '"':  *need_shift = 1u; return 0x28u;
        case '<':  *need_shift = 1u; return 0x33u;
        case '>':  *need_shift = 1u; return 0x34u;
        case '!':  *need_shift = 1u; return 0x02u;
        case '@':  *need_shift = 1u; return 0x03u;
        case '#':  *need_shift = 1u; return 0x04u;
        case '$':  *need_shift = 1u; return 0x05u;
        case '%':  *need_shift = 1u; return 0x06u;
        case '^':  *need_shift = 1u; return 0x07u;
        case '&':  *need_shift = 1u; return 0x08u;
        case '(':  *need_shift = 1u; return 0x0Au;
        case ')':  *need_shift = 1u; return 0x0Bu;
        case '{':  *need_shift = 1u; return 0x1Au;
        case '}':  *need_shift = 1u; return 0x1Bu;
        case '|':  *need_shift = 1u; return 0x2Bu;
        case '~':  *need_shift = 1u; return 0x29u;
        default:   return 0u;
    }
}

static void kvm_inject_xt(uint8_t xt, uint8_t need_shift)
{
    if (!xt)
        return;
    if (need_shift)
        NMB_KBD_PUSH = 0x2Au;
    NMB_KBD_PUSH = xt;
    NMB_KBD_PUSH = (uint32_t)(xt | 0x80u);
    if (need_shift)
        NMB_KBD_PUSH = 0xAAu;
}

uint8_t hid_usage_to_xt(uint8_t usage)
{
    static const uint8_t lut_main[58] = {
        0,0,0,0,
        0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,0x31,
        0x18,0x19,0x10,0x13,0x1F,0x14,0x16,0x2F,0x11,0x2D,0x15,0x2C,
        0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,
        0x1C,0x01,0x0E,0x0F,0x39,0x0C,0x0D,0x1A,0x1B,0x2B,
        0x2B,0x27,0x28,0x29,0x33,0x34,0x35,0x3A
    };
    if (usage < 58u)
        return lut_main[usage];
    if (usage >= 0x3Au && usage <= 0x43u)
        return (uint8_t)(0x3Bu + (usage - 0x3Au));
    switch (usage) {
        case 0x49u: return 0x52u;
        case 0x4Au: return 0x47u;
        case 0x4Bu: return 0x49u;
        case 0x4Cu: return 0x53u;
        case 0x4Du: return 0x4Fu;
        case 0x4Eu: return 0x51u;
        case 0x4Fu: return 0x4Du;
        case 0x50u: return 0x4Bu;
        case 0x51u: return 0x50u;
        case 0x52u: return 0x48u;
        case 0x53u: return 0x45u;
        case 0x54u: return 0x35u;
        case 0x55u: return 0x37u;
        case 0x56u: return 0x4Au;
        case 0x57u: return 0x4Eu;
        case 0x58u: return 0x1Cu;
        case 0x59u: return 0x4Fu;
        case 0x5Au: return 0x50u;
        case 0x5Bu: return 0x51u;
        case 0x5Cu: return 0x4Bu;
        case 0x5Du: return 0x4Cu;
        case 0x5Eu: return 0x4Du;
        case 0x5Fu: return 0x47u;
        case 0x60u: return 0x48u;
        case 0x61u: return 0x49u;
        case 0x62u: return 0x52u;
        case 0x63u: return 0x53u;
        case 0xE0u:
        case 0xE4u: return 0x1Du;
        case 0xE1u: return 0x2Au;
        case 0xE5u: return 0x36u;
        case 0xE2u:
        case 0xE6u:
        case 0xE3u:
        case 0xE7u: return 0x38u;
        default:    return 0u;
    }
}

static void kvm_held_add(uint8_t xt)
{
    for (uint8_t i = 0u; i < g_kvm_held_cnt; ++i) {
        if (g_kvm_held[i] == xt)
            return;
    }
    if (g_kvm_held_cnt < KVM_HELD_MAX)
        g_kvm_held[g_kvm_held_cnt++] = xt;
}

static void kvm_held_remove(uint8_t xt)
{
    for (uint8_t i = 0u; i < g_kvm_held_cnt; ++i) {
        if (g_kvm_held[i] == xt) {
            for (uint8_t j = i; (uint8_t)(j + 1u) < g_kvm_held_cnt; ++j)
                g_kvm_held[j] = g_kvm_held[j + 1u];
            --g_kvm_held_cnt;
            return;
        }
    }
}

static void kvm_emit_mouse(int8_t dx, int8_t dy, uint8_t btn)
{
    NMB_MOUSE_INJ = (((uint32_t)(btn & 7u)) << 16)
                  | (((uint32_t)(uint8_t)dy) << 8)
                  | (uint32_t)(uint8_t)dx;
}

static void kvm_release_all(void)
{
    for (uint8_t i = 0u; i < g_kvm_held_cnt; ++i)
        NMB_KBD_PUSH = (uint32_t)(g_kvm_held[i] | 0x80u);
    g_kvm_held_cnt = 0u;
    g_kvm_abs_valid = 0u;
    NMB_MOUSE_INJ = 0u;
}

static void kvm_osd_exec_cmd(uint8_t c);

uint8_t kvm_osd_handle_hid_key(uint8_t usage, uint8_t down, uint8_t mod)
{
    uint8_t shift = (mod & 0x22u) ? 1u : 0u;

    /* Global audio hotkeys (work with or without OSD open) */
    if (usage == 0x7Fu || (shift && usage == 0x43u)) { /* Mute / Shift+F10 */
        if (down) { audio_toggle_mute(); if (g_pn.osd_visible) kvm_osd_redraw(); }
        return 1u;
    }
    if (usage == 0x81u || (shift && usage == 0x44u)) { /* VolDn / Shift+F11 */
        if (down) { audio_step(1); if (g_pn.osd_visible) kvm_osd_redraw(); }
        return 1u;
    }
    if (usage == 0x80u || (shift && usage == 0x45u)) { /* VolUp / Shift+F12 */
        if (down) { audio_step(-1); if (g_pn.osd_visible) kvm_osd_redraw(); }
        return 1u;
    }
    if (usage == 0x45u) { /* Unshifted F12 always toggles OSD */
        if (down)
            kvm_osd_exec_cmd('m');
        return 1u;
    }

    if (!g_pn.osd_visible)
        return 0u;

    if (down) {
        uint8_t count = page_item_count();
        switch (usage) {
            case 0x29u: /* ESC */
                osd_go_back();
                break;
            case 0x52u: /* UP */
                if (g_osd_page == OSD_PAGE_CPU_MON) {
                    if (g_mon_addr >= 0x80u) g_mon_addr -= 0x80u;
                } else if (count > 0u) {
                    g_osd_cursor = (uint8_t)((g_osd_cursor + count - 1u) % count);
                }
                break;
            case 0x51u: /* DOWN */
                if (g_osd_page == OSD_PAGE_CPU_MON) {
                    if (g_mon_addr + 0x100u < 0x190000u) g_mon_addr += 0x80u;
                } else if (count > 0u) {
                    g_osd_cursor = (uint8_t)((g_osd_cursor + 1u) % count);
                }
                break;
            case 0x4Bu: /* PGUP */
                if (g_osd_page == OSD_PAGE_CPU_MON) {
                    g_mon_addr = (g_mon_addr >= 0x1000u) ? (g_mon_addr - 0x1000u) : 0u;
                } else {
                    g_osd_cursor = (g_osd_cursor >= 8u) ? (uint8_t)(g_osd_cursor - 8u) : 0u;
                }
                break;
            case 0x4Eu: /* PGDN */
                if (g_osd_page == OSD_PAGE_CPU_MON) {
                    if (g_mon_addr + 0x1000u < 0x18FF00u) g_mon_addr += 0x1000u;
                } else if (count > 0u) {
                    uint8_t n = (uint8_t)(g_osd_cursor + 8u);
                    g_osd_cursor = (n < count) ? n : (uint8_t)(count - 1u);
                }
                break;
            case 0x4Au: /* HOME */
                if (g_osd_page == OSD_PAGE_CPU_MON) g_mon_addr = 0u;
                else g_osd_cursor = 0u;
                break;
            case 0x4Du: /* END */
                if (g_osd_page == OSD_PAGE_CPU_MON) g_mon_addr = 0x180000u;
                else if (count > 0u) g_osd_cursor = (uint8_t)(count - 1u);
                break;
            case 0x50u: /* LEFT */
                osd_handle_lr(-1);
                break;
            case 0x4Fu: /* RIGHT */
                osd_handle_lr(1);
                break;
            case 0x28u: /* ENTER */
            case 0x58u: /* KP_ENTER */
                osd_handle_enter();
                break;
            case 0x2Bu: /* TAB */
                if (g_osd_page == OSD_PAGE_BROWSE) {
                    g_browse_dev = (g_browse_dev == FAT_DEV_SD) ? FAT_DEV_USB : FAT_DEV_SD;
                    g_dir_depth = 0u;
                    g_dir_stack[0] = 0u;
                    g_dir_names[0][0] = '/'; g_dir_names[0][1] = '\0';
                    g_osd_cursor = 0u; g_osd_scroll = 0u;
                    browse_refresh();
                }
                break;
            case 0x10u: kvm_osd_exec_cmd('m'); return 1u; /* M closes OSD */
            default:    break;
        }
        if (g_pn.osd_visible)
            kvm_osd_redraw();
    }
    return 1u;
}

static void kvm_dispatch_packet(const uint8_t pkt[7])
{
    uint8_t type = pkt[1];
    uint8_t d0   = pkt[2];
    uint8_t d1   = pkt[3];
    uint8_t d2   = pkt[4];
    uint8_t d3   = pkt[5];

    if (type == UART_KVM_PKT_ABS) {
        uint16_t x   = (uint16_t)(((uint16_t)d0 << 8) | d1);
        uint16_t y   = (uint16_t)(((uint16_t)(d2 & 0x7Fu) << 8) | d3);
        uint8_t  btn = (uint8_t)((d2 >> 7) & 1u);
        int16_t  nx  = (int16_t)(x >> 1);
        int16_t  ny  = (int16_t)((y >= 12u ? (uint16_t)(y - 12u) : 0u) >> 2);
        if (nx > 639) nx = 639;
        if (ny > 249) ny = 249;
        if (!g_kvm_abs_valid) {
            g_kvm_last_nx = nx;
            g_kvm_last_ny = ny;
            g_kvm_abs_valid = 1u;
            kvm_emit_mouse(0, 0, btn);
            return;
        }
        int32_t dx = (int32_t)nx - (int32_t)g_kvm_last_nx;
        int32_t dy = (int32_t)ny - (int32_t)g_kvm_last_ny;
        g_kvm_last_nx = nx;
        g_kvm_last_ny = ny;
        if (dx == 0 && dy == 0) {
            kvm_emit_mouse(0, 0, btn);
            return;
        }
        while (dx != 0 || dy != 0) {
            int8_t cx = (dx > 127) ? 127 : (dx < -127) ? -127 : (int8_t)dx;
            int8_t cy = (dy > 127) ? 127 : (dy < -127) ? -127 : (int8_t)dy;
            kvm_emit_mouse(cx, cy, btn);
            dx -= cx;
            dy -= cy;
        }
        return;
    }

    if (type == UART_KVM_PKT_REL) {
        kvm_emit_mouse((int8_t)d0, (int8_t)d1, (uint8_t)(d2 & 7u));
        return;
    }

    if (type == UART_KVM_PKT_KEY) {
        uint8_t usage = d0;
        uint8_t down  = (uint8_t)(d1 & 1u);
        if (kvm_osd_handle_hid_key(usage, down, 0u))
            return;
        uint8_t xt = hid_usage_to_xt(usage);
        if (!xt)
            return;
        if (down) {
            kvm_held_add(xt);
            NMB_KBD_PUSH = xt;
        } else {
            kvm_held_remove(xt);
            NMB_KBD_PUSH = (uint32_t)(xt | 0x80u);
        }
        return;
    }

    if (type == UART_KVM_PKT_CTRL) {
        if (d0 == UART_KVM_CTRL_REL) {
            kvm_release_all();
        } else if (d0 == UART_KVM_CTRL_PWR) {
            nmb_reset_pulse();
            uart_puts("[KVM] Reset\n");
        }
    }
}

static void kvm_osd_exec_cmd(uint8_t c)
{
    if (c == 'm') {
        g_pn.osd_visible ^= 1u;
        if (g_pn.osd_visible) {
            kvm_release_all();
            g_osd_page = OSD_PAGE_MAIN;
            g_osd_cursor = 0u;
            g_osd_scroll = 0u;
            osd_set_msg("");
        }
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
        uart_puts(g_pn.ramdisk_mode ? "[DSK] 1x64M\n" : "[DSK] 2x32M\n");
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
    } else if (c == '+') {
        audio_step(-1);
        kvm_osd_redraw();
    } else if (c == '-') {
        audio_step(1);
        kvm_osd_redraw();
    } else if (c == 'a') {
        audio_toggle_mute();
        kvm_osd_redraw();
    } else if (c == '~') {
        kvm_inject_xt(0x29u, 1u);
    } else if (c == '?') {
        uart_puts("[STAT] CS:IP=0x");
        uart_puthex(NMB_DBG_CSIP);
        uart_puts(" IP=");
        uart_put_ip(g_pn.ip);
        uart_puts(" DRV_A=");
        uart_putc(g_pn.drv_present[0] ? '1' : '0');
        uart_puts(" BIOS=");
        uart_putc((char)('0' + g_pn.bios_slot));
        uart_puts(" VOL=");
        uart_putc(g_pn.audio_mute ? 'M' : (char)('0' + ((16u - g_pn.audio_atten) >> 1)));
        uart_puts("\n");
    }
}

static void kvm_handle_ascii(uint8_t c)
{
    if (!g_uart_esc) {
        if (c == '~') {
            g_uart_esc = 1u;
            return;
        }
        uint8_t need_shift = 0u;
        uint8_t xt = ascii_to_xt(c, &need_shift);
        kvm_inject_xt(xt, need_shift);
        return;
    }

    g_uart_esc = 0u;
    kvm_osd_exec_cmd(c);
}

void kvm_osd_poll(void)
{
    if (g_pn.osd_visible && g_osd_page == OSD_PAGE_CPU_MON) {
        uint32_t now = SYS_TIME_LO;
        if ((uint32_t)(now - g_last_mon_us) >= 200000u) {
            g_last_mon_us = now;
            render_page_cpu_mon();
        }
    }

    for (uint8_t n = 0u; n < 64u; ++n) {
        int ch = uart_getc_nb();
        if (ch < 0)
            break;
        uint8_t b = (uint8_t)ch;

        if (g_kvm_pos == 0u) {
            if (b == UART_KVM_SYNC) {
                g_kvm_buf[0] = b;
                g_kvm_pos = 1u;
            } else {
                kvm_handle_ascii(b);
            }
            continue;
        }

        g_kvm_buf[g_kvm_pos++] = b;
        if (g_kvm_pos < 7u)
            continue;

        uint8_t chk = (uint8_t)(g_kvm_buf[1] ^ g_kvm_buf[2] ^
                                g_kvm_buf[3] ^ g_kvm_buf[4] ^ g_kvm_buf[5]);
        if (chk == g_kvm_buf[6] &&
            g_kvm_buf[1] >= UART_KVM_PKT_ABS &&
            g_kvm_buf[1] <= UART_KVM_PKT_CTRL) {
            g_kvm_pos = 0u;
            kvm_dispatch_packet(g_kvm_buf);
            continue;
        }

        uint8_t shift = 7u;
        for (uint8_t i = 1u; i < 7u; ++i) {
            if (g_kvm_buf[i] == UART_KVM_SYNC) {
                shift = i;
                break;
            }
        }
        if (shift < 7u) {
            uint8_t rem = (uint8_t)(7u - shift);
            for (uint8_t i = 0u; i < rem; ++i)
                g_kvm_buf[i] = g_kvm_buf[i + shift];
            g_kvm_pos = rem;
        } else {
            g_kvm_pos = 0u;
        }
    }

    for (uint8_t n = 0u; n < 64u; ++n) {
        int ch = console_rx_pop();
        if (ch < 0)
            break;
        kvm_handle_ascii((uint8_t)ch);
    }
}
