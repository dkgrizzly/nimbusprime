/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Board Init (Tang Primer 20K Dock: 25 MHz SoC, 128 MB DDR3, PT8211 DAC, HDMI) */

#include "regs.h"

#define CON_RX_CAP 64u

static uint32_t g_con_tx_seq = 0u;
static uint8_t  g_con_tx_ring[CON_TX_CAP];
static uint8_t  g_con_rx_buf[CON_RX_CAP];
static uint8_t  g_con_rx_head = 0u;
static uint8_t  g_con_rx_tail = 0u;

void delay_us(uint32_t us)
{
    uint32_t t0 = SYS_TIME_LO;
    while ((uint32_t)(SYS_TIME_LO - t0) < us) {
    }
}

void uart_putc(char c)
{
    while ((UART_STAT & UART_TX_FULL) != 0u) {
    }
    UART_DATA = (uint32_t)(uint8_t)c;
    uint32_t idx = g_con_tx_seq & (CON_TX_CAP - 1u);
    g_con_tx_ring[idx] = (uint8_t)c;
    g_con_tx_seq++;
}

uint32_t console_tx_seq(void)
{
    return g_con_tx_seq;
}

uint16_t console_tx_read(uint32_t since, uint8_t *dst, uint16_t max_len, uint32_t *next_seq_out)
{
    uint32_t seq = g_con_tx_seq;
    uint32_t avail = (seq < CON_TX_CAP) ? seq : CON_TX_CAP;
    uint32_t oldest = seq - avail;
    uint32_t diff = seq - since;
    uint32_t start = (diff > avail) ? oldest : since;
    uint32_t rem = seq - start;
    uint16_t n = (rem > max_len) ? max_len : (uint16_t)rem;

    for (uint16_t i = 0u; i < n; ++i) {
        uint32_t idx = (start + i) & (CON_TX_CAP - 1u);
        dst[i] = g_con_tx_ring[idx];
    }
    if (next_seq_out)
        *next_seq_out = start + n;
    return n;
}

void console_rx_push(uint8_t b)
{
    uint8_t next = (uint8_t)((g_con_rx_head + 1u) & (CON_RX_CAP - 1u));
    if (next != g_con_rx_tail) {
        g_con_rx_buf[g_con_rx_head] = b;
        g_con_rx_head = next;
    }
}

int console_rx_pop(void)
{
    if (g_con_rx_tail == g_con_rx_head)
        return -1;
    uint8_t b = g_con_rx_buf[g_con_rx_tail];
    g_con_rx_tail = (uint8_t)((g_con_rx_tail + 1u) & (CON_RX_CAP - 1u));
    return (int)b;
}

void uart_puts(const char *s)
{
    while (*s) {
        if (*s == '\n')
            uart_putc('\r');
        uart_putc(*s++);
    }
}

void uart_puthex(uint32_t v)
{
    static const char hex[16] = "0123456789ABCDEF";
    for (int i = 7; i >= 0; --i)
        uart_putc(hex[(v >> (i * 4)) & 0xFu]);
}

int uart_getc_nb(void)
{
    if ((UART_STAT & UART_RX_EMPTY) != 0u)
        return -1;
    uint32_t v = UART_DATA;
    if ((v & UART_RX_VALID) == 0u)
        return -1;
    return (int)(v & 0xFFu);
}

void nmb_apply_ctrl(void)
{
    uint32_t c = NMB_CTRL_VID_DYN;
    if (g_pn.pace_8mhz)      c |= NMB_CTRL_PACE_8M;
    if (g_pn.ram_1536k)      c |= NMB_CTRL_RAM_1536;
    if (g_pn.osd_visible)    c |= NMB_CTRL_OSD_EN;
    if (g_pn.drv_present[0]) c |= NMB_CTRL_DRV_A;
    if (g_pn.drv_present[1]) c |= NMB_CTRL_DRV_B;
    if (g_pn.drv_wp[0])      c |= NMB_CTRL_WP_A;
    if (g_pn.drv_wp[1])      c |= NMB_CTRL_WP_B;
    if (g_pn.fpu_en)         c |= NMB_CTRL_FPU_EN;
    if (g_pn.util_en)        c |= NMB_CTRL_UTIL_EN;
    if (g_pn.audio_mute)     c |= NMB_CTRL_AUD_MUTE;
    c |= NMB_CTRL_AUD_ATT(g_pn.audio_atten);
    if ((NMB_CTRL & NMB_CTRL_HOLD_RST) != 0u)
        c |= NMB_CTRL_HOLD_RST;
    NMB_CTRL = c;
}

void nmb_reset_pulse(void)
{
    spi_sync_nvram_from_hw();
    NMB_CTRL |= NMB_CTRL_HOLD_RST;
    delay_us(50u);
    NMB_CTRL &= ~NMB_CTRL_HOLD_RST;
    spi_apply_nvram_to_hw();
}

void board_init_all(void)
{
    GPIO_OUT  = GPIO_LED_B;
    UART_BAUD = UART_BAUD_115200;

    uart_puts("\n=== NimbusPrime TP20K Control Plane (ID=0x");
    uart_puthex(SYS_ID);
    uart_puts(") ===\n");

    while ((SYS_STAT & SYS_STAT_MEM_DONE) == 0u) {
    }
    uart_puts("[DDR3] QuickDDR3 init_done OK\n");

    GPIO_OUT = GPIO_LED_G;
}
