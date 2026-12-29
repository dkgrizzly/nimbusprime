/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Stage-1 Bootloader (2 KB in 8 KB boot_sram)
 *   1. Configures UART (115200 @ 25.000 MHz) & prints "[TP20K-BOOT] "
 *   2. Waits for QuickDDR3 calibration & runs 4-word scratch test at 0x801F_F000
 *   3. Loads PNFW Stage-2 control firmware from SPI flash 0x1C0000 -> DDR3 0x8019_0000
 *   4. Verifies FNV-1a checksum, issues fence.i, and jumps to 0x8019_0000 */

#include <stdint.h>

#define REG32(a)      (*(volatile uint32_t *)(uintptr_t)(a))

#define SYS_STAT      REG32(0x10000004u)
#define SYS_MEM_DONE  (1u << 1)

#define GPIO_OUT      REG32(0x10001000u)
#define UART_DATA     REG32(0x10001010u)
#define UART_STAT     REG32(0x10001014u)
#define UART_BAUD     REG32(0x10001018u)

#define SPI_CTRL      REG32(0x10002000u)
#define SPI_STAT      REG32(0x10002004u)
#define SPI_TX        REG32(0x10002008u)

#define PNFW_MAGIC    0x504E4657u /* "PNFW" */
#define PNFW_SPI_OFF  0x001C0000u
#define PNFW_DST_ADDR 0x80190000u
#define PNFW_MAX_LEN  0x0003FFE0u
#define DDR3_CAL_SCR  0x801FF000u

static void u_putc(char c)
{
    while ((UART_STAT & 1u) != 0u) {
    }
    UART_DATA = (uint32_t)(uint8_t)c;
}

static void u_puts(const char *s)
{
    while (*s) {
        if (*s == '\n') u_putc('\r');
        u_putc(*s++);
    }
}

static uint8_t spi_xfer(uint8_t b)
{
    SPI_TX = b;
    while ((SPI_STAT & 1u) != 0u) {
    }
    return (uint8_t)(SPI_TX & 0xFFu);
}

static void spi_read(uint32_t addr, uint8_t *dst, uint32_t len)
{
    SPI_CTRL = 1u; /* CS asserted */
    spi_xfer(0x03u);
    spi_xfer((uint8_t)(addr >> 16));
    spi_xfer((uint8_t)(addr >> 8));
    spi_xfer((uint8_t)(addr));
    for (uint32_t i = 0u; i < len; ++i)
        dst[i] = spi_xfer(0xFFu);
    SPI_CTRL = 0u;
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t fnv1a_32(uint32_t addr, uint32_t len)
{
    uint32_t h = 0x811C9DC5u;
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)addr;
    for (uint32_t i = 0u; i < len; ++i) {
        h ^= p[i];
        h += (h << 1) + (h << 4) + (h << 7) + (h << 8) + (h << 24);
    }
    return h;
}

static void ddr3_wait_and_test(void)
{
    while ((SYS_STAT & SYS_MEM_DONE) == 0u) {
    }
    static const uint32_t pat[4] = {
        0xA55A1234u, 0x5AA5F00Du, 0xDEADBEEFu, 0xCAFEBABEu
    };
    for (uint32_t i = 0u; i < 4u; ++i)
        REG32(DDR3_CAL_SCR + (i << 2)) = pat[i];
    for (uint32_t i = 0u; i < 4u; ++i) {
        if (REG32(DDR3_CAL_SCR + (i << 2)) != pat[i]) {
            u_puts("DDR3 FAIL\n");
            GPIO_OUT = (1u << 0);
            for (;;) { }
        }
    }
    u_puts("DDR3 OK ");
}

void boot_main(void)
{
    GPIO_OUT  = (1u << 2); /* Blue LED ON */
    UART_BAUD = 155u;      /* 18.000 MHz / 156 = 115385 baud */
    u_puts("\n[TP20K-BOOT] ");

    ddr3_wait_and_test();

    uint8_t hdr[16];
    spi_read(PNFW_SPI_OFF, hdr, 16u);
    uint32_t magic = rd_le32(hdr + 0u);
    uint32_t len   = rd_le32(hdr + 4u);
    uint32_t sum   = rd_le32(hdr + 8u);

    if (magic != PNFW_MAGIC || len == 0u || len > PNFW_MAX_LEN) {
        u_puts("BAD PNFW\n");
        GPIO_OUT = (1u << 0);
        for (;;) { }
    }

    uint32_t off = 0u;
    SPI_CTRL = 1u;
    spi_xfer(0x03u);
    spi_xfer((uint8_t)((PNFW_SPI_OFF + 16u) >> 16));
    spi_xfer((uint8_t)((PNFW_SPI_OFF + 16u) >> 8));
    spi_xfer((uint8_t)(PNFW_SPI_OFF + 16u));
    while (off < len) {
        uint32_t w = 0u;
        for (uint32_t b = 0u; b < 4u; ++b) {
            uint8_t v = (off + b < len) ? spi_xfer(0xFFu) : 0u;
            w |= ((uint32_t)v << (b * 8u));
        }
        REG32(PNFW_DST_ADDR + off) = w;
        off += 4u;
    }
    SPI_CTRL = 0u;

    if (fnv1a_32(PNFW_DST_ADDR, len) != sum) {
        u_puts("BAD SUM\n");
        GPIO_OUT = (1u << 0);
        for (;;) { }
    }

    asm volatile("fence.i" ::: "memory");
    u_puts("OK -> 0x80190000\n");

    void (*entry)(void) = (void (*)(void))(uintptr_t)PNFW_DST_ADDR;
    entry();
    for (;;) { }
}
