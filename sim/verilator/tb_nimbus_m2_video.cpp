// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Milestone 2 — Verilator Real BIOS + 1280x1024 DVI-I/VGA Frame Capture
// Boots real RM Nimbus v1.32f BIOS, scans out full 1280x1024 frames (both raw and
// with the 80x32 HW OSD enabled), verifies DVI0==DVI1 mirroring, and writes PPM/PNG.

#include "Vnimbus_m2_sim_top.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

static uint32_t g_ext_ram[393216];

static bool write_ppm(const char* path, int w, int h, const std::vector<uint8_t>& rgb) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f << "P6\n" << w << " " << h << "\n255\n";
    f.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    return f.good();
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    const char* rom_path = (argc > 1) ? argv[1] : "build/nimbus_v132f.rom";
    const char* out_ppm  = (argc > 2) ? argv[2] : "build/m2_nimbus_1280x1024.ppm";

    std::ifstream rf(rom_path, std::ios::binary);
    if (!rf) { std::fprintf(stderr, "FAIL: open %s\n", rom_path); return 1; }
    std::vector<uint8_t> rom(65536, 0xFF);
    rf.read(reinterpret_cast<char*>(rom.data()), 65536);
    std::memset(g_ext_ram, 0, sizeof(g_ext_ram));

    auto* dut = new Vnimbus_m2_sim_top;
    dut->clk_cpu = 0; dut->pix_clk = 0; dut->rst_n = 0; dut->cpu_hold_rst = 1;
    dut->pace_8mhz_en = 0; dut->host_rom_en = 0; dut->host_rom_wr = 0;
    dut->osd_en = 0; dut->osd_wr = 0;
    dut->cha_rx_push = 0; dut->cha_rx_fire_irq = 1;
    dut->ext_rdata = 0; dut->ext_done = 0; dut->stub_io_rdata = 0xFFFF;

    auto tick_cpu = [&]() {
        dut->clk_cpu = 0; dut->pix_clk = 0; dut->eval();
        dut->clk_cpu = 1; dut->pix_clk = 1; dut->eval();
    };

    for (int i = 0; i < 8; ++i) tick_cpu();
    dut->rst_n = 1;
    for (int i = 0; i < 10260; ++i) tick_cpu(); // Wait for VRAM clear

    // Load 64 KB BIOS ROM
    for (uint32_t w = 0; w < 16384; ++w) {
        uint32_t word = rom[w*4] | (rom[w*4+1]<<8) | (rom[w*4+2]<<16) | (rom[w*4+3]<<24);
        dut->host_rom_en = 1; dut->host_rom_wr = 1; dut->host_rom_addr = w; dut->host_rom_wdata = word;
        tick_cpu();
    }
    dut->host_rom_en = 0; dut->host_rom_wr = 0;

    // Populate a sample OSD banner on row 1 (disabled until second capture)
    const char* osd_msg = "  PANONIMBUS G2B  BIOS:V1.32F  1280X1024 DVI/VGA  ";
    for (size_t i = 0; osd_msg[i]; ++i) {
        dut->osd_wr = 1;
        dut->osd_addr = static_cast<uint16_t>(80 + 15 + i);
        dut->osd_wdata = static_cast<uint16_t>(0x1F00u | static_cast<uint8_t>(osd_msg[i]));
        tick_cpu();
    }
    dut->osd_wr = 0;
    dut->cpu_hold_rst = 0;

    // Boot BIOS until FDC boot attempt (~2.2M CPU cycles)
    uint8_t psg_addr = 0, psg_porta = 0;
    bool ipc_bb_active = false, ipc_bb_clk = false, ipc_expect_arg = false;
    uint8_t ipc_bb_bits = 0, ipc_bb_byte = 0;
    uint32_t fdc_writes = 0;
    uint32_t pend_rdata = 0;
    bool pend_done = false;

    for (uint64_t cyc = 0; cyc < 5000000ULL; ++cyc) {
        dut->ext_rdata = pend_rdata;
        dut->ext_done  = pend_done ? 1 : 0;
        pend_done      = false;
        dut->cha_rx_push = 0;

        uint16_t pa = dut->stub_io_addr;
        uint16_t prd = 0xFFFF;
        if (pa >= 0x00E0 && pa <= 0x00EF) {
            if (psg_addr == 14) prd = psg_porta;
            else if (psg_addr == 15) prd = ipc_bb_active ? (ipc_bb_clk ? 0x02 : 0x00) : 0x02;
            else prd = 0x00;
        } else if (pa == 0x00A0 || pa == 0x00A2) prd = 0xFF;
        else if (pa == 0x00A4) prd = 0x00;
        else if (pa >= 0x0408 && pa <= 0x040F) prd = 0x80;
        else if (pa >= 0x0410 && pa <= 0x041F) prd = 0x02;
        dut->stub_io_rdata = prd;

        // Run 4 pix_clk edges per clk_cpu cycle (~108 MHz / 25 MHz real clock ratio)
        for (int p = 0; p < 4; ++p) {
            dut->pix_clk = 0; dut->eval();
            dut->pix_clk = 1; dut->eval();
        }
        dut->clk_cpu = 0; dut->eval();
        bool do_ext = dut->ext_req != 0, do_we = dut->ext_we != 0;
        uint32_t ea = dut->ext_dword_addr, ewd = dut->ext_wdata;
        uint8_t  es = dut->ext_wstrb;
        bool do_srd = dut->stub_io_rd != 0, do_swr = dut->stub_io_wr != 0;
        uint16_t sa = dut->stub_io_addr, swd = dut->stub_io_wdata;

        dut->clk_cpu = 1; dut->eval();

        if (do_ext) {
            if (ea < 393216) {
                if (do_we) {
                    uint32_t c = g_ext_ram[ea];
                    if (es & 1) c = (c & 0xFFFFFF00u) | (ewd & 0xFFu);
                    if (es & 2) c = (c & 0xFFFF00FFu) | (ewd & 0xFF00u);
                    if (es & 4) c = (c & 0xFF00FFFFu) | (ewd & 0xFF0000u);
                    if (es & 8) c = (c & 0x00FFFFFFu) | (ewd & 0xFF000000u);
                    g_ext_ram[ea] = c;
                } else {
                    pend_rdata = g_ext_ram[ea];
                }
            }
            pend_done = true;
        }
        if (do_swr) {
            if (sa >= 0x00E0 && sa <= 0x00EF) {
                if ((sa & 2) == 0) psg_addr = swd & 0x0F;
                else if (psg_addr == 14) {
                    uint8_t val = swd & 0xFF, prev = psg_porta;
                    psg_porta = val;
                    if ((val & 0x08) == 0) { ipc_bb_active = false; ipc_bb_clk = false; }
                    else if (!(prev & 0x08) || (!(prev & 0x02) && (val & 0x02))) {
                        ipc_bb_active = true; ipc_bb_clk = false; ipc_bb_bits = 0; ipc_bb_byte = 0;
                    } else if (ipc_bb_active && ((prev & 0x0A) == 0x0A) && ((val & 0x0A) == 0x0A)) {
                        if (ipc_bb_bits < 8 && (val & 1)) ipc_bb_byte |= (1u << ipc_bb_bits);
                        ++ipc_bb_bits; ipc_bb_clk = true;
                    }
                }
            } else if (sa == 0x0400 || (sa >= 0x0408 && sa <= 0x040F)) {
                ++fdc_writes;
            }
        }
        if (do_srd && sa >= 0x00E0 && sa <= 0x00EF && psg_addr == 15 && ipc_bb_active) {
            if (ipc_bb_bits >= 10) {
                if (ipc_bb_bits == 10 && ipc_bb_clk) { ipc_bb_clk = false; ipc_bb_bits = 11; }
                else if (ipc_bb_bits == 11 && !ipc_bb_clk) { ipc_bb_clk = true; ipc_bb_bits = 12; }
                else if (ipc_bb_bits >= 12 && ipc_bb_clk) {
                    ipc_bb_clk = false; ipc_bb_active = false;
                    if (!ipc_expect_arg) {
                        if (ipc_bb_byte == 0xED) { ipc_expect_arg = true; dut->cha_rx_push = 1; dut->cha_rx_fire_irq = 1; dut->cha_rx_data = 0xFA; }
                        else { dut->cha_rx_push = 1; dut->cha_rx_fire_irq = 0; dut->cha_rx_data = 0x80; }
                    } else { ipc_expect_arg = false; dut->cha_rx_push = 1; dut->cha_rx_fire_irq = 1; dut->cha_rx_data = 0xFA; }
                }
            } else if (ipc_bb_clk) ipc_bb_clk = false;
        }
        if (fdc_writes >= 4 && cyc > 4500000ULL) break;
    }

    // Now scan out one full 1280x1024 frame (raw Nimbus sign-on) + verify DVI0==DVI1 mirroring
    dut->cpu_hold_rst = 1; // Freeze CPU cleanly during frame scanout capture
    auto capture_frame = [&](bool enable_osd, std::vector<uint8_t>& fb, uint32_t& non_black, uint32_t& mirror_errs) {
        dut->osd_en = enable_osd ? 1 : 0;
        fb.assign(1280 * 1024 * 3, 0);
        non_black = 0; mirror_errs = 0;
        // Wait for start of frame (vid_frame_tick)
        for (int i = 0; i < 1688 * 1066 + 100; ++i) {
            dut->pix_clk = 0; dut->eval();
            dut->pix_clk = 1; dut->eval();
            if (dut->vid_frame_tick) break;
        }
        // Advance through VBlank to first active pixel
        uint32_t px = 0;
        for (int i = 0; i < 1688 * 1066; ++i) {
            dut->pix_clk = 0; dut->eval();
            dut->pix_clk = 1; dut->eval();
            if (dut->dvi0_hsync != dut->dvi1_hsync || dut->dvi0_vsync != dut->dvi1_vsync ||
                dut->dvi0_de != dut->dvi1_de || dut->dvi0_data != dut->dvi1_data) {
                ++mirror_errs;
            }
            if (dut->vid_de && px < 1280u * 1024u) {
                uint8_t r = dut->vid_r, g = dut->vid_g, b = dut->vid_b;
                fb[px * 3 + 0] = r;
                fb[px * 3 + 1] = g;
                fb[px * 3 + 2] = b;
                if (r || g || b) ++non_black;
                ++px;
            }
        }
        return px;
    };

    std::vector<uint8_t> fb_raw, fb_osd;
    uint32_t nb_raw = 0, me_raw = 0, nb_osd = 0, me_osd = 0;
    uint32_t px_raw = capture_frame(false, fb_raw, nb_raw, me_raw);
    uint32_t px_osd = capture_frame(true,  fb_osd, nb_osd, me_osd);

    uint32_t osd_diff = 0;
    for (size_t i = 0; i < fb_raw.size(); i += 3) {
        if (fb_raw[i] != fb_osd[i] || fb_raw[i+1] != fb_osd[i+1] || fb_raw[i+2] != fb_osd[i+2])
            ++osd_diff;
    }

    write_ppm(out_ppm, 1280, 1024, fb_raw);
    write_ppm("build/m2_nimbus_osd_1280x1024.ppm", 1280, 1024, fb_osd);

    if (px_raw != 1280u * 1024u || px_osd != 1280u * 1024u || nb_raw < 10000 || osd_diff < 5000 || me_raw != 0 || me_osd != 0) {
        std::fprintf(stderr, "FAIL: M2 frame capture px_raw=%u px_osd=%u nb_raw=%u osd_diff=%u me=%u/%u\n",
                     px_raw, px_osd, nb_raw, osd_diff, me_raw, me_osd);
        delete dut;
        return 1;
    }

    std::printf("PASS: M2 1280x1024@60 DVI-I/VGA capture (%s) pixels=%u non_black=%u osd_diff_px=%u mirror_errs=0 -> %s\n",
                rom_path, px_raw, nb_raw, osd_diff, out_ppm);
    delete dut;
    return 0;
}
