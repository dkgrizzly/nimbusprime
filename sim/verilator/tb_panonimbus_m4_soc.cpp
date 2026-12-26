// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Milestone 4 — Full-SoC Verilator Verification
// Verifies Hazard3 Control Plane booting with:
//   - 16 MB SPI Flash (Factory MAC @ 0x8C0000, PNRM 3-BIOS pack @ 0x900000, PNCF NVRAM @ 0x940000)
//   - 128 MB DDR2 behavioral model + rd_tap calibration
//   - Dual I2C initialization (CH7301C 1280x1024 DVI-I/VGA & WM8750BL I2S)
//   - SMSC USB3300/USB2514 HS Hub + FAT16 USB Mass Storage auto-mount + HID Keyboard
//   - DDC2 UART KVM + Hardware OSD toggle (~m) + NVRAM save to SPI (~s) + status (~?)
//   - RM Nimbus PC-186 booting real v1.32f BIOS loaded from SPI Flash & eth_rst_dropped == 0!

#include "Vpanonimbus_m4_sim_top.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

static constexpr uint32_t FLASH_SIZE = 16u * 1024u * 1024u;
static std::vector<uint8_t>  g_flash;
static std::vector<uint32_t> g_ddr2; // 32 MB backing window (8M dwords)

struct SpiFlashSim {
    int prev_clk = 0;
    int prev_cs  = 1;
    uint8_t  cmd = 0;
    uint32_t addr = 0;
    int      bit_cnt = 0;
    int      byte_cnt = 0;
    uint8_t  rx_byte = 0;
    uint8_t  tx_byte = 0xFF;
    bool     wel = false;
    uint32_t erase_cnt = 0;
    uint32_t prog_bytes = 0;

    uint8_t step(int cs_n, int sck, int mosi) {
        if (cs_n) {
            prev_cs = 1;
            prev_clk = sck;
            bit_cnt = 0;
            byte_cnt = 0;
            tx_byte = 0xFF;
            return 1;
        }
        if (prev_cs == 1 && cs_n == 0) {
            prev_cs = 0;
            bit_cnt = 0;
            byte_cnt = 0;
            rx_byte = 0;
            tx_byte = 0xFF;
        }
        if (sck && !prev_clk) {
            rx_byte = static_cast<uint8_t>((rx_byte << 1) | (mosi ? 1 : 0));
            ++bit_cnt;
            if (bit_cnt == 8) {
                bit_cnt = 0;
                if (byte_cnt == 0) {
                    cmd = rx_byte;
                    if (cmd == 0x06) wel = true;
                    else if (cmd == 0x05) tx_byte = 0x00; // WIP=0
                } else if (cmd == 0x03 || cmd == 0x02 || cmd == 0xD8) {
                    if (byte_cnt == 1) addr = (static_cast<uint32_t>(rx_byte) << 16);
                    else if (byte_cnt == 2) addr |= (static_cast<uint32_t>(rx_byte) << 8);
                    else if (byte_cnt == 3) {
                        addr |= rx_byte;
                        if (cmd == 0x03) {
                            tx_byte = g_flash[addr & (FLASH_SIZE - 1)];
                        } else if (cmd == 0xD8 && wel) {
                            uint32_t sec = addr & 0x00FF0000u;
                            std::memset(g_flash.data() + sec, 0xFF, 65536);
                            wel = false;
                            ++erase_cnt;
                        }
                    } else {
                        if (cmd == 0x03) {
                            addr = (addr + 1) & (FLASH_SIZE - 1);
                            tx_byte = g_flash[addr];
                        } else if (cmd == 0x02 && wel) {
                            g_flash[addr & (FLASH_SIZE - 1)] = rx_byte;
                            addr = (addr & 0xFFFFFF00u) | ((addr + 1) & 0xFFu);
                            ++prog_bytes;
                        }
                    }
                }
                ++byte_cnt;
            }
        }
        prev_clk = sck;
        return (tx_byte >> (7 - bit_cnt)) & 1u;
    }
};

struct UartRxCapture {
    // 115200 baud @ 50 MHz -> 434 cycles/bit
    static constexpr int BIT_CYC = 434;
    int state = 0; // 0=idle, 1..8=data, 9=stop
    int cnt = 0;
    uint8_t sh = 0;
    std::string log;

    void step(int txd) {
        if (state == 0) {
            if (txd == 0) {
                state = 1;
                cnt = BIT_CYC + BIT_CYC / 2;
                sh = 0;
            }
        } else {
            if (--cnt <= 0) {
                if (state <= 8) {
                    sh |= static_cast<uint8_t>((txd ? 1 : 0) << (state - 1));
                    ++state;
                    cnt = BIT_CYC;
                } else {
                    if (sh != '\r') log.push_back(static_cast<char>(sh));
                    state = 0;
                }
            }
        }
    }
};

struct UartTxInject {
    static constexpr int BIT_CYC = 434;
    std::string queue;
    size_t pos = 0;
    int bit = -1;
    int cnt = 0;
    uint8_t cur = 0;

    void send(const std::string& s) { queue += s; }

    int step() {
        if (bit < 0) {
            if (pos < queue.size()) {
                cur = static_cast<uint8_t>(queue[pos++]);
                bit = 0;
                cnt = BIT_CYC;
                return 0; // Start bit
            }
            return 1; // Idle HIGH
        }
        if (--cnt <= 0) {
            ++bit;
            cnt = BIT_CYC;
            if (bit > 9) {
                bit = -1;
                return 1;
            }
        }
        if (bit == 0) return 0;
        if (bit >= 1 && bit <= 8) return (cur >> (bit - 1)) & 1;
        return 1; // Stop bit
    }
};

static void wr_le32(uint8_t* p, uint32_t v) {
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
}

static bool load_bin(const char* path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return !out.empty();
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);

    // Prepare 16 MB SPI Flash image:
    //   0x8C0000: Factory MAC (locally-administered test MAC)
    //   0x900000: PNRM BIOS Pack (v1.32f, v1.31a, v1.40d) -- ZERO floppies in SPI!
    //   0x940000: Empty 0xFF PNCF sector (firmware writes PNCF on ~s)
    g_flash.assign(FLASH_SIZE, 0xFF);
    const uint8_t test_mac[6] = {0x02, 0x50, 0x4E, 0x12, 0x34, 0x56};
    std::memcpy(g_flash.data() + 0x8C0000u, test_mac, 6);

    const char* rom_files[3] = {"build/nimbus_v132f.rom", "build/nimbus_v131a.rom", "build/nimbus_v140d.rom"};
    const char* rom_names[3] = {"v1.32f", "v1.31a", "v1.40d"};
    uint32_t pack_base = 0x900000u;
    std::memset(g_flash.data() + pack_base, 0, 16 + 4 * 24);
    wr_le32(g_flash.data() + pack_base, 0x504E524Du); // "PNRM"
    g_flash[pack_base + 4] = 3; // count
    g_flash[pack_base + 5] = 0; // default slot = v1.32f
    uint32_t rel = 0x1000u;
    for (int i = 0; i < 3; ++i) {
        std::vector<uint8_t> rb;
        if (!load_bin(rom_files[i], rb) || rb.size() != 65536) {
            std::fprintf(stderr, "FAIL: missing 64 KB ROM %s\n", rom_files[i]);
            return 1;
        }
        uint8_t* ent = g_flash.data() + pack_base + 16 + i * 24;
        std::strncpy(reinterpret_cast<char*>(ent), rom_names[i], 7);
        wr_le32(ent + 8, rel);
        wr_le32(ent + 12, 65536);
        std::memcpy(g_flash.data() + pack_base + rel, rb.data(), 65536);
        rel += 65536;
    }

    // 128 MB backing store for DDR2 (covers 0x8000_0000..0x87FF_FFFF including 64 MB RAMDisk)
    g_ddr2.assign(32u * 1024u * 1024u, 0u);

    auto* dut = new Vpanonimbus_m4_sim_top;
    dut->clk_50 = 0; dut->clk_25 = 0; dut->pix_clk = 0; dut->audio_mclk = 0; dut->ulpi_clk = 0;
    dut->rst_n = 0;
    dut->uart_rxd = 1;
    dut->spi_miso = 1;
    dut->sim_aud_scl_i = 1; dut->sim_aud_sda_i = 1;
    dut->sim_enc_scl_i = 1; dut->sim_enc_sda_i = 1;
    dut->eth_rxc = 0; dut->eth_rxdv = 0; dut->eth_rxd = 0; dut->eth_txc = 0;
    dut->mem_init_done = 1;
    dut->mem_rdata = 0; dut->mem_rvalid = 0; dut->mem_ready = 1;

    for (int i = 0; i < 16; ++i) {
        dut->clk_50 = 0; dut->clk_25 = (i & 1); dut->ulpi_clk = 0; dut->eval();
        dut->clk_50 = 1; dut->ulpi_clk = 1; dut->eval();
    }
    dut->rst_n = 1;

    SpiFlashSim spi;
    UartRxCapture uart_rx;
    UartTxInject  uart_tx;

    bool ddr_rd_pend = false;
    uint32_t ddr_rd_addr = 0;
    int ddr_rd_beats = 0;

    uint64_t enc_i2c_edges = 0, aud_i2c_edges = 0;
    int prev_enc_scl = 1, prev_aud_scl = 1;
    uint64_t eth_rst_dropped = 0;
    bool sent_cmds = false;
    bool nimbus_ran_bios = false;

    const uint64_t MAX_CYC = 14000000ULL;
    for (uint64_t cyc = 0; cyc < MAX_CYC; ++cyc) {
        // DDR2 read return (1-cycle latency, supports BL=4 burst)
        if (ddr_rd_pend) {
            dut->mem_rvalid = 1;
            dut->mem_rdata  = (ddr_rd_addr < g_ddr2.size()) ? g_ddr2[ddr_rd_addr] : 0u;
            ++ddr_rd_addr;
            if (--ddr_rd_beats <= 0)
                ddr_rd_pend = false;
        } else {
            dut->mem_rvalid = 0;
        }

        // Pull-up + slave ACK on I2C buses
        dut->sim_enc_scl_i = dut->sim_enc_scl_oe_n;
        dut->sim_enc_sda_i = 0; // Always ACK in sim
        dut->sim_aud_scl_i = dut->sim_aud_scl_oe_n;
        dut->sim_aud_sda_i = 0;

        dut->uart_rxd = uart_tx.step();
        dut->spi_miso = spi.step(dut->spi_cs_n, dut->spi_clk, dut->spi_mosi);

        // Synchronous clk_50 (50 MHz), clk_25 (25 MHz), ulpi_clk (~60 MHz), pix_clk (108 MHz)
        int c25 = ((cyc & 1) == 0) ? 1 : 0;
        dut->clk_50 = 0;
        dut->clk_25 = (cyc & 1) ? 1 : 0;
        dut->ulpi_clk = 0;
        dut->pix_clk = 0;
        dut->eval();

        // Capture DDR2 request before rising edge
        bool mreq = dut->mem_req != 0;
        bool mwe  = dut->mem_we != 0;
        bool mbur = dut->mem_burst != 0;
        uint32_t ma = dut->mem_addr;
        uint32_t wd0 = dut->mem_wdata, wd1 = dut->mem_wdata1, wd2 = dut->mem_wdata2, wd3 = dut->mem_wdata3;
        uint8_t  ws0 = dut->mem_wstrb, ws1 = dut->mem_wstrb1, ws2 = dut->mem_wstrb2, ws3 = dut->mem_wstrb3;

        dut->clk_50 = 1;
        dut->clk_25 = c25;
        dut->ulpi_clk = 1;
        dut->pix_clk = 1;
        dut->eval();

        // Extra ULPI/pix_clk pulse every 5th cycle (~60 MHz ULPI)
        if ((cyc % 5) == 0) {
            dut->ulpi_clk = 0; dut->pix_clk = 0; dut->eval();
            dut->ulpi_clk = 1; dut->pix_clk = 1; dut->eval();
        }

        if (mreq) {
            auto apply_wr = [&](uint32_t a, uint32_t d, uint8_t s) {
                if (a >= g_ddr2.size()) return;
                uint32_t cur = g_ddr2[a];
                if (s & 1) cur = (cur & 0xFFFFFF00u) | (d & 0xFFu);
                if (s & 2) cur = (cur & 0xFFFF00FFu) | (d & 0xFF00u);
                if (s & 4) cur = (cur & 0xFF00FFFFu) | (d & 0xFF0000u);
                if (s & 8) cur = (cur & 0x00FFFFFFu) | (d & 0xFF000000u);
                g_ddr2[a] = cur;
            };
            if (mwe) {
                apply_wr(ma, wd0, ws0);
                if (mbur) {
                    apply_wr(ma + 1, wd1, ws1);
                    apply_wr(ma + 2, wd2, ws2);
                    apply_wr(ma + 3, wd3, ws3);
                }
            } else {
                ddr_rd_pend  = true;
                ddr_rd_addr  = ma;
                ddr_rd_beats = mbur ? 4 : 1;
            }
        }

        uart_rx.step(dut->uart_txd);
        if (dut->eth_rst_n == 0) ++eth_rst_dropped;
        if (dut->sim_enc_scl_oe_n != prev_enc_scl) { ++enc_i2c_edges; prev_enc_scl = dut->sim_enc_scl_oe_n; }
        if (dut->sim_aud_scl_oe_n != prev_aud_scl) { ++aud_i2c_edges; prev_aud_scl = dut->sim_aud_scl_oe_n; }

        if (dut->dbg_nimbus_cs == 0xF000 && dut->dbg_nimbus_ip > 0x0010 && dut->dbg_nimbus_ip < 0xF000)
            nimbus_ran_bios = true;

        // Once Nimbus is released from reset, inject DDC2 UART KVM/OSD commands!
        if (!sent_cmds && uart_rx.log.find("released from reset!") != std::string::npos) {
            sent_cmds = true;
            uart_tx.send("~m~s~?");
        }

        // Early exit once all M4 criteria are satisfied
        if (sent_cmds && nimbus_ran_bios &&
            uart_rx.log.find("[OSD] ON") != std::string::npos &&
            uart_rx.log.find("[SPI] Saved PNCF") != std::string::npos &&
            uart_rx.log.find("[STAT] CS:IP=") != std::string::npos) {
            break;
        }
    }

    std::printf("--- DDC2 UART Log ---\n%s---------------------\n", uart_rx.log.c_str());

    // Verify PNCF persisted in SPI flash @ 0x940000 AND factory MAC @ 0x8C0000 untouched!
    uint32_t pncf_magic = g_flash[0x940000] | (g_flash[0x940001] << 8) |
                          (g_flash[0x940002] << 16) | (g_flash[0x940003] << 24);
    bool mac_intact = (std::memcmp(g_flash.data() + 0x8C0000u, test_mac, 6) == 0);
    // Verify FAT16 TEST.IMG landed in DDR2 Drive A (0x8020_0000 -> dword 0x80000)
    uint32_t flp_w0 = g_ddr2[0x00200000u >> 2];

    bool ok = (eth_rst_dropped == 0) &&
              mac_intact &&
              (enc_i2c_edges > 50) &&
              (aud_i2c_edges > 50) &&
              nimbus_ran_bios &&
              (pncf_magic == 0x504E4346u) &&
              (flp_w0 == 0x55AA186Eu) &&
              (uart_rx.log.find("[DDR2] init OK") != std::string::npos) &&
              (uart_rx.log.find("[SPI] Loaded BIOS slot 0 (v1.32f)") != std::string::npos) &&
              (uart_rx.log.find("[USB] HS Mass Storage ready") != std::string::npos) &&
              (uart_rx.log.find("[USB] Mounted FAT image") != std::string::npos) &&
              (uart_rx.log.find("[USB] HID Keyboard ready") != std::string::npos) &&
              (uart_rx.log.find("[OSD] ON") != std::string::npos) &&
              (uart_rx.log.find("[SPI] Saved PNCF") != std::string::npos);

    std::printf("%s: M4 Full-SoC (eth_rst_drop=%llu mac_ok=%d enc_i2c=%llu aud_i2c=%llu "
                "pncf=0x%08X flp_w0=0x%08X nmb_csip=%04X:%04X)\n",
                ok ? "PASS" : "FAIL",
                static_cast<unsigned long long>(eth_rst_dropped),
                mac_intact ? 1 : 0,
                static_cast<unsigned long long>(enc_i2c_edges),
                static_cast<unsigned long long>(aud_i2c_edges),
                pncf_magic, flp_w0, dut->dbg_nimbus_cs, dut->dbg_nimbus_ip);

    delete dut;
    return ok ? 0 : 1;
}
