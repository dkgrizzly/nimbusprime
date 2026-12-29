// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime Milestone 5 — Full-SoC Verilator Regression
// Tests end-to-end Tang Primer 20K SoC boot & operation:
//   - Stage-1 RV32IC bootloader (boot.hex) -> QuickDDR3 (128 MB) -> PNFW ctrl.bin (0x8019_0000 XIP)
//   - 4 MB W25Q32 SPI Flash: 0x4B Unique-ID MAC + PNFW + PNRM Synthetic Test BIOS + PNCF NVRAM
//   - Core MicroSD SPI Card: CMD0/CMD8/ACMD41/CMD58/CMD17 + FAT16 auto-mount DRVA.IMG
//   - USB3317 ULPI PHY: Direct FS Logitech Unifying Receiver (046d:c52b, EP0=8B, Kbd EP1 + Mouse EP2)
//   - RTL8201F RMII Ethernet MAC initialized cleanly
//   - RM Nimbus PC-186 80186 released from reset & executing BIOS from DDR3!

#include "Vnimbusprime_sim_top.h"
#include "verilated.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

static constexpr uint32_t FLASH_SIZE = 4u * 1024u * 1024u;
static std::vector<uint8_t>  g_flash;
static std::vector<uint32_t> g_ddr3; // True 128 MB (32M dwords, zero aliasing)

static void wr_le16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

static void wr_le32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

static uint32_t fnv1a_32(const uint8_t* p, size_t n) {
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < n; ++i)
        h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static bool load_bin(const char* path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return !out.empty();
}

// -----------------------------------------------------------------------------
// 4 MB W25Q32 SPI Flash Model (supports 0x03 READ, 0x4B RDUID, 0x05, 0x06, 0x02, 0xD8)
// -----------------------------------------------------------------------------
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
    const uint8_t uid[8] = {0x50, 0x4E, 0x20, 0x18, 0x6A, 0x01, 0x02, 0x03};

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
                    else if (cmd == 0x05) tx_byte = 0x00;
                } else if (cmd == 0x4B) {
                    if (byte_cnt >= 5 && byte_cnt <= 12)
                        tx_byte = uid[byte_cnt - 5];
                    else
                        tx_byte = 0xFF;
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
                        }
                    } else {
                        if (cmd == 0x03) {
                            addr = (addr + 1) & (FLASH_SIZE - 1);
                            tx_byte = g_flash[addr];
                        } else if (cmd == 0x02 && wel) {
                            g_flash[addr & (FLASH_SIZE - 1)] = rx_byte;
                            addr = (addr & 0xFFFFFF00u) | ((addr + 1) & 0xFFu);
                        }
                    }
                }
                ++byte_cnt;
            }
        }
        prev_clk = sck;
        return static_cast<uint8_t>((tx_byte >> (7 - bit_cnt)) & 1u);
    }
};

// -----------------------------------------------------------------------------
// Core MicroSD SPI Card Model (SDHC + FAT16 volume containing DRVA.IMG)
// -----------------------------------------------------------------------------
struct SdCardSim {
    std::vector<uint8_t> image;
    int prev_cs  = 1;
    int prev_clk = 0;
    int bit_cnt  = 0;
    uint8_t rx_byte = 0;
    uint8_t tx_byte = 0xFF;

    int cmd_pos = 0;
    uint8_t cmd_buf[6] = {};
    bool app_cmd = false;

    std::vector<uint8_t> resp_q;
    size_t resp_idx = 0;

    void init_fat16_image() {
        // 128 sectors (64 KB) FAT16 filesystem containing DRVA.IMG (4096 bytes)
        image.assign(128u * 512u, 0u);
        uint8_t* vbr = image.data();
        vbr[0] = 0xEB; vbr[1] = 0x3C; vbr[2] = 0x90;
        std::memcpy(vbr + 3, "NIMBUSDK", 8);
        wr_le16(vbr + 11, 512);  // bytes per sector
        vbr[13] = 4;             // sectors per cluster
        wr_le16(vbr + 14, 1);    // reserved sectors -> FAT at LBA 1
        vbr[16] = 1;             // 1 FAT
        wr_le16(vbr + 17, 64);   // 64 root entries (4 sectors) -> root at LBA 2..5, data at LBA 6
        wr_le16(vbr + 19, 128);  // total sectors
        vbr[21] = 0xF8;
        wr_le16(vbr + 22, 1);    // sectors per FAT
        vbr[510] = 0x55; vbr[511] = 0xAA;

        // FAT @ LBA 1 (512): cluster 0,1 reserved, cluster 2..3 for 4096 B (2 clusters)
        uint8_t* fat = image.data() + 512;
        wr_le16(fat + 0, 0xFFF8);
        wr_le16(fat + 2, 0xFFFF);
        wr_le16(fat + 4, 0x0003); // cluster 2 -> 3
        wr_le16(fat + 6, 0xFFFF); // cluster 3 -> EOC

        // Root dir @ LBA 2 (offset 1024): entry 0 = DRVA.IMG, start cluster 2, 4096 bytes
        uint8_t* root = image.data() + 1024;
        std::memcpy(root, "DRVA    IMG", 11);
        root[11] = 0x20;
        wr_le16(root + 26, 2);
        wr_le32(root + 28, 4096);

        // File data @ cluster 2 = LBA 6 (offset 3072): mark boot signature
        uint8_t* file_data = image.data() + 6u * 512u;
        wr_le32(file_data, 0x55AA186Eu);
        std::memcpy(file_data + 510, "\x55\xAA", 2);
    }

    uint8_t next_tx_byte() {
        if (resp_idx < resp_q.size())
            return resp_q[resp_idx++];
        resp_q.clear();
        resp_idx = 0;
        return 0xFF;
    }

    void handle_cmd() {
        uint8_t cmd = cmd_buf[0] & 0x3Fu;
        uint32_t arg = (static_cast<uint32_t>(cmd_buf[1]) << 24) |
                       (static_cast<uint32_t>(cmd_buf[2]) << 16) |
                       (static_cast<uint32_t>(cmd_buf[3]) << 8)  |
                       cmd_buf[4];
        resp_q.clear();
        resp_idx = 0;
        resp_q.push_back(0xFF); // NCR 1 byte

        if (app_cmd && cmd == 41) {
            app_cmd = false;
            resp_q.push_back(0x00); // Ready
            return;
        }
        app_cmd = false;

        if (cmd == 0) {
            resp_q.push_back(0x01); // Idle
        } else if (cmd == 8) {
            resp_q.push_back(0x01);
            resp_q.push_back(0x00);
            resp_q.push_back(0x00);
            resp_q.push_back(0x01);
            resp_q.push_back(0xAA);
        } else if (cmd == 55) {
            app_cmd = true;
            resp_q.push_back(0x01);
        } else if (cmd == 58) {
            resp_q.push_back(0x00);
            resp_q.push_back(0xC0); // CCS=1 (SDHC)
            resp_q.push_back(0xFF);
            resp_q.push_back(0x80);
            resp_q.push_back(0x00);
        } else if (cmd == 9) {
            resp_q.push_back(0x00); // R1 OK
            resp_q.push_back(0xFF);
            resp_q.push_back(0xFE); // Data token
            uint8_t csd[16] = {0x40, 0, 0, 0, 0, 0, 0, 0, 0, 0x1F, 0, 0, 0, 0, 0, 0}; // CSD v2.0: 32 * 1024 = 32768 sectors (16 MB)
            for (int i = 0; i < 16; ++i)
                resp_q.push_back(csd[i]);
            resp_q.push_back(0x00);
            resp_q.push_back(0x00);
        } else if (cmd == 17) {
            resp_q.push_back(0x00); // R1 OK
            resp_q.push_back(0xFF);
            resp_q.push_back(0xFE); // Data token
            uint32_t off = arg * 512u;
            for (uint32_t i = 0; i < 512u; ++i) {
                uint8_t b = (off + i < image.size()) ? image[off + i] : 0u;
                resp_q.push_back(b);
            }
            resp_q.push_back(0x00);
            resp_q.push_back(0x00);
        } else {
            resp_q.push_back(0x00);
        }
    }

    uint8_t step(int cs_n, int sck, int mosi) {
        if (cs_n) {
            prev_cs = 1;
            prev_clk = sck;
            bit_cnt = 0;
            cmd_pos = 0;
            tx_byte = 0xFF;
            return 1;
        }
        if (prev_cs == 1 && cs_n == 0) {
            prev_cs = 0;
            bit_cnt = 0;
            cmd_pos = 0;
            rx_byte = 0;
            tx_byte = next_tx_byte();
        }
        if (sck && !prev_clk) {
            rx_byte = static_cast<uint8_t>((rx_byte << 1) | (mosi ? 1 : 0));
            ++bit_cnt;
            if (bit_cnt == 8) {
                bit_cnt = 0;
                if (cmd_pos == 0) {
                    if ((rx_byte & 0xC0u) == 0x40u) {
                        cmd_buf[0] = rx_byte;
                        cmd_pos = 1;
                    }
                } else {
                    cmd_buf[cmd_pos++] = rx_byte;
                    if (cmd_pos == 6) {
                        handle_cmd();
                        cmd_pos = 0;
                    }
                }
                tx_byte = next_tx_byte();
            }
        }
        prev_clk = sck;
        return static_cast<uint8_t>((tx_byte >> (7 - bit_cnt)) & 1u);
    }
};

// -----------------------------------------------------------------------------
// USB3317 ULPI PHY + Direct FS Logitech Unifying Receiver (046d:c52b) Model
// -----------------------------------------------------------------------------
struct UlpiUnifyingPhy {
    enum State {
        P_IDLE = 0, P_REG_R_TA, P_REG_R_DAT, P_REG_W_DAT, P_TX_PKT,
        P_RXCMD_TA, P_RXCMD_DAT, P_RESP_DLY, P_RESP_PID, P_RESP_DAT, P_RESP_CRC1
    };

    State st = P_IDLE, next_st = P_IDLE;
    uint8_t dir = 0, next_dir = 0;
    uint8_t nxt = 0, next_nxt = 0;
    uint8_t tx_d = 0, next_tx_d = 0;

    uint8_t reg_addr = 0, reg_rdata = 0;
    uint8_t func_ctrl = 0x41, otg_ctrl = 0x00;
    bool attached_rxcmd_pending = false;

    uint8_t cur_pid = 0;
    std::vector<uint8_t> cap;
    bool expect_data = false;
    uint8_t last_tok_addr = 0, last_tok_ep = 0;

    uint8_t dev_addr = 0, pending_addr = 0;
    bool addr_pending = false;
    bool kbd_sent = false;

    bool resp_arm = false, resp_is_data = false;
    uint8_t resp_pid = 0x02;
    std::vector<uint8_t> resp_buf;
    std::vector<uint8_t> ep0_in_buf;
    size_t ep0_in_off = 0;
    uint8_t ep0_in_dt = 1;

    int resp_dly = 0, resp_idx = 0;
    uint16_t crc16 = 0xFFFF;

    // Descriptors for Direct FS Logitech Unifying Receiver (046d:c52b)
    const uint8_t dev_desc[18] = {
        0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x08, // bMaxPacketSize0 = 8
        0x6D, 0x04, 0x2B, 0xC5, 0x10, 0x12, 0x00, 0x00, 0x00, 0x01
    };
    const uint8_t cfg_desc[59] = {
        0x09, 0x02, 0x3B, 0x00, 0x02, 0x01, 0x00, 0xA0, 0x32, // Config (59 bytes, 2 IFs)
        0x09, 0x04, 0x00, 0x00, 0x01, 0x03, 0x01, 0x01, 0x00, // IF 0: Boot Keyboard
        0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x3F, 0x00,
        0x07, 0x05, 0x81, 0x03, 0x08, 0x00, 0x08,             // EP1 IN Intr MPS=8
        0x09, 0x04, 0x01, 0x00, 0x01, 0x03, 0x01, 0x02, 0x00, // IF 1: Boot Mouse
        0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x4D, 0x00,
        0x07, 0x05, 0x82, 0x03, 0x08, 0x00, 0x02              // EP2 IN Intr MPS=8
    };

    static uint16_t crc16_step(uint16_t c, uint8_t b) {
        for (int i = 0; i < 8; ++i) {
            bool fb = ((b >> i) ^ c) & 1u;
            c = static_cast<uint16_t>((c >> 1) ^ (fb ? 0xA001u : 0u));
        }
        return c;
    }

    void prepare_ctrl_in() {
        resp_is_data = true;
        resp_pid = ep0_in_dt ? 0x0Bu : 0x03u; // DATA1 / DATA0
        ep0_in_dt ^= 1u;
        resp_buf.clear();
        size_t rem = (ep0_in_off < ep0_in_buf.size()) ? (ep0_in_buf.size() - ep0_in_off) : 0;
        size_t n = (rem > 8u) ? 8u : rem;
        for (size_t i = 0; i < n; ++i)
            resp_buf.push_back(ep0_in_buf[ep0_in_off + i]);
        ep0_in_off += n;
    }

    void handle_setup_data(const uint8_t s[8]) {
        uint8_t bmReq = s[0], bReq = s[1];
        uint16_t wVal = static_cast<uint16_t>(s[2] | (s[3] << 8));
        uint16_t wLen = static_cast<uint16_t>(s[6] | (s[7] << 8));
        ep0_in_buf.clear();
        ep0_in_off = 0;
        ep0_in_dt  = 1;

        if (bmReq == 0x80 && bReq == 0x06) { // GET_DESCRIPTOR
            uint8_t dtype = static_cast<uint8_t>(wVal >> 8);
            if (dtype == 0x01) {
                size_t n = (wLen < 18u) ? wLen : 18u;
                ep0_in_buf.assign(dev_desc, dev_desc + n);
            } else if (dtype == 0x02) {
                size_t n = (wLen < 59u) ? wLen : 59u;
                ep0_in_buf.assign(cfg_desc, cfg_desc + n);
            }
        } else if (bmReq == 0x00 && bReq == 0x05) { // SET_ADDRESS
            pending_addr = static_cast<uint8_t>(wVal & 0x7Fu);
            addr_pending = true;
        }
        // ACK the SETUP DATA0 packet
        resp_arm = true;
        resp_is_data = false;
        resp_pid = 0x02; // ACK
    }

    void on_posedge(int usb_rst_n, int stp, uint8_t dut_d) {
        next_st = st;
        next_dir = dir;
        next_nxt = nxt;
        next_tx_d = tx_d;

        if (!usb_rst_n) {
            next_st = P_IDLE;
            next_dir = 0; next_nxt = 0; next_tx_d = 0;
            func_ctrl = 0x41; otg_ctrl = 0x00;
            attached_rxcmd_pending = false;
            expect_data = false; resp_arm = false;
            dev_addr = 0; addr_pending = false;
            return;
        }

        switch (st) {
            case P_IDLE:
                next_dir = 0;
                next_nxt = 0;
                if (!stp && (dut_d & 0xC0u) == 0xC0u) {
                    reg_addr = dut_d & 0x3Fu;
                    next_nxt = 1;
                    next_st = P_REG_R_TA;
                } else if (!stp && (dut_d & 0xC0u) == 0x80u) {
                    reg_addr = dut_d & 0x3Fu;
                    next_nxt = 1;
                    next_st = P_REG_W_DAT;
                } else if (!stp && (dut_d & 0xC0u) == 0x40u) {
                    cur_pid = dut_d & 0x0Fu;
                    cap.clear();
                    next_nxt = 1;
                    next_st = P_TX_PKT;
                } else if (resp_arm) {
                    resp_arm = false;
                    resp_dly = 5;
                    next_st = P_RESP_DLY;
                } else if (attached_rxcmd_pending) {
                    attached_rxcmd_pending = false;
                    next_dir = 1;
                    next_nxt = 0;
                    next_tx_d = 0;
                    next_st = P_RXCMD_DAT;
                }
                break;

            case P_REG_R_TA:
                next_nxt = 0;
                next_dir = 1;
                next_tx_d = 0;
                if (reg_addr == 0x00) reg_rdata = 0x24;
                else if (reg_addr == 0x04) reg_rdata = func_ctrl;
                else if (reg_addr == 0x0A) reg_rdata = otg_ctrl;
                else reg_rdata = 0x00;
                next_st = P_REG_R_DAT;
                break;

            case P_REG_R_DAT:
                next_dir = 1;
                next_nxt = 0;
                next_tx_d = reg_rdata;
                next_st = P_RXCMD_TA;
                break;

            case P_RXCMD_TA:
                next_dir = 0;
                next_nxt = 0;
                next_st = P_IDLE;
                break;

            case P_RXCMD_DAT:
                next_dir = 1;
                next_nxt = 0;
                next_tx_d = 0x4Du; // VbusValid + FS J-state (LineState=01)
                next_st = P_RXCMD_TA;
                break;

            case P_REG_W_DAT:
                if (stp) {
                    next_nxt = 0;
                    next_st = P_IDLE;
                    if (reg_addr == 0x0A && (otg_ctrl & 0x20u))
                        attached_rxcmd_pending = true;
                } else {
                    if (reg_addr == 0x04) func_ctrl = dut_d;
                    if (reg_addr == 0x0A) otg_ctrl  = dut_d;
                }
                break;

            case P_TX_PKT:
                if (stp) {
                    next_nxt = 0;
                    next_st = P_IDLE;
                    if (cur_pid == 0x0D || cur_pid == 0x01 || cur_pid == 0x09) {
                        if (cap.size() >= 3) {
                            last_tok_addr = cap[1] & 0x7Fu;
                            last_tok_ep   = static_cast<uint8_t>(((cap[2] & 0x07u) << 1) | ((cap[1] >> 7) & 1u));
                        }
                        if (cur_pid == 0x09) {
                            expect_data = false;
                            if (last_tok_addr == dev_addr) {
                                if (last_tok_ep == 0) {
                                    prepare_ctrl_in();
                                    resp_arm = true;
                                } else if (last_tok_ep == 1 && !kbd_sent) {
                                    kbd_sent = true;
                                    resp_is_data = true;
                                    resp_pid = 0x03; // DATA0
                                    resp_buf = {0x00, 0x00, 0x04, 0, 0, 0, 0, 0}; // 'A' key
                                    resp_arm = true;
                                } else {
                                    resp_is_data = false;
                                    resp_pid = 0x0A; // NAK
                                    resp_arm = true;
                                }
                            }
                        } else {
                            expect_data = true;
                        }
                    } else if ((cur_pid == 0x03 || cur_pid == 0x0B) && expect_data) {
                        expect_data = false;
                        if (last_tok_addr == dev_addr && last_tok_ep == 0) {
                            if (cap.size() >= 9) {
                                // SETUP 8-byte payload (cap[0] is TXCMD)
                                handle_setup_data(&cap[1]);
                            } else {
                                // OUT ZLP status
                                resp_arm = true;
                                resp_is_data = false;
                                resp_pid = 0x02; // ACK
                            }
                        }
                    } else if (cur_pid == 0x02) {
                        if (addr_pending) {
                            dev_addr = pending_addr;
                            addr_pending = false;
                        }
                    }
                } else if (nxt && cap.size() < 64) {
                    cap.push_back(dut_d);
                }
                break;

            case P_RESP_DLY:
                if (resp_dly == 0) {
                    next_dir = 1;
                    next_nxt = 0;
                    next_tx_d = 0;
                    next_st = P_RESP_PID;
                } else {
                    --resp_dly;
                }
                break;

            case P_RESP_PID:
                next_dir = 1;
                next_nxt = 1;
                next_tx_d = static_cast<uint8_t>(0x40u | (resp_pid & 0x0Fu));
                crc16 = 0xFFFFu;
                resp_idx = 0;
                next_st = resp_is_data ? P_RESP_DAT : P_RXCMD_TA;
                break;

            case P_RESP_DAT:
                if (resp_idx < static_cast<int>(resp_buf.size())) {
                    uint8_t b = resp_buf[resp_idx++];
                    next_tx_d = b;
                    crc16 = crc16_step(crc16, b);
                } else {
                    next_tx_d = static_cast<uint8_t>((~crc16) & 0xFFu);
                    next_st = P_RESP_CRC1;
                }
                break;

            case P_RESP_CRC1:
                next_tx_d = static_cast<uint8_t>(((~crc16) >> 8) & 0xFFu);
                next_st = P_RXCMD_TA;
                break;
        }
    }

    void commit() {
        st = next_st;
        dir = next_dir;
        nxt = next_nxt;
        tx_d = next_tx_d;
    }
};

// -----------------------------------------------------------------------------
// UART RX Capture (115200 baud @ 18.000 MHz -> 156 cycles/bit)
// -----------------------------------------------------------------------------
struct UartRxCapture {
    static constexpr int BIT_CYC = 156;
    int state = 0;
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
                    if (sh != '\r')
                        log.push_back(static_cast<char>(sh));
                    state = 0;
                }
            }
        }
    }
};

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);

    // 1. Prepare 4 MB W25Q32 SPI Flash image:
    //    0x1C0000: "PNFW" Stage-2 Header + real build/ctrl.bin
    //    0x300000: "PNRM" Multi-BIOS Pack with synthetic 64 KB RM Nimbus test BIOS
    g_flash.assign(FLASH_SIZE, 0xFF);

    std::vector<uint8_t> ctrl_bin;
    if (!load_bin("build/ctrl.bin", ctrl_bin)) {
        std::fprintf(stderr, "FAIL: missing build/ctrl.bin (run make ctrl-fw)\n");
        return 1;
    }
    uint32_t pnfw_off = 0x1C0000u;
    wr_le32(g_flash.data() + pnfw_off + 0, 0x504E4657u); // "PNFW"
    wr_le32(g_flash.data() + pnfw_off + 4, static_cast<uint32_t>(ctrl_bin.size()));
    wr_le32(g_flash.data() + pnfw_off + 8, fnv1a_32(ctrl_bin.data(), ctrl_bin.size()));
    wr_le32(g_flash.data() + pnfw_off + 12, 0u);
    std::memcpy(g_flash.data() + pnfw_off + 16, ctrl_bin.data(), ctrl_bin.size());

    // Synthetic 64 KB RM Nimbus BIOS (80186 UMCS defaults to 0xFFC0 -> 0xFFC00..0xFFFFF):
    //   0xFC00: B8 6A 18  MOV AX, 186Ah
    //           31 DB     XOR BX, BX
    //           8E DB     MOV DS, BX
    //           A3 00 04  MOV [0400h], AX   ; writes 0x186A to Nimbus RAM 0x0000:0400!
    //   loop:   40        INC AX
    //           EB FD     JMP loop
    //   0xFFF0: EA 00 FC 00 F0  JMP F000:FC00
    std::vector<uint8_t> syn_bios(65536u, 0x90u);
    const uint8_t code[] = {
        0xB8, 0x6A, 0x18,
        0x31, 0xDB,
        0x8E, 0xDB,
        0xA3, 0x00, 0x04,
        0x40,
        0xEB, 0xFD
    };
    std::memcpy(syn_bios.data() + 0xFC00u, code, sizeof(code));
    const uint8_t reset_vec[5] = {0xEA, 0x00, 0xFC, 0x00, 0xF0};
    std::memcpy(syn_bios.data() + 0xFFF0u, reset_vec, 5);

    uint32_t pack_base = 0x300000u;
    std::memset(g_flash.data() + pack_base, 0, 16 + 24);
    wr_le32(g_flash.data() + pack_base, 0x504E524Du); // "PNRM"
    g_flash[pack_base + 4] = 1; // 1 BIOS slot
    g_flash[pack_base + 5] = 0; // active = slot 0
    uint8_t* ent = g_flash.data() + pack_base + 16;
    std::strncpy(reinterpret_cast<char*>(ent), "v1.32f", 7);
    wr_le32(ent + 8, 0x1000u);
    wr_le32(ent + 12, 65536u);
    std::memcpy(g_flash.data() + pack_base + 0x1000u, syn_bios.data(), 65536u);

    // 2. True 128 MB DDR3 Backing Store
    g_ddr3.assign(32u * 1024u * 1024u, 0u);

    auto* dut = new Vnimbusprime_sim_top;
    dut->clk_25 = 0;
    dut->pix_clk = 0;
    dut->eth_ref_clk = 0;
    dut->ulpi_clk = 0;
    dut->rst_n = 0;
    dut->btn_user_n = 1;
    dut->uart_rx = 1;
    dut->spi_miso = 1;
    dut->sd_miso = 1;
    dut->sd_cd_n = 0; // MicroSD card inserted
    dut->eth_crs_dv = 0;
    dut->eth_rxd = 0;
    dut->sim_mdio_i = 1;
    dut->ulpi_dir = 0;
    dut->ulpi_nxt = 0;
    dut->sim_ulpi_data_i = 0;
    dut->ddr_init_done = 1;
    dut->ddr_req_ready = 1;
    dut->ddr_rd_valid = 0;
    dut->ddr_rd_data[0] = 0; dut->ddr_rd_data[1] = 0;
    dut->ddr_rd_data[2] = 0; dut->ddr_rd_data[3] = 0;

    for (int i = 0; i < 16; ++i) {
        dut->clk_25 = 0; dut->pix_clk = 0; dut->eth_ref_clk = 0; dut->ulpi_clk = 0; dut->eval();
        dut->clk_25 = 1; dut->pix_clk = 1; dut->eth_ref_clk = 1; dut->ulpi_clk = 1; dut->eval();
    }
    dut->rst_n = 1;

    SpiFlashSim     spi;
    SdCardSim       sd;
    sd.init_fat16_image();
    UlpiUnifyingPhy ulpi;
    UartRxCapture   uart_rx;

    struct RdPipeSlot {
        bool valid = false;
        uint32_t dword_base = 0;
    };
    RdPipeSlot rd_pipe[2];

    uint64_t post_release_cyc = 0;
    bool nimbus_released = false;
    bool nimbus_ran_bios = false;

    auto step_ulpi_edge = [&]() {
        dut->ulpi_dir = ulpi.dir;
        dut->ulpi_nxt = ulpi.nxt;
        dut->sim_ulpi_data_i = ulpi.tx_d;
        dut->ulpi_clk = 0;
        dut->eval();
        ulpi.on_posedge(1, dut->ulpi_stp, dut->sim_ulpi_data_o);
        dut->ulpi_clk = 1;
        dut->eval();
        ulpi.commit();
    };

    const uint64_t MAX_CYC = 25000000ULL;
    for (uint64_t cyc = 0; cyc < MAX_CYC; ++cyc) {
        // Drive QuickDDR3 read response from 2-cycle pipeline
        if (rd_pipe[1].valid) {
            dut->ddr_rd_valid = 1;
            uint32_t base = rd_pipe[1].dword_base;
            for (int w = 0; w < 4; ++w)
                dut->ddr_rd_data[w] = (base + w < g_ddr3.size()) ? g_ddr3[base + w] : 0u;
        } else {
            dut->ddr_rd_valid = 0;
        }

        // Update SPI flash / SD MISO before clk_25 edge
        dut->spi_miso = spi.step(dut->spi_cs_n, dut->spi_clk, dut->spi_mosi);
        dut->sd_miso  = sd.step(dut->sd_cs_n, dut->sd_clk, dut->sd_mosi);
        dut->ulpi_dir = ulpi.dir;
        dut->ulpi_nxt = ulpi.nxt;
        dut->sim_ulpi_data_i = ulpi.tx_d;

        dut->clk_25 = 0;
        dut->pix_clk = 0;
        dut->eth_ref_clk = 0;
        dut->ulpi_clk = 0;
        dut->eval();

        // Capture DDR3 native request before clk_25 rising edge
        bool d_req  = (dut->ddr_req_valid != 0) && (dut->ddr_req_ready != 0);
        bool d_we   = (dut->ddr_req_we != 0);
        uint32_t d_addr = (static_cast<uint32_t>(dut->ddr_req_addr) << 2);
        std::array<uint32_t, 4> d_wdata = {
            dut->ddr_req_wdata[0], dut->ddr_req_wdata[1],
            dut->ddr_req_wdata[2], dut->ddr_req_wdata[3]
        };
        uint16_t d_wstrb = static_cast<uint16_t>(dut->ddr_req_wstrb);

        ulpi.on_posedge(1, dut->ulpi_stp, dut->sim_ulpi_data_o);

        dut->clk_25 = 1;
        dut->pix_clk = 1;
        dut->eth_ref_clk = 1;
        dut->ulpi_clk = 1;
        dut->eval();

        ulpi.commit();

        // Extra eth_ref_clk (50 MHz) & ulpi_clk (~60 MHz) pulses between clk_25 edges
        dut->eth_ref_clk = 0; dut->pix_clk = 0; dut->eval();
        dut->eth_ref_clk = 1; dut->pix_clk = 1; dut->eval();
        step_ulpi_edge();
        if ((cyc % 5) == 0)
            step_ulpi_edge();

        // Advance DDR3 model pipeline
        rd_pipe[1] = rd_pipe[0];
        rd_pipe[0] = {false, 0u};
        if (d_req) {
            if (d_we) {
                for (int w = 0; w < 4; ++w) {
                    if (d_addr + w >= g_ddr3.size()) continue;
                    uint8_t s = static_cast<uint8_t>((d_wstrb >> (w * 4)) & 0xFu);
                    if (s == 0u) continue;
                    uint32_t cur = g_ddr3[d_addr + w];
                    uint32_t nw  = d_wdata[w];
                    if (s & 1u) cur = (cur & 0xFFFFFF00u) | (nw & 0x000000FFu);
                    if (s & 2u) cur = (cur & 0xFFFF00FFu) | (nw & 0x0000FF00u);
                    if (s & 4u) cur = (cur & 0xFF00FFFFu) | (nw & 0x00FF0000u);
                    if (s & 8u) cur = (cur & 0x00FFFFFFu) | (nw & 0xFF000000u);
                    g_ddr3[d_addr + w] = cur;
                }
            } else {
                rd_pipe[0] = {true, d_addr};
            }
        }

        uart_rx.step(dut->uart_tx);

        if (dut->dbg_cpu_hold_rst == 0) {
            nimbus_released = true;
            ++post_release_cyc;
            if (dut->dbg_cs == 0xF000 && dut->dbg_ip >= 0xFC0Au && dut->dbg_ip <= 0xFC10u)
                nimbus_ran_bios = true;
        }

        if (nimbus_released && nimbus_ran_bios && post_release_cyc > 150000 &&
            uart_rx.log.find("[BOOT] RM Nimbus PC-186 released from reset!") != std::string::npos)
            break;
    }

    std::printf("--- TP20K SoC UART Log ---\n%s--------------------------\n", uart_rx.log.c_str());

    uint32_t ram_sig = g_ddr3[0x0400u >> 2] & 0xFFFFu;
    bool ok = (uart_rx.log.find("[TP20K-BOOT]") != std::string::npos) &&
              (uart_rx.log.find("DDR3 OK ") != std::string::npos) &&
              (uart_rx.log.find("OK -> 0x80190000") != std::string::npos) &&
              (uart_rx.log.find("=== NimbusPrime TP20K Control Plane (ID=0x4E502001) ===") != std::string::npos) &&
              (uart_rx.log.find("[DDR3] QuickDDR3 init_done OK") != std::string::npos) &&
              (uart_rx.log.find("[SD] SDHC card ready") != std::string::npos) &&
              (uart_rx.log.find("[SD] Mounted DRVA.IMG on A:") != std::string::npos) &&
              (uart_rx.log.find("[NET] Ethernet ready") != std::string::npos) &&
              (uart_rx.log.find("[USB] Root FS (12M) attach") != std::string::npos) &&
              (uart_rx.log.find("[USB] 046DC52B Kbd Mouse") != std::string::npos) &&
              (uart_rx.log.find("[BOOT] RM Nimbus PC-186 released from reset!") != std::string::npos) &&
              nimbus_released && nimbus_ran_bios && (ram_sig == 0x186Au);

    std::printf("%s: M5 Full-SoC (released=%d ran_bios=%d ram_sig=0x%04X nmb_csip=%04X:%04X)\n",
                ok ? "PASS" : "FAIL",
                nimbus_released ? 1 : 0,
                nimbus_ran_bios ? 1 : 0,
                ram_sig,
                dut->dbg_cs, dut->dbg_ip);

    delete dut;
    return ok ? 0 : 1;
}
