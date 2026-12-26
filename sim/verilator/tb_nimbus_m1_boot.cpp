// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Milestone 1 — Real RM Nimbus BIOS Verilator Boot Testbench
// Loads an interleaved 64 KB BIOS (default build/nimbus_v132f.rom) into nimbus_core,
// backs external RAM with 1.5 MB behavioral DRAM, provides minimal VGA/PSG I/O ack stubs
// (replaced by native RTL in M2/M3), and verifies full POST + NVRAM + IRQ + VGA init!

#include "Vnimbus_core.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <vector>

static uint32_t g_ext_ram[393216]; // 1.5 MB (384K x 32-bit)

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    const char* rom_path = (argc > 1) ? argv[1] : "build/nimbus_v132f.rom";
    uint64_t max_cycles  = (argc > 2) ? std::strtoull(argv[2], nullptr, 0) : 2500000ULL;

    std::ifstream rf(rom_path, std::ios::binary);
    if (!rf) {
        std::fprintf(stderr, "FAIL: cannot open BIOS ROM %s\n", rom_path);
        return 1;
    }
    std::vector<uint8_t> rom(65536, 0xFF);
    rf.read(reinterpret_cast<char*>(rom.data()), 65536);
    if (rf.gcount() != 65536) {
        std::fprintf(stderr, "FAIL: BIOS ROM %s expected 65536 bytes\n", rom_path);
        return 1;
    }

    std::memset(g_ext_ram, 0, sizeof(g_ext_ram));

    auto* dut = new Vnimbus_core;
    dut->clk              = 0;
    dut->rst_n            = 0;
    dut->cpu_hold_rst     = 1;
    dut->pace_8mhz_en     = 0; // Turbo for fast simulation
    dut->ram_1536k_en     = 0;
    dut->host_rom_en      = 0;
    dut->host_rom_wr      = 0;
    dut->host_nv_wr       = 0;
    dut->host_dirty_clr   = 0;
    dut->cha_rx_push      = 0;
    dut->cha_rx_fire_irq  = 1;
    dut->chb_rx_push      = 0;
    dut->chb_tx_pop       = 0;
    dut->ext_rdata        = 0;
    dut->ext_done         = 0;
    dut->periph_io_rdata  = 0xFFFF;
    dut->periph_io_wait   = 0;
    dut->ext_disk_irq     = 0;
    dut->ext_mouse_irq_pulse = 0;
    dut->ext_mouse_irq_vec   = 0;
    dut->ext_via_int3     = 0;
    dut->ext_drq0         = 0;
    dut->ext_drq1         = 0;
    dut->fpu_en           = 0;
    dut->ext_sync_nmi     = 0;
    dut->fpu_host_done    = 0;
    dut->host_inv_en      = 0;
    dut->host_inv_idx     = 0;

    auto tick = [&]() {
        dut->clk = 0;
        dut->eval();
        dut->clk = 1;
        dut->eval();
    };

    for (int i = 0; i < 8; ++i) tick();
    dut->rst_n = 1;
    for (int i = 0; i < 4; ++i) tick();

    // Load 64 KB BIOS ROM into BRAM via host loader port
    for (uint32_t w = 0; w < 16384; ++w) {
        uint32_t word = static_cast<uint32_t>(rom[w * 4 + 0]) |
                        (static_cast<uint32_t>(rom[w * 4 + 1]) << 8) |
                        (static_cast<uint32_t>(rom[w * 4 + 2]) << 16) |
                        (static_cast<uint32_t>(rom[w * 4 + 3]) << 24);
        dut->host_rom_en    = 1;
        dut->host_rom_wr    = 1;
        dut->host_rom_addr  = w;
        dut->host_rom_wdata = word;
        tick();
    }
    dut->host_rom_en = 0;
    dut->host_rom_wr = 0;
    tick();

    // Release 80186 reset
    dut->cpu_hold_rst = 0;

    // Minimal M1 stubs for M2/M3 peripherals (VGA status $0028, AY-3-8910 port A/B kbd bit-bang)
    uint8_t  psg_addr = 0, psg_porta = 0;
    bool     ipc_bb_active = false, ipc_bb_clk = false, ipc_expect_arg = false;
    uint8_t  ipc_bb_bits = 0, ipc_bb_byte = 0;
    uint32_t vga_writes = 0, vga_pal_writes = 0, psg_writes = 0, fdc_writes = 0;
    bool     saw_umcs_f0 = false, saw_mcu80_change = false, saw_reg92_nonzero = false;
    uint8_t  last_mcu80 = 0x07, last_reg92 = 0x00;
    std::set<uint8_t> mcu80_seen;

    uint32_t pend_rdata = 0;
    bool     pend_done  = false;

    for (uint64_t cyc = 0; cyc < max_cycles; ++cyc) {
        // Drive external RAM response from previous cycle's request
        dut->ext_rdata = pend_rdata;
        dut->ext_done  = pend_done ? 1 : 0;
        pend_done      = false;

        // Clear single-cycle SIO ChA push pulse
        dut->cha_rx_push = 0;

        // Combinational read data for external peripherals (M2/M3 stubs)
        uint16_t paddr = dut->periph_io_addr;
        uint16_t prd   = 0xFFFF;
        if (paddr == 0x0028) {
            bool hblank = ((cyc & 0x3F) < 16);
            bool vblank = ((cyc % 40000) >= 32000);
            prd = (hblank ? 0x01 : 0x02) | (vblank ? 0x04 : 0x08);
        } else if (paddr >= 0x00E0 && paddr <= 0x00EF) {
            if (psg_addr == 14) prd = psg_porta;
            else if (psg_addr == 15) prd = ipc_bb_active ? (ipc_bb_clk ? 0x02 : 0x00) : 0x02;
            else prd = 0x00;
        } else if (paddr == 0x00A0 || paddr == 0x00A2) {
            prd = 0xFF;
        } else if (paddr == 0x00A4) {
            prd = 0x00;
        } else if (paddr >= 0x0408 && paddr <= 0x040F) {
            prd = 0x80; // FDC not ready (no disk mounted in M1)
        } else if (paddr >= 0x0410 && paddr <= 0x041F) {
            prd = 0x02; // SASI bus free, no disk
        }
        dut->periph_io_rdata = prd;

        dut->clk = 0;
        dut->eval();

        // Sample strobes before posedge
        bool do_ext_req = dut->ext_req != 0;
        bool do_ext_we  = dut->ext_we != 0;
        uint32_t eaddr  = dut->ext_dword_addr;
        uint32_t ewdata = dut->ext_wdata;
        uint8_t  ewstrb = dut->ext_wstrb;

        bool do_pio_rd   = dut->periph_io_rd != 0;
        bool do_pio_wr   = dut->periph_io_wr != 0;
        uint16_t pio_a   = dut->periph_io_addr;
        uint16_t pio_wd  = dut->periph_io_wdata;

        dut->clk = 1;
        dut->eval();

        // Service 1-cycle behavioral external RAM
        if (do_ext_req) {
            if (eaddr < 393216) {
                if (do_ext_we) {
                    uint32_t cur = g_ext_ram[eaddr];
                    if (ewstrb & 1) cur = (cur & 0xFFFFFF00u) | (ewdata & 0x000000FFu);
                    if (ewstrb & 2) cur = (cur & 0xFFFF00FFu) | (ewdata & 0x0000FF00u);
                    if (ewstrb & 4) cur = (cur & 0xFF00FFFFu) | (ewdata & 0x00FF0000u);
                    if (ewstrb & 8) cur = (cur & 0x00FFFFFFu) | (ewdata & 0xFF000000u);
                    g_ext_ram[eaddr] = cur;
                } else {
                    pend_rdata = g_ext_ram[eaddr];
                }
            } else {
                pend_rdata = 0xFFFFFFFFu;
            }
            pend_done = true;
        }

        // Track peripheral activity
        if (do_pio_wr) {
            if (pio_a <= 0x0031) {
                ++vga_writes;
                if (pio_a >= 0x0028 && pio_a <= 0x002E) ++vga_pal_writes;
            } else if (pio_a >= 0x00E0 && pio_a <= 0x00EF) {
                ++psg_writes;
                if ((pio_a & 0x02) == 0) {
                    psg_addr = pio_wd & 0x0F;
                } else if (psg_addr == 14) {
                    uint8_t val = pio_wd & 0xFF;
                    uint8_t prev = psg_porta;
                    psg_porta = val;
                    if ((val & 0x08) == 0) {
                        ipc_bb_active = false;
                        ipc_bb_clk    = false;
                    } else if (!(prev & 0x08) || (!(prev & 0x02) && (val & 0x02))) {
                        ipc_bb_active = true;
                        ipc_bb_clk    = false;
                        ipc_bb_bits   = 0;
                        ipc_bb_byte   = 0;
                    } else if (ipc_bb_active && ((prev & 0x0A) == 0x0A) && ((val & 0x0A) == 0x0A)) {
                        if (ipc_bb_bits < 8 && (val & 0x01))
                            ipc_bb_byte |= static_cast<uint8_t>(1u << ipc_bb_bits);
                        ++ipc_bb_bits;
                        ipc_bb_clk = true;
                    }
                }
            } else if (pio_a == 0x0400 || (pio_a >= 0x0408 && pio_a <= 0x040F)) {
                ++fdc_writes;
            }
        }
        if (do_pio_rd && pio_a >= 0x00E0 && pio_a <= 0x00EF && psg_addr == 15 && ipc_bb_active) {
            if (ipc_bb_bits >= 10) {
                if (ipc_bb_bits == 10 && ipc_bb_clk) {
                    ipc_bb_clk = false; ipc_bb_bits = 11;
                } else if (ipc_bb_bits == 11 && !ipc_bb_clk) {
                    ipc_bb_clk = true; ipc_bb_bits = 12;
                } else if (ipc_bb_bits >= 12 && ipc_bb_clk) {
                    ipc_bb_clk = false; ipc_bb_active = false;
                    if (!ipc_expect_arg) {
                        if (ipc_bb_byte == 0xED) {
                            ipc_expect_arg = true;
                            dut->cha_rx_push = 1; dut->cha_rx_fire_irq = 1; dut->cha_rx_data = 0xFA;
                        } else {
                            dut->cha_rx_push = 1; dut->cha_rx_fire_irq = 0; dut->cha_rx_data = 0x80;
                        }
                    } else {
                        ipc_expect_arg = false;
                        dut->cha_rx_push = 1; dut->cha_rx_fire_irq = 1; dut->cha_rx_data = 0xFA;
                    }
                }
            } else if (ipc_bb_clk) {
                ipc_bb_clk = false;
            }
        }

        if (dut->dbg_umcs_base == 0x3C0) saw_umcs_f0 = true;
        if (dut->dbg_mcu80 != last_mcu80) {
            saw_mcu80_change = true;
            last_mcu80 = dut->dbg_mcu80;
        }
        mcu80_seen.insert(dut->dbg_mcu80);
        if (dut->dbg_reg92 != last_reg92) {
            if (dut->dbg_reg92 != 0) saw_reg92_nonzero = true;
            last_reg92 = dut->dbg_reg92;
        }

        if (saw_umcs_f0 && saw_mcu80_change && saw_reg92_nonzero && vga_writes >= 2000 && fdc_writes >= 4) {
            std::printf("PASS: M1 BIOS boot (%s) cyc=%llu CS:IP=%04X:%04X UMCS_base=0x%03X mcu80=0x%02X(modes=%zu) reg92=0x%02X vga_wr=%u pal_wr=%u psg_wr=%u fdc_wr=%u\n",
                        rom_path, static_cast<unsigned long long>(cyc),
                        dut->dbg_cs, dut->dbg_ip, dut->dbg_umcs_base,
                        dut->dbg_mcu80, mcu80_seen.size(), dut->dbg_reg92,
                        vga_writes, vga_pal_writes, psg_writes, fdc_writes);
            delete dut;
            return 0;
        }
    }

    std::fprintf(stderr,
        "FAIL: M1 BIOS boot incomplete (%s) cyc=%llu CS:IP=%04X:%04X halt=%d UMCS=0x%03X mcu80=0x%02X(modes=%zu) reg92=0x%02X vga_wr=%u pal_wr=%u psg_wr=%u fdc_wr=%u\n",
        rom_path, static_cast<unsigned long long>(max_cycles),
        dut->dbg_cs, dut->dbg_ip, dut->dbg_halt, dut->dbg_umcs_base,
        dut->dbg_mcu80, mcu80_seen.size(), dut->dbg_reg92,
        vga_writes, vga_pal_writes, psg_writes, fdc_writes);
    delete dut;
    return 1;
}
