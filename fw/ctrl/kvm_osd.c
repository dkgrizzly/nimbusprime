/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Floating 70x21 Hardware OSD Menu & DDC2 UART KVM Console
 * Phase 2: File Manager, Write-Back Sync/Save-As, and FAT16/FAT32 Formatting */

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
#define ROW_HDR             (WIN_ROW + 0u)   /* row 2  */
#define ROW_SUB             (WIN_ROW + 1u)   /* row 3  */
#define ROW_DIV1            (WIN_ROW + 2u)   /* row 4  */
#define ROW_BODY            (WIN_ROW + 3u)   /* rows 5..19 (15 rows) */
#define BODY_ROWS           15u
#define ROW_DIV2            (WIN_ROW + 18u)  /* row 20 */
#define ROW_MSG             (WIN_ROW + 19u)  /* row 21 */
#define ROW_FTR             (WIN_ROW + 20u)  /* row 22 */

/* Attribute palette (IGRB {I,G,R,B}: bg in [6:4], fg in [3:0]) */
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
    OSD_PAGE_NET_INFO,
    OSD_PAGE_FM,
    OSD_PAGE_FM_ACTION,
    OSD_PAGE_FM_DEST,
    OSD_PAGE_FORMAT,
    OSD_PAGE_TEXT_INPUT,
    OSD_PAGE_CONFIRM,
    OSD_PAGE_NEW_IMG
};

/* Browse target */
enum {
    BROWSE_TGT_DRVA = 0,
    BROWSE_TGT_DRVB = 1,
    BROWSE_TGT_SASI = 2,
    BROWSE_TGT_BIOS = 3
};

/* Text input purposes */
enum {
    TXT_NONE = 0,
    TXT_MKDIR,
    TXT_RENAME,
    TXT_SAVE_A,
    TXT_SAVE_B,
    TXT_FMT_LABEL,
    TXT_NEW_IMG
};

/* Confirm modal purposes */
enum {
    CFM_NONE = 0,
    CFM_DELETE,
    CFM_FMT_STEP1,
    CFM_FMT_STEP2
};

#define BROWSE_MAX_ENTRIES  128u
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
static uint8_t      g_browse_fm     = 0u; /* 1 when in File Manager mode */
static fat_dev_t    g_browse_dev    = FAT_DEV_SD;
static fat_vol_t    g_browse_vol;
static uint32_t     g_dir_stack[BROWSE_MAX_DEPTH];
static char         g_dir_names[BROWSE_MAX_DEPTH][FAT_MAX_NAME];
static uint8_t      g_dir_depth     = 0u;
static fat_dirent_t g_dir_ents[BROWSE_MAX_ENTRIES];
static uint16_t     g_dir_count     = 0u;
static uint8_t      g_browse_ok     = 0u;

/* Selected file/dir for FM actions & copy */
static fat_dirent_t g_act_ent;
static fat_dev_t    g_act_src_dev   = FAT_DEV_SD;
static uint32_t     g_act_src_dir   = 0u;
static fat_vol_t    g_act_src_vol;
static fat_dev_t    g_dst_dev       = FAT_DEV_USB;
static fat_vol_t    g_dst_vol;
static uint32_t     g_dst_stack[BROWSE_MAX_DEPTH];
static char         g_dst_names[BROWSE_MAX_DEPTH][FAT_MAX_NAME];
static uint8_t      g_dst_depth     = 0u;
static fat_dirent_t g_dst_ents[BROWSE_MAX_ENTRIES];
static uint16_t     g_dst_count     = 0u;
static uint8_t      g_dst_ok        = 0u;

/* New blank disk image modal state */
static fat_dev_t    g_new_img_dev      = FAT_DEV_SD;
static uint32_t     g_new_img_dir      = 0u;
static uint8_t      g_new_img_ret_page = OSD_PAGE_FM;
static uint8_t      g_new_img_preset   = 0u;
static char         g_new_img_path[64];

typedef struct {
    const char *label;
    const char *def_name;
    uint32_t    sectors;
    uint8_t     img_type;
} new_img_preset_t;

static const new_img_preset_t k_new_img_presets[7] = {
    { "Blank Floppy 720 KB (FAT12 Formatted)", "New Floppy 720K.img",  1440u,   FAT_IMG_FLOPPY_720K },
    { "Blank Floppy 720 KB (Unformatted Raw)", "Raw Floppy 720K.img",  1440u,   FAT_IMG_RAW },
    { "Blank SASI HD 10 MB (FAT16 Formatted)", "New SASI 10MB.img",    20480u,  FAT_IMG_SASI_FAT16 },
    { "Blank SASI HD 20 MB (FAT16 Formatted)", "New SASI 20MB.img",    40960u,  FAT_IMG_SASI_FAT16 },
    { "Blank SASI HD 32 MB (FAT16 Formatted)", "New SASI 32MB.img",    65536u,  FAT_IMG_SASI_FAT16 },
    { "Blank SASI HD 64 MB (FAT16 Formatted)", "New SASI 64MB.img",    131072u, FAT_IMG_SASI_FAT16 },
    { "Blank SASI HD 20 MB (Unformatted Raw)", "Raw SASI 20MB.img",    40960u,  FAT_IMG_RAW }
};

/* Format & Modal State */
static fat_dev_t    g_fmt_dev       = FAT_DEV_SD;
static uint8_t      g_fmt_fat32     = 1u;
static char         g_fmt_label[12];
static uint8_t      g_txt_purpose   = TXT_NONE;
static uint8_t      g_txt_ret_page  = OSD_PAGE_MAIN;
static uint8_t      g_txt_max_len   = 48u;
static char         g_txt_title[48];
static char         g_txt_prompt[48];
static char         g_txt_buf[FAT_MAX_NAME];
static uint8_t      g_txt_len       = 0u;
static uint8_t      g_cfm_purpose   = CFM_NONE;
static uint8_t      g_cfm_ret_page  = OSD_PAGE_MAIN;
static char         g_cfm_line1[64];
static char         g_cfm_line2[64];

/* Monitor & RTC */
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

static void str_cp(char *dst, const char *src, uint32_t cap)
{
    uint32_t i = 0u;
    if (src) {
        while (src[i] && i + 1u < cap) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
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

static uint32_t str_len(const char *s)
{
    uint32_t n = 0u;
    if (s) {
        while (s[n]) ++n;
    }
    return n;
}

static uint32_t app_str_trunc(char *dst, uint32_t pos, uint32_t cap, const char *s, uint32_t max_chars)
{
    if (!s || max_chars == 0u)
        return pos;
    uint32_t len = str_len(s);
    if (len <= max_chars)
        return app_str(dst, pos, cap, s);
    uint32_t keep = (max_chars > 3u) ? (max_chars - 3u) : max_chars;
    for (uint32_t i = 0u; i < keep && pos + 1u < cap; ++i)
        dst[pos++] = s[i];
    if (max_chars > 3u) {
        for (uint32_t i = 0u; i < 3u && pos + 1u < cap; ++i)
            dst[pos++] = '.';
    }
    dst[pos] = '\0';
    return pos;
}

static void build_path_tail(char *dst, uint32_t cap, const char *prefix,
                            char names[BROWSE_MAX_DEPTH][FAT_MAX_NAME], uint8_t depth,
                            uint32_t max_path)
{
    char full[256];
    uint32_t fp = 0u;
    full[0] = '\0';
    for (uint8_t d = 0u; d <= depth; ++d) {
        if (d > 1u) fp = app_str(full, fp, sizeof(full), "/");
        fp = app_str(full, fp, sizeof(full), names[d]);
    }
    uint32_t p = app_str(dst, 0u, cap, prefix);
    if (fp <= max_path) {
        (void)app_str(dst, p, cap, full);
    } else {
        uint32_t skip = fp - max_path + 3u;
        p = app_str(dst, p, cap, "...");
        (void)app_str(dst, p, cap, full + skip);
    }
}

static uint32_t app_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t v)
{
    char nb[12];
    uint32_t n = fmt_u32(nb, v);
    nb[n] = '\0';
    return app_str(dst, pos, cap, nb);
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
    if (bytes >= 1024u * 1024u) {
        pos = app_u32(dst, pos, cap, bytes >> 20);
        return app_str(dst, pos, cap, "M");
    }
    if (bytes >= 1024u) {
        pos = app_u32(dst, pos, cap, bytes >> 10);
        return app_str(dst, pos, cap, "K");
    }
    pos = app_u32(dst, pos, cap, bytes);
    return app_str(dst, pos, cap, "B");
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

/* ------------------------------------------------------------------------- */
/* OSD cell drawing primitives                                                */
/* ------------------------------------------------------------------------- */
/* Software double-buffer for flicker-free diff-only commits to OSD BRAM */
static uint16_t g_osd_back[OSD_ROWS * OSD_COLS];
static uint16_t g_osd_front[OSD_ROWS * OSD_COLS];

static void osd_put_cell(uint32_t row, uint32_t col, char ch, uint8_t attr)
{
    if (row >= OSD_ROWS || col >= OSD_COLS)
        return;
    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 32);
    g_osd_back[row * OSD_COLS + col] = (uint16_t)(((uint32_t)attr << 8) | (uint8_t)ch);
}

static void osd_commit(void)
{
    for (uint32_t r = WIN_ROW; r < WIN_ROW + WIN_H; ++r) {
        uint32_t base = r * OSD_COLS;
        for (uint32_t c = WIN_COL; c < WIN_COL + WIN_W; ++c) {
            uint32_t idx = base + c;
            uint16_t v = g_osd_back[idx];
            if (v != g_osd_front[idx]) {
                NMB_OSD_CELL(idx) = v;
                g_osd_front[idx] = v;
            }
        }
    }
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

static void osd_progress_cb(uint32_t done, uint32_t total)
{
    char bar[64];
    uint32_t p = app_str(bar, 0u, sizeof(bar), "WORKING [");
    uint32_t fill = (total > 0u) ? (uint32_t)((done * 24u) / total) : 0u;
    if (fill > 24u) fill = 24u;
    for (uint32_t i = 0u; i < 24u; ++i)
        bar[p++] = (i < fill) ? '=' : '-';
    bar[p] = '\0';
    p = app_str(bar, p, sizeof(bar), "] ");
    p = app_u32(bar, p, sizeof(bar), (total > 0u) ? ((done * 100u) / total) : 0u);
    (void)app_str(bar, p, sizeof(bar), " PCT");
    osd_fill_win_row(ROW_MSG, ' ', ATTR_HI);
    osd_puts_clip(ROW_MSG, WIN_INNER_COL, WIN_COL + WIN_W - 1u, bar, ATTR_HI);
    osd_commit();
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
/* Modals: text input & confirm                                               */
/* ------------------------------------------------------------------------- */
static void open_text_input(uint8_t purpose, uint8_t ret_page, const char *title,
                            const char *prompt, const char *initial, uint8_t max_len)
{
    g_txt_purpose  = purpose;
    g_txt_ret_page = ret_page;
    g_txt_max_len  = (max_len > (FAT_MAX_NAME - 1u)) ? (uint8_t)(FAT_MAX_NAME - 1u) : max_len;
    str_cp(g_txt_title, title, sizeof(g_txt_title));
    str_cp(g_txt_prompt, prompt, sizeof(g_txt_prompt));
    str_cp(g_txt_buf, initial ? initial : "", (uint32_t)g_txt_max_len + 1u);
    g_txt_len = 0u;
    while (g_txt_buf[g_txt_len]) ++g_txt_len;
    g_osd_page = OSD_PAGE_TEXT_INPUT;
    osd_set_msg("");
}

static void open_confirm(uint8_t purpose, uint8_t ret_page, const char *line1, const char *line2)
{
    g_cfm_purpose  = purpose;
    g_cfm_ret_page = ret_page;
    str_cp(g_cfm_line1, line1, sizeof(g_cfm_line1));
    str_cp(g_cfm_line2, line2, sizeof(g_cfm_line2));
    g_osd_cursor = 0u; /* Default to Cancel for safety */
    g_osd_page = OSD_PAGE_CONFIRM;
    osd_set_msg("");
}

/* ------------------------------------------------------------------------- */
/* Browser / File Manager helpers                                             */
/* ------------------------------------------------------------------------- */
static void browse_refresh(void)
{
    g_dir_count = 0u;
    g_browse_ok = 0u;
    if (fat_mount(&g_browse_vol, g_browse_dev) != 0) {
        osd_set_msg(g_browse_dev == FAT_DEV_SD ? "No FAT SD card ready." : "No FAT USB drive ready.");
        return;
    }
    int n = fat_list_dir(&g_browse_vol, g_dir_stack[g_dir_depth], g_dir_ents, BROWSE_MAX_ENTRIES);
    if (n < 0) {
        osd_set_msg("Directory read failed.");
        return;
    }
    g_dir_count = (uint16_t)n;
    g_browse_ok = 1u;
}

static void dst_refresh(void)
{
    g_dst_count = 0u;
    g_dst_ok = 0u;
    if (fat_mount(&g_dst_vol, g_dst_dev) != 0) {
        osd_set_msg(g_dst_dev == FAT_DEV_SD ? "Target SD not ready." : "Target USB not ready.");
        return;
    }
    int n = fat_list_dir(&g_dst_vol, g_dst_stack[g_dst_depth], g_dst_ents, BROWSE_MAX_ENTRIES);
    if (n < 0) {
        osd_set_msg("Target dir read failed.");
        return;
    }
    g_dst_count = (uint16_t)n;
    g_dst_ok = 1u;
}

static void browse_open(uint8_t target, uint8_t fm_mode)
{
    g_browse_tgt = target;
    g_browse_fm  = fm_mode;
    if (g_browse_dev == FAT_DEV_SD && !g_pn.sd_ok && g_pn.usb_msc_ok)
        g_browse_dev = FAT_DEV_USB;
    else if (g_browse_dev == FAT_DEV_USB && !g_pn.usb_msc_ok && g_pn.sd_ok)
        g_browse_dev = FAT_DEV_SD;
    g_dir_depth = 0u;
    g_dir_stack[0] = 0u;
    str_cp(g_dir_names[0], "/", FAT_MAX_NAME);
    g_osd_cursor = 0u;
    g_osd_scroll = 0u;
    g_osd_page = fm_mode ? OSD_PAGE_FM : OSD_PAGE_BROWSE;
    osd_set_msg("");
    browse_refresh();
}

static uint16_t browse_total_items(void)
{
    uint16_t hdr = g_browse_fm ? 4u : 2u; /* Switch, Rescan, [New Folder, New Disk Image if FM] */
    return (uint16_t)(hdr + (g_dir_depth > 0u ? 1u : 0u) + g_dir_count);
}

static uint16_t dst_total_items(void)
{
    uint16_t dirs = 0u;
    for (uint16_t i = 0u; i < g_dst_count; ++i) {
        if (g_dst_ents[i].attr & 0x10u) ++dirs;
    }
    return (uint16_t)(1u + (g_dst_depth > 0u ? 1u : 0u) + dirs);
}

static void mount_entry_to_slot(const fat_vol_t *vol, fat_dev_t dev,
                                const fat_dirent_t *ent, uint8_t target)
{
    uint32_t dst_max = (target == BROWSE_TGT_SASI) ? RAMDISK_BYTES
                     : (target == BROWSE_TGT_BIOS) ? 65536u
                     : (FLOPPY_RAW_SIZE + 64u);

    if (ent->size < 512u || ent->size > dst_max) {
        osd_set_msg("File size invalid for target slot.");
        return;
    }

    if (target == BROWSE_TGT_DRVA || target == BROWSE_TGT_DRVB) {
        uint8_t drv = (target == BROWSE_TGT_DRVA) ? 0u : 1u;
        if (blk_mount_floppy_lazy(drv, (uint8_t)dev, ent->first_clus, ent->size, ent->name) != 0) {
            osd_set_msg("Failed to bind floppy image.");
            return;
        }
        char msg[48];
        uint32_t p = app_str(msg, 0u, sizeof(msg), drv == 0u ? "Mounted A: " : "Mounted B: ");
        (void)app_str_trunc(msg, p, sizeof(msg), ent->name, 34u);
        osd_set_msg(msg);
        g_osd_page = OSD_PAGE_DISKS;
        g_osd_cursor = (drv == 0u) ? 0u : 5u;
        g_osd_scroll = 0u;
    } else if (target == BROWSE_TGT_SASI) {
        if (blk_mount_sasi_lazy((uint8_t)dev, ent->first_clus, ent->size, ent->name) != 0) {
            osd_set_msg("Failed to bind SASI image.");
            return;
        }
        char msg[48];
        uint32_t p = app_str(msg, 0u, sizeof(msg), "Mounted SASI: ");
        (void)app_str_trunc(msg, p, sizeof(msg), ent->name, 31u);
        osd_set_msg(msg);
        g_osd_page = OSD_PAGE_DISKS;
        g_osd_cursor = 10u;
        g_osd_scroll = 0u;
    } else if (target == BROWSE_TGT_BIOS) {
        osd_set_msg("Loading BIOS...");
        kvm_osd_redraw();
        if (fat_read_file_to_addr(vol, ent->first_clus, ent->size, DDR2_STAGING, 65536u) != 0) {
            osd_set_msg("Read error while loading BIOS.");
            return;
        }
        blk_flush_all();
        NMB_CTRL |= NMB_CTRL_HOLD_RST;
        ddr_copy_ddr_to_ddr(NMB_BIOS_DDR, DDR2_STAGING, 65536u);
        nmb_reset_pulse();
        osd_set_msg("Loaded BIOS ROM and reset Nimbus.");
        g_osd_page = OSD_PAGE_DISKS;
        g_osd_cursor = 12u;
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
        p = app_u32(sub, p, sizeof(sub), vol_percent());
        p = app_str(sub, p, sizeof(sub), " PCT");
    }
    p = app_str(sub, p, sizeof(sub), "  IP:");
    if (g_pn.ip[0]) {
        for (int i = 0; i < 4; ++i) {
            p = app_u32(sub, p, sizeof(sub), g_pn.ip[i]);
            if (i < 3) p = app_str(sub, p, sizeof(sub), ".");
        }
    } else {
        p = app_str(sub, p, sizeof(sub), "WAIT");
    }

    osd_draw_chrome("NimbusPrime PC-186 System Menu (640x512 HDMI)",
                    sub,
                    "UP/DN:Move  ENTER:Open  F12/ESC:Close  SHIFT+F10/11/12:Audio");

    static const char *const k_items[10] = {
        "Floppy and SASI Disk Drives (Mount/Save/Sync)",
        "File Manager (SD/USB Browse, Copy, Ren, Del)",
        "Format Storage (MicroSD / USB / RAMDisk)",
        "Audio Volume and Output Mute (PT8211 + Amp)",
        "System Settings (BIOS, Speed, RAM, 8087, Util)",
        "RTC Clock and ER59256 NVRAM Editor",
        "CPU Status and DDR3 Memory Hex Monitor",
        "Network and Hardware Information",
        "Save Config and NVRAM to Flash (PNCF v2)",
        "Reset RM Nimbus PC-186 CPU"
    };
    for (uint32_t i = 0u; i < 10u; ++i)
        osd_draw_item(ROW_BODY + 1u + i, (g_osd_cursor == i), k_items[i]);

    char line[72];
    p = app_str(line, 0u, sizeof(line), "A:");
    p = app_str_trunc(line, p, sizeof(line), g_pn.drv_present[0] ? (g_pn.drv_a_name[0] ? g_pn.drv_a_name : "MOUNTED") : "EMPTY", 20u);
    if (blk_load_percent(0u) < 100u) p = app_str(line, p, sizeof(line), "[LD]");
    if (g_pn.drv_dirty[0]) p = app_str(line, p, sizeof(line), "[D]");
    p = app_str(line, p, sizeof(line), "  B:");
    p = app_str_trunc(line, p, sizeof(line), g_pn.drv_present[1] ? (g_pn.drv_b_name[0] ? g_pn.drv_b_name : "MOUNTED") : "EMPTY", 20u);
    if (blk_load_percent(1u) < 100u) p = app_str(line, p, sizeof(line), "[LD]");
    if (g_pn.drv_dirty[1]) p = app_str(line, p, sizeof(line), "[D]");
    osd_puts_clip(ROW_BODY + 12u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, line, ATTR_DIM);
}

static uint32_t append_drv_badges(char *s, uint32_t p, uint32_t cap, uint8_t slot)
{
    uint8_t src = (slot < 2u) ? g_pn.drv_src[slot] : g_pn.sasi_src;
    uint8_t wp  = (slot < 2u) ? g_pn.drv_wp[slot]  : 0u;
    uint8_t lp  = blk_load_percent(slot);
    uint32_t dc = blk_dirty_count(slot);
    if (src == 1u) p = app_str(s, p, cap, " [SD]");
    else if (src == 2u) p = app_str(s, p, cap, " [USB]");
    if (lp < 100u) {
        p = app_str(s, p, cap, " [LD:");
        p = app_u32(s, p, cap, lp);
        p = app_str(s, p, cap, " PCT]");
    }
    if (wp) p = app_str(s, p, cap, " [WP]");
    if (dc > 0u) {
        p = app_str(s, p, cap, " [DIRTY:");
        p = app_u32(s, p, cap, dc);
        p = app_str(s, p, cap, "]");
    }
    return p;
}

static void render_page_disks(void)
{
    osd_draw_chrome("Floppy and SASI Disk Drives",
                    "Write-back cache flushes lazily after 1.5s idle",
                    "UP/DN:Move  ENTER:Select  ESC:Back");

    char lines[15][68];
    uint32_t p;

    p = app_str(lines[0], 0u, 68u, "Drive A Mount : ");
    p = app_str_trunc(lines[0], p, 68u, g_pn.drv_present[0] ? (g_pn.drv_a_name[0] ? g_pn.drv_a_name : "MOUNTED") : "EMPTY", 28u);
    if (g_pn.drv_present[0]) (void)append_drv_badges(lines[0], p, 68u, 0u);
    (void)app_str(lines[1], 0u, 68u, "Drive A Eject (Flush if Dirty)");
    p = app_str(lines[2], 0u, 68u, "Drive A Write-Protect : ");
    (void)app_str(lines[2], p, 68u, g_pn.drv_wp[0] ? "ON" : "OFF");
    (void)app_str(lines[3], 0u, 68u, "Drive A Create Blank 720K FAT12");
    (void)app_str(lines[4], 0u, 68u, "Drive A Save As .IMG (SD/USB)...");

    p = app_str(lines[5], 0u, 68u, "Drive B Mount : ");
    p = app_str_trunc(lines[5], p, 68u, g_pn.drv_present[1] ? (g_pn.drv_b_name[0] ? g_pn.drv_b_name : "MOUNTED") : "EMPTY", 28u);
    if (g_pn.drv_present[1]) (void)append_drv_badges(lines[5], p, 68u, 1u);
    (void)app_str(lines[6], 0u, 68u, "Drive B Eject (Flush if Dirty)");
    p = app_str(lines[7], 0u, 68u, "Drive B Write-Protect : ");
    (void)app_str(lines[7], p, 68u, g_pn.drv_wp[1] ? "ON" : "OFF");
    (void)app_str(lines[8], 0u, 68u, "Drive B Create Blank 720K FAT12");
    (void)app_str(lines[9], 0u, 68u, "Drive B Save As .IMG (SD/USB)...");

    p = app_str(lines[10], 0u, 68u, "SASI HD Mount .IMG : ");
    p = app_str_trunc(lines[10], p, 68u, g_pn.sasi_name[0] ? g_pn.sasi_name : (g_pn.ramdisk_mode ? "RAMDISK 1x64M" : "RAMDISK 2x32M"), 24u);
    (void)append_drv_badges(lines[10], p, 68u, 2u);
    p = app_str(lines[11], 0u, 68u, "SASI HD Reformat RAMDisk : ");
    (void)app_str(lines[11], p, 68u, g_pn.ramdisk_mode ? "1x64M" : "2x32M");
    (void)app_str(lines[12], 0u, 68u, "Load Custom 64K BIOS.ROM...");
    uint32_t tot_d = blk_dirty_count(0u) + blk_dirty_count(1u) + blk_dirty_count(2u);
    p = app_str(lines[13], 0u, 68u, "Sync / Flush All Dirty Disks Now (");
    p = app_u32(lines[13], p, 68u, tot_d);
    (void)app_str(lines[13], p, 68u, " dirty)");
    (void)app_str(lines[14], 0u, 68u, "Create New Blank Disk Image (SD/USB)...");

    for (uint32_t i = 0u; i < 15u; ++i)
        osd_draw_item(ROW_BODY + i, (g_osd_cursor == i), lines[i]);
}

static void render_page_browse(void)
{
    char title[72], sub[72];
    uint32_t p = app_str(title, 0u, sizeof(title), g_browse_fm ? "File Manager: " : "Mount Browser: ");
    p = app_str(title, p, sizeof(title), g_browse_dev == FAT_DEV_SD ? "MicroSD" : "USB MSC");
    if (!g_browse_fm) {
        p = app_str(title, p, sizeof(title), " -> ");
        (void)app_str(title, p, sizeof(title),
                      g_browse_tgt == BROWSE_TGT_DRVA ? "A:" :
                      g_browse_tgt == BROWSE_TGT_DRVB ? "B:" :
                      g_browse_tgt == BROWSE_TGT_SASI ? "SASI" : "BIOS");
    }

    build_path_tail(sub, sizeof(sub), "PATH: ", g_dir_names, g_dir_depth, 46u);
    if (g_browse_ok)
        (void)app_str(sub, str_len(sub), sizeof(sub), g_browse_vol.is_fat32 ? "  [FAT32]" : "  [FAT16]");

    osd_draw_chrome(title, sub,
                    g_browse_fm ? "ENTER:Open/Act  RT/SPC:DirAct  TAB:SD/USB  ESC:Back"
                                : "UP/DN:Move  ENTER:Open/Mount  TAB:SD/USB  ESC:Back");

    uint16_t hdr = g_browse_fm ? 4u : 2u;
    uint16_t tot = browse_total_items();
    if (g_osd_cursor < g_osd_scroll)
        g_osd_scroll = g_osd_cursor;
    if (g_osd_cursor >= g_osd_scroll + BODY_ROWS)
        g_osd_scroll = (uint8_t)(g_osd_cursor - BODY_ROWS + 1u);

    for (uint32_t r = 0u; r < BODY_ROWS; ++r) {
        uint16_t idx = (uint16_t)(g_osd_scroll + r);
        if (idx >= tot)
            break;
        char row[72];
        if (idx == 0u) {
            uint32_t q = app_str(row, 0u, sizeof(row), "[Switch Source] Currently: ");
            (void)app_str(row, q, sizeof(row), g_browse_dev == FAT_DEV_SD ? "MicroSD" : "USB MSC");
        } else if (idx == 1u) {
            (void)app_str(row, 0u, sizeof(row), "[Rescan Media]");
        } else if (g_browse_fm && idx == 2u) {
            (void)app_str(row, 0u, sizeof(row), "[New Folder...]");
        } else if (g_browse_fm && idx == 3u) {
            (void)app_str(row, 0u, sizeof(row), "[New Disk Image...]");
        } else if (g_dir_depth > 0u && idx == hdr) {
            (void)app_str(row, 0u, sizeof(row), "[..] Parent Directory");
        } else {
            uint16_t ei = (uint16_t)(idx - hdr - (g_dir_depth > 0u ? 1u : 0u));
            const fat_dirent_t *ent = &g_dir_ents[ei];
            if (ent->attr & 0x10u) {
                uint32_t q = app_str(row, 0u, sizeof(row), "[DIR] ");
                (void)app_str_trunc(row, q, sizeof(row), ent->name, 56u);
                if (g_osd_cursor == idx && !g_pn.status_msg[0] && str_len(ent->name) > 56u)
                    osd_puts_clip(ROW_MSG, WIN_INNER_COL, WIN_COL + WIN_W - 1u, ent->name, ATTR_HI);
            } else {
                uint32_t q = app_str(row, 0u, sizeof(row), "      ");
                q = app_str_trunc(row, q, sizeof(row), ent->name, 48u);
                while (q < 55u) row[q++] = ' ';
                row[q] = '\0';
                char sz[12];
                (void)app_size(sz, 0u, sizeof(sz), ent->size);
                uint32_t sl = str_len(sz);
                while (q + sl < 62u) row[q++] = ' ';
                row[q] = '\0';
                (void)app_str(row, q, sizeof(row), sz);
                if (g_osd_cursor == idx && !g_pn.status_msg[0] && str_len(ent->name) > 48u)
                    osd_puts_clip(ROW_MSG, WIN_INNER_COL, WIN_COL + WIN_W - 1u, ent->name, ATTR_HI);
            }
        }
        osd_draw_item(ROW_BODY + r, (g_osd_cursor == idx), row);
    }
    if (!g_browse_ok) {
        osd_puts_clip(ROW_BODY + 5u, WIN_INNER_COL, WIN_COL + WIN_W - 1u,
                      "No FAT16/FAT32 volume detected on selected device.", ATTR_WARN);
    }
}

static void render_page_fm_action(void)
{
    char title[72];
    uint32_t p = app_str(title, 0u, sizeof(title), (g_act_ent.attr & 0x10u) ? "Folder: " : "File: ");
    (void)app_str(title, p, sizeof(title), g_act_ent.name);

    char sub[72];
    p = app_str(sub, 0u, sizeof(sub), g_act_src_dev == FAT_DEV_SD ? "Device: MicroSD" : "Device: USB MSC");
    if (!(g_act_ent.attr & 0x10u)) {
        p = app_str(sub, p, sizeof(sub), "   Size: ");
        (void)app_size(sub, p, sizeof(sub), g_act_ent.size);
    }
    osd_draw_chrome(title, sub, "UP/DN:Move  ENTER:Run  ESC:Back");

    if (g_act_ent.attr & 0x10u) {
        static const char *const k_dir_acts[3] = {
            "Open Directory",
            "Rename Folder...",
            "Delete Folder (Must Be Empty)..."
        };
        for (uint32_t i = 0u; i < 3u; ++i)
            osd_draw_item(ROW_BODY + 2u + i, (g_osd_cursor == i), k_dir_acts[i]);
    } else {
        static const char *const k_file_acts[8] = {
            "Mount as Floppy A: (Write-Back)",
            "Mount as Floppy B: (Write-Back)",
            "Mount as SASI HD (Write-Back)",
            "Load as 64K BIOS.ROM and Reset",
            "Rename File...",
            "Copy to Other Device (SD/USB)...",
            "Copy to Folder (Same Device)...",
            "Delete File..."
        };
        for (uint32_t i = 0u; i < 8u; ++i)
            osd_draw_item(ROW_BODY + 1u + i, (g_osd_cursor == i), k_file_acts[i]);
    }
}

static void render_page_fm_dest(void)
{
    char title[72], sub[72];
    uint32_t p = app_str(title, 0u, sizeof(title), "Copy ");
    p = app_str(title, p, sizeof(title), g_act_ent.name);
    p = app_str(title, p, sizeof(title), " -> ");
    (void)app_str(title, p, sizeof(title), g_dst_dev == FAT_DEV_SD ? "MicroSD" : "USB MSC");

    build_path_tail(sub, sizeof(sub), "DEST: ", g_dst_names, g_dst_depth, 54u);
    osd_draw_chrome(title, sub, "UP/DN:Move  ENTER:Select  ESC:Cancel");

    uint16_t tot = dst_total_items();
    if (g_osd_cursor < g_osd_scroll)
        g_osd_scroll = g_osd_cursor;
    if (g_osd_cursor >= g_osd_scroll + BODY_ROWS)
        g_osd_scroll = (uint8_t)(g_osd_cursor - BODY_ROWS + 1u);

    uint16_t di = 0u;
    for (uint32_t r = 0u; r < BODY_ROWS; ++r) {
        uint16_t idx = (uint16_t)(g_osd_scroll + r);
        if (idx >= tot) break;
        char row[68];
        if (idx == 0u) {
            (void)app_str(row, 0u, sizeof(row), "[Copy Here]");
        } else if (g_dst_depth > 0u && idx == 1u) {
            (void)app_str(row, 0u, sizeof(row), "[..] Parent Directory");
        } else {
            uint16_t want = (uint16_t)(idx - 1u - (g_dst_depth > 0u ? 1u : 0u));
            uint16_t seen = 0u;
            for (di = 0u; di < g_dst_count; ++di) {
                if (g_dst_ents[di].attr & 0x10u) {
                    if (seen == want) break;
                    ++seen;
                }
            }
            if (di < g_dst_count) {
                uint32_t q = app_str(row, 0u, sizeof(row), "[DIR] ");
                (void)app_str_trunc(row, q, sizeof(row), g_dst_ents[di].name, 56u);
            } else {
                row[0] = '\0';
            }
        }
        osd_draw_item(ROW_BODY + r, (g_osd_cursor == idx), row);
    }
}

static void render_page_new_img(void)
{
    char sub[72];
    uint32_t p = app_str(sub, 0u, sizeof(sub), g_new_img_dev == FAT_DEV_SD ? "DEST: MicroSD " : "DEST: USB MSC ");
    (void)app_str_trunc(sub, p, sizeof(sub), g_new_img_path[0] ? g_new_img_path : "/", 48u);
    osd_draw_chrome("Create New Blank Disk Image",
                    sub,
                    "UP/DN:Move  ENTER:Select  TAB:SD/USB  ESC:Back");

    char dev_row[68];
    uint32_t q = app_str(dev_row, 0u, sizeof(dev_row), "[Target Device] Currently: ");
    (void)app_str(dev_row, q, sizeof(dev_row), g_new_img_dev == FAT_DEV_SD ? "MicroSD" : "USB MSC");
    osd_draw_item(ROW_BODY + 0u, (g_osd_cursor == 0u), dev_row);

    for (uint32_t i = 0u; i < 7u; ++i)
        osd_draw_item(ROW_BODY + 2u + i, (g_osd_cursor == i + 1u), k_new_img_presets[i].label);

    osd_puts_clip(ROW_BODY + 11u, WIN_INNER_COL, WIN_COL + WIN_W - 1u,
                  "Note: Large SASI images (20-64 MB) take longer to write.", ATTR_DIM);
}

static void render_page_format(void)
{
    osd_draw_chrome("Format Storage (MicroSD / USB / RAMDisk)",
                    "Double-confirmed destructive format for SD/USB",
                    "UP/DN:Move  ENTER:Select  ESC:Back");

    char sd_l[68], usb_l[68];
    uint32_t p = app_str(sd_l, 0u, sizeof(sd_l), "MicroSD : ");
    if (g_pn.sd_ok) {
        p = app_u32(sd_l, p, sizeof(sd_l), sd_card_get_sectors() >> 11);
        (void)app_str(sd_l, p, sizeof(sd_l), " MB READY");
    } else {
        (void)app_str(sd_l, p, sizeof(sd_l), "NOT DETECTED");
    }
    p = app_str(usb_l, 0u, sizeof(usb_l), "USB MSC : ");
    if (g_pn.usb_msc_ok) {
        p = app_u32(usb_l, p, sizeof(usb_l), usb_msc_get_sectors() >> 11);
        (void)app_str(usb_l, p, sizeof(usb_l), " MB READY");
    } else {
        (void)app_str(usb_l, p, sizeof(usb_l), "NOT DETECTED");
    }

    osd_puts_clip(ROW_BODY + 0u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, sd_l, g_pn.sd_ok ? ATTR_OK : ATTR_DIM);
    osd_puts_clip(ROW_BODY + 1u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, usb_l, g_pn.usb_msc_ok ? ATTR_OK : ATTR_DIM);

    static const char *const k_fmt[6] = {
        "Format MicroSD as FAT32...",
        "Format MicroSD as FAT16...",
        "Format USB Drive as FAT32...",
        "Format USB Drive as FAT16...",
        "Reformat SASI RAMDisk (64 MB FAT16)",
        "Rescan MicroSD Card"
    };
    for (uint32_t i = 0u; i < 6u; ++i)
        osd_draw_item(ROW_BODY + 3u + i, (g_osd_cursor == i), k_fmt[i]);
}

static void render_page_text_input(void)
{
    osd_draw_chrome(g_txt_title, g_txt_prompt, "TYPE:A-Z/0-9/SPC/._-()  BS:Del  ENTER:OK  ESC:Cancel");
    char box[72];
    uint32_t p = app_str(box, 0u, sizeof(box), "> ");
    const char *vis = g_txt_buf;
    if (g_txt_len > 60u)
        vis = g_txt_buf + (g_txt_len - 60u);
    p = app_str(box, p, sizeof(box), vis);
    (void)app_str(box, p, sizeof(box), "_");
    osd_fill_win_row(ROW_BODY + 4u, ' ', ATTR_SEL);
    osd_puts_clip(ROW_BODY + 4u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, box, ATTR_SEL);
}

static void render_page_confirm(void)
{
    osd_draw_chrome("Confirmation Required",
                    "Review carefully before proceeding",
                    "UP/DN:Choose  ENTER:Confirm  ESC:Cancel");
    osd_puts_clip(ROW_BODY + 2u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, g_cfm_line1, ATTR_WARN);
    osd_puts_clip(ROW_BODY + 4u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, g_cfm_line2, ATTR_HI);
    osd_draw_item(ROW_BODY + 7u, (g_osd_cursor == 0u), "Cancel (Keep Data Safe)");
    osd_draw_item(ROW_BODY + 9u, (g_osd_cursor == 1u),
                  g_cfm_purpose == CFM_FMT_STEP1 ? "Yes, Continue to Final Confirm" : "YES, PROCEED");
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
    p = app_u32(bar, p, sizeof(bar), vol_percent());
    (void)app_str(bar, p, sizeof(bar), " PCT");

    osd_draw_item(ROW_BODY + 2u, (g_osd_cursor == 0u), bar);
    osd_draw_item(ROW_BODY + 4u, (g_osd_cursor == 1u),
                  g_pn.audio_mute ? "Audio Mute (DAC + PA_EN) : ON  [MUTED]"
                                  : "Audio Mute (DAC + PA_EN) : OFF [ACTIVE]");
    osd_draw_item(ROW_BODY + 6u, (g_osd_cursor == 2u),
                  "Save Audio Settings to Flash (PNCF v2)");

    char step[68];
    p = app_str(step, 0u, sizeof(step), "Attenuation step: ");
    p = app_u32(step, p, sizeof(step), g_pn.audio_atten);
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
    char nb[4];
    uint32_t p;

    p = app_str(lines[0], 0u, 68u, "Year   : "); (void)app_u32(lines[0], p, 68u, g_rtc_yr);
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
    0x000000u, 0x000400u, 0x010000u, 0x080000u, 0x180000u
};

static void render_page_cpu_mon(void)
{
    osd_draw_chrome("CPU Status and DDR3 Memory Monitor (5 Hz)",
                    "Direct view of 1.5 MB Nimbus RAM + 64 KB BIOS ROM",
                    "UP/DN:128B  PGUP/PGDN:4K  LT/RT:Preset  ESC:Back");

    uint32_t csip = NMB_DBG_CSIP;
    uint32_t sys  = NMB_DBG_SYS;
    uint32_t st   = NMB_STAT;
    char l[72];
    uint32_t p;

    p = app_str(l, 0u, sizeof(l), "CS:IP ");
    p = app_hex(l, p, sizeof(l), csip >> 16, 4u);
    p = app_str(l, p, sizeof(l), ":");
    p = app_hex(l, p, sizeof(l), csip & 0xFFFFu, 4u);
    p = app_str(l, p, sizeof(l), (st & NMB_STAT_HALT) ? "  HALT:YES  " : "  HALT:NO   ");
    p = app_str(l, p, sizeof(l), "MCU80:");
    p = app_hex(l, p, sizeof(l), sys & 0xFFu, 2u);
    p = app_str(l, p, sizeof(l), "  IRQ92:");
    (void)app_hex(l, p, sizeof(l), (sys >> 8) & 0xFFu, 2u);
    osd_puts_clip(ROW_BODY + 0u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_HI);

    p = app_str(l, 0u, sizeof(l), "FDC:");
    p = app_u32(l, p, sizeof(l), g_pn.fdc_ops);
    p = app_str(l, p, sizeof(l), "  SASI:");
    p = app_u32(l, p, sizeof(l), g_pn.sasi_ops);
    p = app_str(l, p, sizeof(l), "  FPU:");
    p = app_u32(l, p, sizeof(l), g_pn.fpu_ops);
    p = app_str(l, p, sizeof(l), "  DIRTY:");
    (void)app_u32(l, p, sizeof(l), blk_dirty_count(0u) + blk_dirty_count(1u) + blk_dirty_count(2u));
    osd_puts_clip(ROW_BODY + 1u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_OK);

    p = app_str(l, 0u, sizeof(l), "ADDR ");
    p = app_hex(l, p, sizeof(l), g_mon_addr, 6u);
    (void)app_str(l, p, sizeof(l), g_mon_addr >= 0x180000u ? " [BIOS ROM]" : " [NIMBUS RAM]");
    osd_puts_clip(ROW_BODY + 3u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_DIM);

    for (uint32_t r = 0u; r < 10u; ++r) {
        uint32_t off = g_mon_addr + r * 16u;
        if (off >= 0x190000u) break;
        char row[72], asc[17];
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

    char l[72];
    uint32_t p;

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
            p = app_u32(l, p, sizeof(l), g_pn.ip[i]);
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
        if (g_pn.usb_msc_ok) {
            p = app_str(l, p, sizeof(l), " + MSC ");
            p = app_u32(l, p, sizeof(l), usb_msc_get_sectors() >> 11);
            (void)app_str(l, p, sizeof(l), "M");
        }
    }
    osd_puts_clip(ROW_BODY + 7u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_HI);

    p = app_str(l, 0u, sizeof(l), "SD Card: ");
    if (g_pn.sd_ok) {
        p = app_str(l, p, sizeof(l), "Ready ");
        p = app_u32(l, p, sizeof(l), sd_card_get_sectors() >> 11);
        (void)app_str(l, p, sizeof(l), " MB (SPI 12.5 MHz)");
    } else {
        (void)app_str(l, p, sizeof(l), "Not Detected");
    }
    osd_puts_clip(ROW_BODY + 8u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_BG);

    p = app_str(l, 0u, sizeof(l), "Sys ID : 0x");
    (void)app_hex(l, p, sizeof(l), SYS_ID, 8u);
    osd_puts_clip(ROW_BODY + 10u, WIN_INNER_COL, WIN_COL + WIN_W - 1u, l, ATTR_DIM);
}

void kvm_osd_init(void)
{
    for (uint32_t c = 0u; c < OSD_COLS * OSD_ROWS; ++c) {
        g_osd_back[c]  = 0x0020u;
        g_osd_front[c] = 0x0020u;
        NMB_OSD_CELL(c) = 0x0020u;
    }
}

void kvm_osd_redraw(void)
{
    if (!g_pn.osd_visible)
        return;
    switch (g_osd_page) {
        case OSD_PAGE_MAIN:       render_page_main();       break;
        case OSD_PAGE_DISKS:      render_page_disks();      break;
        case OSD_PAGE_BROWSE:
        case OSD_PAGE_FM:         render_page_browse();     break;
        case OSD_PAGE_FM_ACTION:  render_page_fm_action();  break;
        case OSD_PAGE_FM_DEST:    render_page_fm_dest();    break;
        case OSD_PAGE_FORMAT:     render_page_format();     break;
        case OSD_PAGE_NEW_IMG:    render_page_new_img();    break;
        case OSD_PAGE_TEXT_INPUT: render_page_text_input(); break;
        case OSD_PAGE_CONFIRM:    render_page_confirm();    break;
        case OSD_PAGE_AUDIO:      render_page_audio();      break;
        case OSD_PAGE_SETTINGS:   render_page_settings();   break;
        case OSD_PAGE_RTC_NVRAM:  render_page_rtc_nvram();  break;
        case OSD_PAGE_CPU_MON:    render_page_cpu_mon();    break;
        case OSD_PAGE_NET_INFO:   render_page_net_info();   break;
        default:                  g_osd_page = OSD_PAGE_MAIN; render_page_main(); break;
    }
    osd_commit();
}

/* ------------------------------------------------------------------------- */
/* Menu actions                                                               */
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
    } else if (g_osd_page == OSD_PAGE_BROWSE) {
        g_osd_page = OSD_PAGE_DISKS;
        g_osd_cursor = 0u; g_osd_scroll = 0u;
    } else if (g_osd_page == OSD_PAGE_FM_ACTION || g_osd_page == OSD_PAGE_FM_DEST) {
        g_osd_page = OSD_PAGE_FM;
        g_osd_cursor = 0u; g_osd_scroll = 0u;
    } else if (g_osd_page == OSD_PAGE_NEW_IMG) {
        g_osd_page = g_new_img_ret_page;
        g_osd_cursor = 0u; g_osd_scroll = 0u;
    } else if (g_osd_page == OSD_PAGE_TEXT_INPUT) {
        g_osd_page = g_txt_ret_page;
        g_osd_cursor = 0u;
    } else if (g_osd_page == OSD_PAGE_CONFIRM) {
        g_osd_page = g_cfm_ret_page;
        g_osd_cursor = 0u;
    } else {
        g_osd_page = OSD_PAGE_MAIN;
        g_osd_cursor = 0u; g_osd_scroll = 0u;
    }
}

static uint8_t page_item_count(void)
{
    switch (g_osd_page) {
        case OSD_PAGE_MAIN:      return 10u;
        case OSD_PAGE_DISKS:     return 15u;
        case OSD_PAGE_BROWSE:
        case OSD_PAGE_FM:        return (uint8_t)browse_total_items();
        case OSD_PAGE_FM_ACTION: return (g_act_ent.attr & 0x10u) ? 3u : 8u;
        case OSD_PAGE_FM_DEST:   return (uint8_t)dst_total_items();
        case OSD_PAGE_FORMAT:    return 6u;
        case OSD_PAGE_NEW_IMG:   return 8u;
        case OSD_PAGE_CONFIRM:   return 2u;
        case OSD_PAGE_AUDIO:     return 3u;
        case OSD_PAGE_SETTINGS:  return 7u;
        case OSD_PAGE_RTC_NVRAM: return 9u;
        default:                 return 1u;
    }
}

static void osd_submit_text(void)
{
    uint8_t purpose = g_txt_purpose;
    uint8_t ret = g_txt_ret_page;
    g_txt_purpose = TXT_NONE;

    if (purpose == TXT_MKDIR) {
        if (fat_mkdir(&g_browse_vol, g_dir_stack[g_dir_depth], g_txt_buf) == 0)
            osd_set_msg("Created folder.");
        else
            osd_set_msg("mkdir failed (bad name/exists).");
        browse_refresh();
        g_osd_page = OSD_PAGE_FM;
    } else if (purpose == TXT_RENAME) {
        if (fat_rename(&g_act_src_vol, g_act_src_dir, g_act_ent.name, g_txt_buf) == 0)
            osd_set_msg("Renamed.");
        else
            osd_set_msg("Rename failed.");
        browse_refresh();
        g_osd_page = OSD_PAGE_FM;
    } else if (purpose == TXT_SAVE_A || purpose == TXT_SAVE_B) {
        uint8_t drv = (purpose == TXT_SAVE_A) ? 0u : 1u;
        fat_dev_t dev = g_pn.sd_ok ? FAT_DEV_SD : FAT_DEV_USB;
        if (!g_pn.sd_ok && !g_pn.usb_msc_ok) {
            osd_set_msg("No SD or USB storage ready.");
        } else if (blk_save_floppy_as(drv, (uint8_t)dev, 0u, g_txt_buf) == 0) {
            osd_set_msg("Saved floppy and bound write-back.");
        } else {
            osd_set_msg("Save failed (bad name or full).");
        }
        g_osd_page = OSD_PAGE_DISKS;
    } else if (purpose == TXT_FMT_LABEL) {
        str_cp(g_fmt_label, g_txt_buf, sizeof(g_fmt_label));
        char l1[64], l2[64];
        uint32_t p = app_str(l1, 0u, sizeof(l1), "FORMAT ");
        p = app_str(l1, p, sizeof(l1), g_fmt_dev == FAT_DEV_SD ? "MICROSD " : "USB ");
        p = app_str(l1, p, sizeof(l1), g_fmt_fat32 ? "FAT32 (" : "FAT16 (");
        p = app_u32(l1, p, sizeof(l1), (g_fmt_dev == FAT_DEV_SD ? sd_card_get_sectors() : usb_msc_get_sectors()) >> 11);
        (void)app_str(l1, p, sizeof(l1), " MB)");
        p = app_str(l2, 0u, sizeof(l2), "Label: ");
        p = app_str(l2, p, sizeof(l2), g_fmt_label[0] ? g_fmt_label : "(NONE)");
        (void)app_str(l2, p, sizeof(l2), " - ALL DATA WILL BE ERASED!");
        open_confirm(CFM_FMT_STEP1, OSD_PAGE_FORMAT, l1, l2);
        return;
    } else if (purpose == TXT_NEW_IMG) {
        fat_vol_t vol;
        if (fat_mount(&vol, g_new_img_dev) != 0) {
            osd_set_msg("Target storage device not ready.");
        } else {
            const new_img_preset_t *pr = &k_new_img_presets[g_new_img_preset];
            osd_draw_chrome("Creating Disk Image...", g_txt_buf, "Please wait...");
            osd_commit();
            int rc = fat_create_disk_image(&vol, g_new_img_dir, g_txt_buf,
                                           pr->sectors, pr->img_type, osd_progress_cb, 0);
            osd_set_msg(rc == 0 ? "Created disk image." : "Create image failed (full/bad name).");
        }
        if (g_new_img_ret_page == OSD_PAGE_FM)
            browse_refresh();
        g_osd_page = g_new_img_ret_page;
        g_osd_cursor = 0u; g_osd_scroll = 0u;
        return;
    } else {
        g_osd_page = ret;
    }
    g_osd_cursor = 0u;
}

static void osd_submit_confirm(void)
{
    if (g_osd_cursor == 0u) {
        osd_set_msg("Cancelled.");
        g_osd_page = g_cfm_ret_page;
        g_osd_cursor = 0u;
        return;
    }
    if (g_cfm_purpose == CFM_DELETE) {
        if (fat_delete(&g_act_src_vol, g_act_src_dir, g_act_ent.name) == 0)
            osd_set_msg("Deleted.");
        else
            osd_set_msg("Delete failed (dir not empty?).");
        browse_refresh();
        g_osd_page = OSD_PAGE_FM;
        g_osd_cursor = 0u;
    } else if (g_cfm_purpose == CFM_FMT_STEP1) {
        open_confirm(CFM_FMT_STEP2, OSD_PAGE_FORMAT,
                     "FINAL WARNING: ERASE AND FORMAT NOW?",
                     "Mounted images on this device will be flushed first.");
    } else if (g_cfm_purpose == CFM_FMT_STEP2) {
        blk_detach_dev_writeback((uint8_t)g_fmt_dev);
        osd_draw_chrome("Formatting Storage...",
                        g_fmt_dev == FAT_DEV_SD ? "Writing MicroSD filesystem" : "Writing USB filesystem",
                        "Please wait...");
        osd_commit();
        int rc = fat_format_volume(g_fmt_dev, g_fmt_fat32, g_fmt_label, osd_progress_cb);
        osd_set_msg(rc == 0 ? "Format complete." : "Format failed.");
        g_osd_page = OSD_PAGE_FORMAT;
        g_osd_cursor = 0u;
    }
}

static void osd_handle_lr(int8_t dir)
{
    if (g_osd_page == OSD_PAGE_AUDIO) {
        if (g_osd_cursor == 0u) {
            audio_step((int8_t)(-dir));
            osd_set_msg("Volume adjusted.");
        } else if (g_osd_cursor == 1u) {
            audio_toggle_mute();
            osd_set_msg(g_pn.audio_mute ? "Audio muted." : "Audio unmuted.");
        }
    } else if (g_osd_page == OSD_PAGE_SETTINGS) {
        if (g_osd_cursor == 0u && g_pn.bios_count > 1u) {
            int s = ((int)g_pn.bios_slot + dir + g_pn.bios_count) % g_pn.bios_count;
            blk_flush_all();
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
            osd_set_msg(g_pn.ramdisk_mode ? "RAMDisk set 1x64M." : "RAMDisk set 2x32M.");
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
    } else if (g_osd_page == OSD_PAGE_FM && dir > 0) {
        uint16_t hdr = 4u;
        uint16_t base = (uint16_t)(hdr + (g_dir_depth > 0u ? 1u : 0u));
        if (g_osd_cursor >= base && (uint16_t)(g_osd_cursor - base) < g_dir_count) {
            g_act_ent     = g_dir_ents[g_osd_cursor - base];
            g_act_src_dev = g_browse_dev;
            g_act_src_dir = g_dir_stack[g_dir_depth];
            g_act_src_vol = g_browse_vol;
            g_osd_page    = OSD_PAGE_FM_ACTION;
            g_osd_cursor  = 0u;
        }
    }
}

static void osd_handle_enter(void)
{
    osd_set_msg("");
    if (g_osd_page == OSD_PAGE_MAIN) {
        switch (g_osd_cursor) {
            case 0u: g_osd_page = OSD_PAGE_DISKS; g_osd_cursor = 0u; break;
            case 1u: browse_open(BROWSE_TGT_DRVA, 1u); break;
            case 2u: g_osd_page = OSD_PAGE_FORMAT; g_osd_cursor = 0u; break;
            case 3u: g_osd_page = OSD_PAGE_AUDIO; g_osd_cursor = 0u; break;
            case 4u: g_osd_page = OSD_PAGE_SETTINGS; g_osd_cursor = 0u; break;
            case 5u: rtc_load_from_hw(); g_osd_page = OSD_PAGE_RTC_NVRAM; g_osd_cursor = 0u; break;
            case 6u: g_osd_page = OSD_PAGE_CPU_MON; g_osd_cursor = 0u; g_last_mon_us = SYS_TIME_LO; break;
            case 7u: g_osd_page = OSD_PAGE_NET_INFO; g_osd_cursor = 0u; break;
            case 8u: spi_save_nvram_and_cfg(); osd_set_msg("Saved PNCF v2 config and NVRAM."); break;
            case 9u: blk_flush_all(); nmb_reset_pulse(); osd_set_msg("Flushed and reset Nimbus."); break;
            default: break;
        }
    } else if (g_osd_page == OSD_PAGE_DISKS) {
        switch (g_osd_cursor) {
            case 0u: browse_open(BROWSE_TGT_DRVA, 0u); break;
            case 1u: blk_eject_floppy(0u); osd_set_msg("Drive A flushed and ejected."); break;
            case 2u: g_pn.drv_wp[0] ^= 1u; nmb_apply_ctrl(); osd_set_msg(g_pn.drv_wp[0] ? "Drive A WP ON." : "Drive A WP OFF."); break;
            case 3u: blk_create_blank_floppy(0u); osd_set_msg("Created blank 720K FAT12 on A:."); break;
            case 4u:
                if (!g_pn.drv_present[0]) osd_set_msg("Drive A is empty.");
                else open_text_input(TXT_SAVE_A, OSD_PAGE_DISKS, "Save Drive A As .IMG", "Filename (max 48 chars, root of SD/USB):", g_pn.drv_a_name[0] ? g_pn.drv_a_name : "DRVA.IMG", 48u);
                break;
            case 5u: browse_open(BROWSE_TGT_DRVB, 0u); break;
            case 6u: blk_eject_floppy(1u); osd_set_msg("Drive B flushed and ejected."); break;
            case 7u: g_pn.drv_wp[1] ^= 1u; nmb_apply_ctrl(); osd_set_msg(g_pn.drv_wp[1] ? "Drive B WP ON." : "Drive B WP OFF."); break;
            case 8u: blk_create_blank_floppy(1u); osd_set_msg("Created blank 720K FAT12 on B:."); break;
            case 9u:
                if (!g_pn.drv_present[1]) osd_set_msg("Drive B is empty.");
                else open_text_input(TXT_SAVE_B, OSD_PAGE_DISKS, "Save Drive B As .IMG", "Filename (max 48 chars, root of SD/USB):", g_pn.drv_b_name[0] ? g_pn.drv_b_name : "DRVB.IMG", 48u);
                break;
            case 10u: browse_open(BROWSE_TGT_SASI, 0u); break;
            case 11u:
                blk_ramdisk_set_mode(g_pn.ramdisk_mode ^ 1u);
                g_pn.sasi_name[0] = '\0';
                osd_set_msg(g_pn.ramdisk_mode ? "RAMDisk set 1x64M." : "RAMDisk set 2x32M.");
                break;
            case 12u: browse_open(BROWSE_TGT_BIOS, 0u); break;
            case 13u:
                blk_flush_all();
                osd_set_msg("All dirty disks flushed.");
                break;
            case 14u:
                g_new_img_dev      = g_pn.sd_ok ? FAT_DEV_SD : FAT_DEV_USB;
                g_new_img_dir      = 0u;
                g_new_img_ret_page = OSD_PAGE_DISKS;
                str_cp(g_new_img_path, "/", sizeof(g_new_img_path));
                g_osd_page   = OSD_PAGE_NEW_IMG;
                g_osd_cursor = 1u;
                g_osd_scroll = 0u;
                break;
            default: break;
        }
    } else if (g_osd_page == OSD_PAGE_BROWSE || g_osd_page == OSD_PAGE_FM) {
        uint16_t hdr = g_browse_fm ? 4u : 2u;
        if (g_osd_cursor == 0u) {
            g_browse_dev = (g_browse_dev == FAT_DEV_SD) ? FAT_DEV_USB : FAT_DEV_SD;
            g_dir_depth = 0u; g_dir_stack[0] = 0u; str_cp(g_dir_names[0], "/", FAT_MAX_NAME);
            g_osd_cursor = 0u; g_osd_scroll = 0u;
            browse_refresh();
        } else if (g_osd_cursor == 1u) {
            if (g_browse_dev == FAT_DEV_SD) sd_card_rescan();
            browse_refresh();
            if (g_browse_ok) osd_set_msg("Rescanned media.");
        } else if (g_browse_fm && g_osd_cursor == 2u) {
            if (!g_browse_ok) osd_set_msg("No mounted FAT volume.");
            else open_text_input(TXT_MKDIR, OSD_PAGE_FM, "New Folder", "Folder name (max 48 chars):", "", 48u);
        } else if (g_browse_fm && g_osd_cursor == 3u) {
            if (!g_browse_ok) osd_set_msg("No mounted FAT volume.");
            else {
                g_new_img_dev      = g_browse_dev;
                g_new_img_dir      = g_dir_stack[g_dir_depth];
                g_new_img_ret_page = OSD_PAGE_FM;
                build_path_tail(g_new_img_path, sizeof(g_new_img_path), "", g_dir_names, g_dir_depth, 48u);
                g_osd_page   = OSD_PAGE_NEW_IMG;
                g_osd_cursor = 1u;
                g_osd_scroll = 0u;
            }
        } else if (g_dir_depth > 0u && g_osd_cursor == hdr) {
            --g_dir_depth; g_osd_cursor = 0u; g_osd_scroll = 0u;
            browse_refresh();
        } else {
            uint16_t ei = (uint16_t)(g_osd_cursor - hdr - (g_dir_depth > 0u ? 1u : 0u));
            if (ei < g_dir_count) {
                const fat_dirent_t *ent = &g_dir_ents[ei];
                if (ent->attr & 0x10u) {
                    if (g_dir_depth + 1u < BROWSE_MAX_DEPTH) {
                        ++g_dir_depth;
                        g_dir_stack[g_dir_depth] = ent->first_clus;
                        str_cp(g_dir_names[g_dir_depth], ent->name, FAT_MAX_NAME);
                        g_osd_cursor = 0u; g_osd_scroll = 0u;
                        browse_refresh();
                    }
                } else if (g_browse_fm) {
                    g_act_ent     = *ent;
                    g_act_src_dev = g_browse_dev;
                    g_act_src_dir = g_dir_stack[g_dir_depth];
                    g_act_src_vol = g_browse_vol;
                    g_osd_page    = OSD_PAGE_FM_ACTION;
                    g_osd_cursor  = 0u;
                } else {
                    mount_entry_to_slot(&g_browse_vol, g_browse_dev, ent, g_browse_tgt);
                }
            }
        }
    } else if (g_osd_page == OSD_PAGE_FM_ACTION) {
        if (g_act_ent.attr & 0x10u) {
            if (g_osd_cursor == 0u) {
                if (g_dir_depth + 1u < BROWSE_MAX_DEPTH) {
                    ++g_dir_depth;
                    g_dir_stack[g_dir_depth] = g_act_ent.first_clus;
                    str_cp(g_dir_names[g_dir_depth], g_act_ent.name, FAT_MAX_NAME);
                    g_osd_cursor = 0u; g_osd_scroll = 0u;
                    browse_refresh();
                }
                g_osd_page = OSD_PAGE_FM;
            } else if (g_osd_cursor == 1u) {
                open_text_input(TXT_RENAME, OSD_PAGE_FM_ACTION, "Rename Folder", "New name (max 48 chars):", g_act_ent.name, 48u);
            } else if (g_osd_cursor == 2u) {
                open_confirm(CFM_DELETE, OSD_PAGE_FM_ACTION, "Delete empty folder?", g_act_ent.name);
            }
        } else {
            switch (g_osd_cursor) {
                case 0u: mount_entry_to_slot(&g_act_src_vol, g_act_src_dev, &g_act_ent, BROWSE_TGT_DRVA); break;
                case 1u: mount_entry_to_slot(&g_act_src_vol, g_act_src_dev, &g_act_ent, BROWSE_TGT_DRVB); break;
                case 2u: mount_entry_to_slot(&g_act_src_vol, g_act_src_dev, &g_act_ent, BROWSE_TGT_SASI); break;
                case 3u: mount_entry_to_slot(&g_act_src_vol, g_act_src_dev, &g_act_ent, BROWSE_TGT_BIOS); break;
                case 4u: open_text_input(TXT_RENAME, OSD_PAGE_FM_ACTION, "Rename File", "New name (max 48 chars):", g_act_ent.name, 48u); break;
                case 5u:
                case 6u:
                    g_dst_dev = (g_osd_cursor == 5u)
                                ? ((g_act_src_dev == FAT_DEV_SD) ? FAT_DEV_USB : FAT_DEV_SD)
                                : g_act_src_dev;
                    g_dst_depth = 0u; g_dst_stack[0] = 0u; str_cp(g_dst_names[0], "/", FAT_MAX_NAME);
                    g_osd_cursor = 0u; g_osd_scroll = 0u;
                    dst_refresh();
                    if (g_dst_ok) g_osd_page = OSD_PAGE_FM_DEST;
                    break;
                case 7u:
                    open_confirm(CFM_DELETE, OSD_PAGE_FM_ACTION, "Delete file permanently?", g_act_ent.name);
                    break;
                default: break;
            }
        }
    } else if (g_osd_page == OSD_PAGE_FM_DEST) {
        if (g_osd_cursor == 0u) {
            osd_draw_chrome("Copying File...", g_act_ent.name, "Please wait...");
            osd_commit();
            int rc = fat_copy_file(&g_act_src_vol, &g_act_ent, &g_dst_vol,
                                   g_dst_stack[g_dst_depth], g_act_ent.name, osd_progress_cb);
            osd_set_msg(rc == 0 ? "Copy complete." : "Copy failed.");
            browse_refresh();
            g_osd_page = OSD_PAGE_FM;
            g_osd_cursor = 0u;
        } else if (g_dst_depth > 0u && g_osd_cursor == 1u) {
            --g_dst_depth; g_osd_cursor = 0u; g_osd_scroll = 0u;
            dst_refresh();
        } else {
            uint16_t want = (uint16_t)(g_osd_cursor - 1u - (g_dst_depth > 0u ? 1u : 0u));
            uint16_t seen = 0u;
            for (uint16_t di = 0u; di < g_dst_count; ++di) {
                if (g_dst_ents[di].attr & 0x10u) {
                    if (seen == want && g_dst_depth + 1u < BROWSE_MAX_DEPTH) {
                        ++g_dst_depth;
                        g_dst_stack[g_dst_depth] = g_dst_ents[di].first_clus;
                        str_cp(g_dst_names[g_dst_depth], g_dst_ents[di].name, FAT_MAX_NAME);
                        g_osd_cursor = 0u; g_osd_scroll = 0u;
                        dst_refresh();
                        break;
                    }
                    ++seen;
                }
            }
        }
    } else if (g_osd_page == OSD_PAGE_NEW_IMG) {
        if (g_osd_cursor == 0u) {
            g_new_img_dev = (g_new_img_dev == FAT_DEV_SD) ? FAT_DEV_USB : FAT_DEV_SD;
            g_new_img_dir = 0u;
            str_cp(g_new_img_path, "/", sizeof(g_new_img_path));
        } else if (g_osd_cursor >= 1u && g_osd_cursor <= 7u) {
            fat_vol_t tmp;
            if (fat_mount(&tmp, g_new_img_dev) != 0) {
                osd_set_msg("Selected storage device not ready.");
            } else {
                g_new_img_preset = (uint8_t)(g_osd_cursor - 1u);
                open_text_input(TXT_NEW_IMG, OSD_PAGE_NEW_IMG, "New Disk Image",
                                "Filename (max 48 chars):",
                                k_new_img_presets[g_new_img_preset].def_name, 48u);
            }
        }
    } else if (g_osd_page == OSD_PAGE_FORMAT) {
        if (g_osd_cursor <= 3u) {
            g_fmt_dev   = (g_osd_cursor < 2u) ? FAT_DEV_SD : FAT_DEV_USB;
            g_fmt_fat32 = ((g_osd_cursor & 1u) == 0u) ? 1u : 0u;
            if ((g_fmt_dev == FAT_DEV_SD && !g_pn.sd_ok) ||
                (g_fmt_dev == FAT_DEV_USB && !g_pn.usb_msc_ok)) {
                osd_set_msg("Selected storage device not ready.");
            } else {
                open_text_input(TXT_FMT_LABEL, OSD_PAGE_FORMAT,
                                "Volume Label", "Enter label (max 11 chars):", "NIMBUS", 11u);
            }
        } else if (g_osd_cursor == 4u) {
            blk_ramdisk_format_all();
            g_pn.sasi_name[0] = '\0';
            osd_set_msg("SASI RAMDisk reformatted.");
        } else if (g_osd_cursor == 5u) {
            sd_card_rescan();
            osd_set_msg(g_pn.sd_ok ? "MicroSD ready." : "No MicroSD detected.");
        }
    } else if (g_osd_page == OSD_PAGE_CONFIRM) {
        osd_submit_confirm();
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
        if (g_osd_cursor < 6u) osd_handle_lr(1);
        else if (g_osd_cursor == 6u) rtc_apply_to_hw();
        else if (g_osd_cursor == 7u) { spi_reset_nvram_defaults(); osd_set_msg("NVRAM reset to defaults."); }
        else if (g_osd_cursor == 8u) { spi_save_nvram_and_cfg(); osd_set_msg("Saved NVRAM to flash."); }
    } else if (g_osd_page == OSD_PAGE_NET_INFO) {
        osd_go_back();
    }
}

/* ------------------------------------------------------------------------- */
/* Scancode / HID / UART handling                                             */
/* ------------------------------------------------------------------------- */
static char hid_usage_to_input_char(uint8_t usage, uint8_t shift)
{
    if (usage >= 0x04u && usage <= 0x1Du)
        return (char)('A' + (usage - 0x04u));
    if (usage == 0x1Eu) return shift ? '!' : '1';
    if (usage >= 0x1Fu && usage <= 0x25u)
        return (char)('2' + (usage - 0x1Fu));
    if (usage == 0x26u) return shift ? '(' : '9';
    if (usage == 0x27u) return shift ? ')' : '0';
    if (usage == 0x2Du) return shift ? '_' : '-';
    if (usage == 0x2Eu) return shift ? '+' : '=';
    if (usage == 0x2Fu) return '[';
    if (usage == 0x30u) return ']';
    if (usage == 0x35u) return shift ? '~' : 0;
    if (usage == 0x36u) return ',';
    if (usage == 0x37u) return '.';
    if (usage == 0x2Cu) return ' ';
    return 0;
}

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
    if (!xt) return;
    if (need_shift) NMB_KBD_PUSH = 0x2Au;
    NMB_KBD_PUSH = xt;
    NMB_KBD_PUSH = (uint32_t)(xt | 0x80u);
    if (need_shift) NMB_KBD_PUSH = 0xAAu;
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
    if (usage < 58u) return lut_main[usage];
    if (usage >= 0x3Au && usage <= 0x43u) return (uint8_t)(0x3Bu + (usage - 0x3Au));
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
        if (g_kvm_held[i] == xt) return;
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
    if (usage == 0x7Fu || (shift && usage == 0x43u)) {
        if (down) { audio_toggle_mute(); if (g_pn.osd_visible) kvm_osd_redraw(); }
        return 1u;
    }
    if (usage == 0x81u || (shift && usage == 0x44u)) {
        if (down) { audio_step(1); if (g_pn.osd_visible) kvm_osd_redraw(); }
        return 1u;
    }
    if (usage == 0x80u || (shift && usage == 0x45u)) {
        if (down) { audio_step(-1); if (g_pn.osd_visible) kvm_osd_redraw(); }
        return 1u;
    }
    if (usage == 0x45u) {
        if (down) kvm_osd_exec_cmd('m');
        return 1u;
    }

    if (!g_pn.osd_visible)
        return 0u;

    if (down) {
        /* Modal text input captures ASCII directly */
        if (g_osd_page == OSD_PAGE_TEXT_INPUT) {
            if (usage == 0x29u) {
                osd_go_back();
            } else if (usage == 0x28u || usage == 0x58u) {
                osd_submit_text();
            } else if (usage == 0x2Au && g_txt_len > 0u) {
                g_txt_buf[--g_txt_len] = '\0';
            } else if (g_txt_len < g_txt_max_len) {
                char ch = hid_usage_to_input_char(usage, shift);
                if (ch != 0) {
                    g_txt_buf[g_txt_len++] = ch;
                    g_txt_buf[g_txt_len] = '\0';
                }
            }
            if (g_pn.osd_visible) kvm_osd_redraw();
            return 1u;
        }

        uint8_t count = page_item_count();
        switch (usage) {
            case 0x29u: osd_go_back(); break;
            case 0x52u:
                if (g_osd_page == OSD_PAGE_CPU_MON) { if (g_mon_addr >= 0x80u) g_mon_addr -= 0x80u; }
                else if (count > 0u) g_osd_cursor = (uint8_t)((g_osd_cursor + count - 1u) % count);
                break;
            case 0x51u:
                if (g_osd_page == OSD_PAGE_CPU_MON) { if (g_mon_addr + 0x100u < 0x190000u) g_mon_addr += 0x80u; }
                else if (count > 0u) g_osd_cursor = (uint8_t)((g_osd_cursor + 1u) % count);
                break;
            case 0x4Bu:
                if (g_osd_page == OSD_PAGE_CPU_MON) g_mon_addr = (g_mon_addr >= 0x1000u) ? (g_mon_addr - 0x1000u) : 0u;
                else g_osd_cursor = (g_osd_cursor >= 8u) ? (uint8_t)(g_osd_cursor - 8u) : 0u;
                break;
            case 0x4Eu:
                if (g_osd_page == OSD_PAGE_CPU_MON) { if (g_mon_addr + 0x1000u < 0x18FF00u) g_mon_addr += 0x1000u; }
                else if (count > 0u) { uint8_t n = (uint8_t)(g_osd_cursor + 8u); g_osd_cursor = (n < count) ? n : (uint8_t)(count - 1u); }
                break;
            case 0x4Au:
                if (g_osd_page == OSD_PAGE_CPU_MON) g_mon_addr = 0u;
                else g_osd_cursor = 0u;
                break;
            case 0x4Du:
                if (g_osd_page == OSD_PAGE_CPU_MON) g_mon_addr = 0x180000u;
                else if (count > 0u) g_osd_cursor = (uint8_t)(count - 1u);
                break;
            case 0x50u: osd_handle_lr(-1); break;
            case 0x4Fu:
            case 0x2Cu: /* Right / Space triggers action on FM dirs */
                osd_handle_lr(1);
                break;
            case 0x28u:
            case 0x58u: osd_handle_enter(); break;
            case 0x2Bu: /* TAB */
                if (g_osd_page == OSD_PAGE_BROWSE || g_osd_page == OSD_PAGE_FM) {
                    g_browse_dev = (g_browse_dev == FAT_DEV_SD) ? FAT_DEV_USB : FAT_DEV_SD;
                    g_dir_depth = 0u; g_dir_stack[0] = 0u; str_cp(g_dir_names[0], "/", FAT_MAX_NAME);
                    g_osd_cursor = 0u; g_osd_scroll = 0u;
                    browse_refresh();
                } else if (g_osd_page == OSD_PAGE_NEW_IMG) {
                    g_new_img_dev = (g_new_img_dev == FAT_DEV_SD) ? FAT_DEV_USB : FAT_DEV_SD;
                    g_new_img_dir = 0u;
                    str_cp(g_new_img_path, "/", sizeof(g_new_img_path));
                }
                break;
            case 0x10u: kvm_osd_exec_cmd('m'); return 1u;
            default:    break;
        }
        if (g_pn.osd_visible) kvm_osd_redraw();
    }
    return 1u;
}

static void kvm_dispatch_packet(const uint8_t pkt[7])
{
    uint8_t type = pkt[1], d0 = pkt[2], d1 = pkt[3], d2 = pkt[4], d3 = pkt[5];

    if (type == UART_KVM_PKT_ABS) {
        uint16_t x = (uint16_t)(((uint16_t)d0 << 8) | d1);
        uint16_t y = (uint16_t)(((uint16_t)(d2 & 0x7Fu) << 8) | d3);
        uint8_t  btn = (uint8_t)((d2 >> 7) & 1u);
        int16_t  nx = (int16_t)(x >> 1);
        int16_t  ny = (int16_t)((y >= 12u ? (uint16_t)(y - 12u) : 0u) >> 2);
        if (nx > 639) nx = 639;
        if (ny > 249) ny = 249;
        if (!g_kvm_abs_valid) {
            g_kvm_last_nx = nx; g_kvm_last_ny = ny; g_kvm_abs_valid = 1u;
            kvm_emit_mouse(0, 0, btn);
            return;
        }
        int32_t dx = (int32_t)nx - (int32_t)g_kvm_last_nx;
        int32_t dy = (int32_t)ny - (int32_t)g_kvm_last_ny;
        g_kvm_last_nx = nx; g_kvm_last_ny = ny;
        if (dx == 0 && dy == 0) { kvm_emit_mouse(0, 0, btn); return; }
        while (dx != 0 || dy != 0) {
            int8_t cx = (dx > 127) ? 127 : (dx < -127) ? -127 : (int8_t)dx;
            int8_t cy = (dy > 127) ? 127 : (dy < -127) ? -127 : (int8_t)dy;
            kvm_emit_mouse(cx, cy, btn);
            dx -= cx; dy -= cy;
        }
        return;
    }

    if (type == UART_KVM_PKT_REL) {
        kvm_emit_mouse((int8_t)d0, (int8_t)d1, (uint8_t)(d2 & 7u));
        return;
    }

    if (type == UART_KVM_PKT_KEY) {
        uint8_t usage = d0, down = (uint8_t)(d1 & 1u);
        if (kvm_osd_handle_hid_key(usage, down, 0u)) return;
        uint8_t xt = hid_usage_to_xt(usage);
        if (!xt) return;
        if (down) { kvm_held_add(xt); NMB_KBD_PUSH = xt; }
        else { kvm_held_remove(xt); NMB_KBD_PUSH = (uint32_t)(xt | 0x80u); }
        return;
    }

    if (type == UART_KVM_PKT_CTRL) {
        if (d0 == UART_KVM_CTRL_REL) kvm_release_all();
        else if (d0 == UART_KVM_CTRL_PWR) { blk_flush_all(); nmb_reset_pulse(); uart_puts("[KVM] Reset\n"); }
    }
}

static void kvm_osd_exec_cmd(uint8_t c)
{
    if (c == 'm') {
        g_pn.osd_visible ^= 1u;
        if (g_pn.osd_visible) {
            kvm_release_all();
            g_osd_page = OSD_PAGE_MAIN;
            g_osd_cursor = 0u; g_osd_scroll = 0u;
            osd_set_msg("");
            kvm_osd_redraw();
        }
        nmb_apply_ctrl();
        uart_puts(g_pn.osd_visible ? "[OSD] ON\n" : "[OSD] OFF\n");
    } else if (c == '1' || c == '2' || c == '3') {
        uint8_t slot = (uint8_t)(c - '1');
        blk_flush_all();
        if (spi_load_bios_slot(slot) == 0) {
            nmb_reset_pulse();
            kvm_osd_redraw();
        }
    } else if (c == 't') {
        g_pn.pace_8mhz ^= 1u; nmb_apply_ctrl(); kvm_osd_redraw();
        uart_puts(g_pn.pace_8mhz ? "[CPU] 8MHz\n" : "[CPU] Turbo\n");
    } else if (c == 'd') {
        blk_ramdisk_set_mode(g_pn.ramdisk_mode ^ 1u); kvm_osd_redraw();
        uart_puts(g_pn.ramdisk_mode ? "[DSK] 1x64M\n" : "[DSK] 2x32M\n");
    } else if (c == 'f') {
        g_pn.fpu_en ^= 1u; nmb_apply_ctrl(); kvm_osd_redraw();
        uart_puts(g_pn.fpu_en ? "[FPU] ON\n" : "[FPU] OFF\n");
    } else if (c == 'u') {
        g_pn.util_en ^= 1u; nmb_apply_ctrl(); kvm_osd_redraw();
        uart_puts(g_pn.util_en ? "[UTIL] ON\n" : "[UTIL] OFF\n");
    } else if (c == 's') {
        spi_save_nvram_and_cfg();
    } else if (c == 'w') {
        blk_flush_all();
        uart_puts("[WB] Flushed all\n");
    } else if (c == 'U') {
        usb_host_init_and_scan();
        kvm_osd_redraw();
    } else if (c == 'r') {
        blk_flush_all();
        nmb_reset_pulse();
        uart_puts("[CPU] Reset\n");
    } else if (c == '+') {
        audio_step(-1); kvm_osd_redraw();
    } else if (c == '-') {
        audio_step(1); kvm_osd_redraw();
    } else if (c == 'a') {
        audio_toggle_mute(); kvm_osd_redraw();
    } else if (c == '~') {
        kvm_inject_xt(0x29u, 1u);
    } else if (c == '?') {
        uart_puts("[STAT] CS:IP=0x"); uart_puthex(NMB_DBG_CSIP);
        uart_puts(" IP="); uart_put_ip(g_pn.ip);
        uart_puts(" DRV_A="); uart_putc(g_pn.drv_present[0] ? '1' : '0');
        uart_puts(" BIOS="); uart_putc((char)('0' + g_pn.bios_slot));
        uart_puts(" VOL="); uart_putc(g_pn.audio_mute ? 'M' : (char)('0' + ((16u - g_pn.audio_atten) >> 1)));
        uart_puts("\n");
    }
}

static void kvm_handle_ascii(uint8_t c)
{
    if (!g_uart_esc) {
        if (c == '~') { g_uart_esc = 1u; return; }
        uint8_t need_shift = 0u;
        kvm_inject_xt(ascii_to_xt(c, &need_shift), need_shift);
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
            kvm_osd_redraw();
        }
    } else if (g_pn.osd_visible && (g_osd_page == OSD_PAGE_DISKS || g_osd_page == OSD_PAGE_MAIN)) {
        if (blk_load_percent(0u) < 100u || blk_load_percent(1u) < 100u || blk_load_percent(2u) < 100u) {
            uint32_t now = SYS_TIME_LO;
            if ((uint32_t)(now - g_last_mon_us) >= 250000u) {
                g_last_mon_us = now;
                kvm_osd_redraw();
            }
        }
    }

    for (uint8_t n = 0u; n < 64u; ++n) {
        int ch = uart_getc_nb();
        if (ch < 0) break;
        uint8_t b = (uint8_t)ch;

        if (g_kvm_pos == 0u) {
            if (b == UART_KVM_SYNC) { g_kvm_buf[0] = b; g_kvm_pos = 1u; }
            else kvm_handle_ascii(b);
            continue;
        }
        g_kvm_buf[g_kvm_pos++] = b;
        if (g_kvm_pos < 7u) continue;

        uint8_t chk = (uint8_t)(g_kvm_buf[1] ^ g_kvm_buf[2] ^ g_kvm_buf[3] ^ g_kvm_buf[4] ^ g_kvm_buf[5]);
        if (chk == g_kvm_buf[6] && g_kvm_buf[1] >= UART_KVM_PKT_ABS && g_kvm_buf[1] <= UART_KVM_PKT_CTRL) {
            g_kvm_pos = 0u;
            kvm_dispatch_packet(g_kvm_buf);
            continue;
        }
        uint8_t shift = 7u;
        for (uint8_t i = 1u; i < 7u; ++i) {
            if (g_kvm_buf[i] == UART_KVM_SYNC) { shift = i; break; }
        }
        if (shift < 7u) {
            uint8_t rem = (uint8_t)(7u - shift);
            for (uint8_t i = 0u; i < rem; ++i) g_kvm_buf[i] = g_kvm_buf[i + shift];
            g_kvm_pos = rem;
        } else {
            g_kvm_pos = 0u;
        }
    }

    for (uint8_t n = 0u; n < 64u; ++n) {
        int ch = console_rx_pop();
        if (ch < 0) break;
        kvm_handle_ascii((uint8_t)ch);
    }
}
