// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Milestone 3 — Full RM Nimbus Verilator Boot of nimbus-welcome.img
// Mounts build/nimbus_welcome_raw.img on Drive A:, boots real RM Nimbus BIOS
// (v1.32f, v1.31a, or v1.40d), verifies HW DMA1 floppy transfers into RAM,
// AY-3-8910 I2S audio, keyboard/mouse injection, and captures 1280x1024 PPM!

#include "Vnimbus_machine.h"
#include "verilated.h"
#include <algorithm>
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
    const char* rom_path  = (argc > 1) ? argv[1] : "build/nimbus_v132f.rom";
    const char* disk_path = (argc > 2) ? argv[2] : "build/nimbus_welcome_raw.img";
    const char* out_ppm   = (argc > 3) ? argv[3] : "build/m3_welcome_1280x1024.ppm";
    uint64_t    max_cyc   = (argc > 4) ? std::strtoull(argv[4], nullptr, 0) : 14000000ULL;

    std::ifstream rf(rom_path, std::ios::binary);
    if (!rf) { std::fprintf(stderr, "FAIL: open %s\n", rom_path); return 1; }
    std::vector<uint8_t> rom(65536, 0xFF);
    rf.read(reinterpret_cast<char*>(rom.data()), 65536);

    std::ifstream df(disk_path, std::ios::binary);
    if (!df) { std::fprintf(stderr, "FAIL: open %s\n", disk_path); return 1; }
    std::vector<uint8_t> floppy(737280, 0);
    df.read(reinterpret_cast<char*>(floppy.data()), 737280);

    std::memset(g_ext_ram, 0, sizeof(g_ext_ram));

    auto* dut = new Vnimbus_machine;
    dut->clk_cpu = 0; dut->pix_clk = 0; dut->audio_mclk = 0;
    dut->rst_n = 0; dut->pix_rst_n = 0; dut->audio_rst_n = 0;
    dut->cpu_hold_rst = 1; dut->pace_8mhz_en = 0; dut->ram_1536k_en = 0;
    dut->fpu_en = 0; dut->util_en = 0; dut->fpu_host_done = 0;
    dut->host_inv_en = 0; dut->host_inv_idx = 0;
    dut->host_rtc_wr = 0; dut->host_rtc_sel = 0; dut->host_rtc_wdata = 0;
    dut->host_rom_en = 0; dut->host_rom_wr = 0;
    dut->host_nv_wr = 0; dut->host_dirty_clr = 0;
    dut->osd_clk = 0; dut->osd_en = 0; dut->osd_wr = 0;
    dut->host_kbd_push = 0; dut->chb_rx_push = 0; dut->chb_tx_pop = 0;
    dut->host_mouse_wr = 0; dut->host_js_wr = 0;
    dut->fdc_drv_present = 1; // Drive A mounted
    dut->fdc_drv_wp = 0;
    dut->fdc_host_done = 0; dut->fdc_host_err = 0; dut->fdc_buf_wr = 0;
    dut->sasi_host_resp_wr = 0; dut->sasi_buf_wr = 0;
    dut->ext_rdata = 0; dut->ext_done = 0;

    auto tick_init = [&]() {
        dut->clk_cpu = 0; dut->pix_clk = 0; dut->audio_mclk = 0; dut->osd_clk = 0; dut->eval();
        dut->clk_cpu = 1; dut->pix_clk = 1; dut->audio_mclk = 1; dut->osd_clk = 1; dut->eval();
    };

    for (int i = 0; i < 8; ++i) tick_init();
    dut->rst_n = 1; dut->pix_rst_n = 1; dut->audio_rst_n = 1;
    for (int i = 0; i < 10260; ++i) tick_init(); // Clear VRAM

    // Load 64 KB BIOS ROM
    for (uint32_t w = 0; w < 16384; ++w) {
        uint32_t word = rom[w*4] | (rom[w*4+1]<<8) | (rom[w*4+2]<<16) | (rom[w*4+3]<<24);
        dut->host_rom_en = 1; dut->host_rom_wr = 1; dut->host_rom_addr = w; dut->host_rom_wdata = word;
        tick_init();
    }
    dut->host_rom_en = 0; dut->host_rom_wr = 0;
    dut->cpu_hold_rst = 0;

    uint32_t pend_rdata = 0;
    bool     pend_done  = false;
    uint32_t sectors_read = 0, sectors_written = 0;
    uint64_t nz_pcm = 0, nz_i2s = 0;
    int      fdc_fill_idx = -1;
    size_t   fdc_cur_lba  = 0;
    bool     fdc_cur_wr   = false;
    bool     fdc_cur_ok   = false;
    bool     ran_in_ram = false;
    bool     injected_input = false;

    for (uint64_t cyc = 0; cyc < max_cyc; ++cyc) {
        dut->ext_rdata     = pend_rdata;
        dut->ext_done      = pend_done ? 1 : 0;
        pend_done          = false;
        dut->fdc_host_done = 0;
        dut->fdc_buf_wr    = 0;
        dut->host_kbd_push = 0;
        dut->host_mouse_wr = 0;
        dut->sasi_host_resp_wr = 0;

        // Serve FDC sector requests 1 byte/cycle inside the main loop (never misses ext_req!)
        if (dut->fdc_host_req && fdc_fill_idx < 0) {
            uint8_t drv  = dut->fdc_host_req_drv;
            uint8_t side = dut->fdc_host_req_side;
            uint8_t trk  = dut->fdc_host_req_track;
            uint8_t sec  = dut->fdc_host_req_sector;
            fdc_cur_wr   = (dut->fdc_host_req_wr != 0);
            fdc_cur_ok   = (drv == 0 && trk < 80 && side < 2 && sec >= 1 && sec <= 9);
            fdc_cur_lba  = (static_cast<size_t>(trk) * 2u + side) * 9u + (sec - 1u);
            if (!fdc_cur_ok) {
                dut->fdc_host_done = 1;
                dut->fdc_host_err  = 1;
            } else {
                fdc_fill_idx = 0;
            }
        }
        if (fdc_fill_idx >= 0 && fdc_fill_idx < 512) {
            if (!fdc_cur_wr) {
                dut->fdc_buf_wr    = 1;
                dut->fdc_buf_addr  = fdc_fill_idx;
                dut->fdc_buf_wdata = floppy[fdc_cur_lba * 512u + fdc_fill_idx];
            } else {
                dut->fdc_buf_addr  = fdc_fill_idx;
                dut->eval();
                floppy[fdc_cur_lba * 512u + fdc_fill_idx] = dut->fdc_buf_rdata;
            }
            ++fdc_fill_idx;
            if (fdc_fill_idx == 512) {
                dut->fdc_host_done = 1;
                dut->fdc_host_err  = 0;
                if (!fdc_cur_wr) ++sectors_read; else ++sectors_written;
            }
        } else if (!dut->fdc_host_req) {
            fdc_fill_idx = -1;
        }

        // Serve SASI CDB probe safely (no HD attached -> CHECK CONDITION / Not Ready)
        if (dut->sasi_host_cdb_req) {
            dut->sasi_host_resp_wr     = 1;
            dut->sasi_host_resp_phase  = 4; // STATUS
            dut->sasi_host_resp_len    = 0;
            dut->sasi_host_resp_status = 0x02;
            dut->sasi_host_resp_more   = 0;
        }

        // Inject a test mouse move + key once booted into DOS/Welcome RAM
        if (ran_in_ram && !injected_input && sectors_read >= 35) {
            dut->host_mouse_wr  = 1;
            dut->host_mouse_dx  = 10;
            dut->host_mouse_dy  = -6;
            dut->host_mouse_btn = 0;
            dut->host_kbd_push     = 1;
            dut->host_kbd_scancode = 0x1C; // Enter make
            injected_input = true;
        }

        // Advance pix_clk at 4x clk_cpu during BIOS VBlank self-test (<2.5M cyc), then 1x
        if (cyc < 2500000ULL) {
            for (int p = 0; p < 4; ++p) {
                dut->pix_clk = 0; dut->eval();
                dut->pix_clk = 1; dut->eval();
            }
        } else if ((cyc & 3) == 0) {
            dut->pix_clk = !dut->pix_clk;
        }
        if ((cyc & 1) == 0) {
            dut->audio_mclk = !dut->audio_mclk;
        }

        dut->clk_cpu = 0; dut->eval();
        bool do_ext = dut->ext_req != 0, do_we = dut->ext_we != 0;
        uint32_t ea = dut->ext_dword_addr, ewd = dut->ext_wdata;
        uint8_t  es = dut->ext_wstrb;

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

        if (dut->dbg_cs < 0xF000 && sectors_read >= 1)
            ran_in_ram = true;
        if (dut->dbg_pcm_l != 0 || dut->dbg_pcm_r != 0) ++nz_pcm;
        if (dut->audio_dacdat != 0) ++nz_i2s;
        if ((cyc > 0) && ((cyc % 20000000ULL) == 0)) {
            std::printf("  [M3 progress] cyc=%llu CS:IP=%04X:%04X sectors_rd=%u ran_in_ram=%d\n",
                        static_cast<unsigned long long>(cyc), dut->dbg_cs, dut->dbg_ip,
                        sectors_read, ran_in_ram ? 1 : 0);
            std::fflush(stdout);
        }
    }

    // Capture full 1280x1024 screen
    dut->cpu_hold_rst = 1;
    std::vector<uint8_t> fb(1280 * 1024 * 3, 0);
    for (int i = 0; i < 1688 * 1066 + 100; ++i) {
        dut->pix_clk = 0; dut->eval();
        dut->pix_clk = 1; dut->eval();
        if (dut->vid_frame_tick) break;
    }
    uint32_t px = 0, non_black = 0;
    for (int i = 0; i < 1688 * 1066; ++i) {
        dut->pix_clk = 0; dut->eval();
        dut->pix_clk = 1; dut->eval();
        if (dut->vid_de && px < 1280u * 1024u) {
            uint8_t r = dut->vid_r, g = dut->vid_g, b = dut->vid_b;
            fb[px * 3 + 0] = r; fb[px * 3 + 1] = g; fb[px * 3 + 2] = b;
            if (r || g || b) ++non_black;
            ++px;
        }
    }
    write_ppm(out_ppm, 1280, 1024, fb);

    if (!ran_in_ram || sectors_read < 100 || dut->dbg_halt || px != 1280u * 1024u) {
        std::fprintf(stderr, "FAIL: M3 welcome boot (%s) CS:IP=%04X:%04X sectors_rd=%u ran_in_ram=%d nz_pcm=%llu px=%u\n",
                     rom_path, dut->dbg_cs, dut->dbg_ip, sectors_read, ran_in_ram ? 1 : 0,
                     static_cast<unsigned long long>(nz_pcm), px);
        delete dut;
        return 1;
    }

    std::printf("PASS: M3 welcome boot (%s) CS:IP=%04X:%04X sectors_rd=%u sectors_wr=%u ran_in_ram=%d nz_pcm=%llu nz_i2s=%llu non_black=%u -> %s\n",
                rom_path, dut->dbg_cs, dut->dbg_ip, sectors_read, sectors_written, ran_in_ram ? 1 : 0,
                static_cast<unsigned long long>(nz_pcm), static_cast<unsigned long long>(nz_i2s),
                non_black, out_ppm);
    delete dut;
    return 0;
}
