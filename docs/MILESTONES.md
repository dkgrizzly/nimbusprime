<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# NimbusPrime Milestone Roadmap

All milestones follow a **sim-first + Gowin EDA (`gw_sh`)** methodology on the **Sipeed Tang Primer 20K Dock** (`GW2A-LV18PG256C8/I7`).

| Milestone | Scope | Status |
| :--- | :--- | :--- |
| **M0** | Tang-only cleanup, NimbusPrime docs, license/privacy hygiene, reusable `icache_xip` & `fw/boot` migration | **Complete** |
| **M1** | Tang Primer 20K Dock `.cst`/`.sdc`, `tp20k_clock_reset.v`, `dvi_tx_gowin.v`, `smoke_tp20k_top.v`, `gw_sh` smoke bitstream & GW2A-18C resource budget probe | **Complete** |
| **M2** | `128 MB` DDR3 controller/PHY integration (`ddr3_arbiter`, `ddr3_toggle_cdc`), `boot.c` DDR3-XIP loader, Verilator DDR3 model | **Complete** |
| **M3** | `RTL8201F` RMII Ethernet MAC (`eth_mac.v` RMII mode), `PT8211` DAC audio adapter, Core MicroSD SPI controller + FAT driver | **Complete** |
| **M4** | `USB3317` ULPI USB-OTG Host direct FS/LS + HS Hub modes (Logitech Unifying `046d:c52b` composite Boot Kbd + Mouse, plus USB 2.0 Hub + MSC) | **Complete** |
| **M5** | Full `nimbusprime_soc.v` + `nimbusprime_tp20k_top.v` integration, Verilator full-SoC regression (`test-m5-soc`), and timing-closed GW2A-18C bitstream (`make bit-tp20k`) | **Complete** |
| **M6** | SPI flash packager (`mk_flash_tp20k.py`), `PSDA` DDR3 write-eye calibration, UART rescue SPI flasher, live Tang Primer 20K Dock bring-up | **Complete** |

## Live Hardware Bring-Up Summary (M6, Tang Primer 20K Dock)

- **QuickDDR3 Silicon Fixes (`GW2A-18C`):** `PLL_L[0]` placement (`constraints/tang_primer_20k_dock.cst`), `CLKOUTD_SRC="CLKOUTP"` + preserved `hclk_stop_ce` dual-`DHCEN` gating (`rtl/third_party/quickddr3/ddr3_pll_gw2a.v`) eliminating 1-FCLK write-word shifts, and dynamic 16-step `PSDA` calibration (`0x1000_0028[4:0]` = `ddr_sw_rst` + `psda_in[3:0]`) empirically finding passing steps `[5..10]` (`EYE=0000011111100000`, `135°`) and centering at `P=7` (`157.5°`).
- **Stage-1 Bootloader & Hardware SPI (`fw/boot/boot.c`, `1,848 / 2,048 B`):** Prints DDR3 telemetry (`C=`, `E=`, `EYE=`, `P=`), probes `XT25F64B` JEDEC ID (`000B4017`) at `3.0 MHz` (`clk_div=2` in `fw/ctrl/spi_flash.c`), and provides checksummed `BOOT`/`FLSH` UART rescue loading (`pnfw.bin` `@ 0x1C0000`, `pnrm.bin` `@ 0x300000`, `pncf.bin` `@ 0x380000`, all `FOK` first try).
- **Live Autonomous Bring-Up Verified:** Cold Stage-1 -> Stage-2 boot (`PNCF` NVRAM + `PNRM` BIOS `v1.32f`), `[BOOT] RM Nimbus PC-186 released from reset!`, `RTL8201F` RMII link up (`PHY addr=0x01, ID=0x001C`), DHCP IPv4 lease, ICMP echo (`56..1400 B`, `0%` loss), HTTP `GET /status` (`1280x1024`, `64 MB` `2x32M` RAMDisk, `fpu_8087`, `ibm_util`) + Web UI, and live Welcome Disk (`737,280 B`) TFTP upload & mount via `tools/nimbusprime_net.py` (RFC 1350 retransmit).

## Final GW2A-18C Place-and-Route & Timing Closure (M5 `bit-tp20k`, `ENABLE_FPU=0`)

Production bitstream `build/gowin_tp20k/nimbusprime_tp20k/impl/pnr/nimbusprime_tp20k.fs` (`18.000 MHz` SoC, `74.250 MHz` QuickDDR3 `FREQ_MODE=1`, `108.000 MHz` `1280x1024@60` HDMI, `60.000 MHz` ULPI, `50.000 MHz` RMII, `ENABLE_FPU=0`):

| Resource | Usage (`GW2A-LV18PG256C8/I7`) | Utilization |
| :--- | :--- | :--- |
| **Logic** | `19,165 / 20,736` (`17,153 LUT, 1,472 ALU, 90 RAM16`) | `93%` |
| **Registers (FF)** | `7,571 / 16,173` (`7,550` Logic FF + `21` I/O FF, `0` Latches) | `47%` |
| **CLS** | `10,098 / 10,368` | `98%` |
| **BSRAM** | `43 / 46` (`3 SP, 12 SDPB, 26 DPB, 2 pROM`) | `94%` |
| **DSP** | `0.5 / 24` (`1 MULT18X18`) | `3%` |
| **rPLL** | `3 / 4` (`u_pll_soc`, `u_pll_vid`, `u_qddr3`) | `75%` |
| **I/O Ports** | `107 / 207` | `52%` |

### Static Timing Analysis (`50,516` paths / `24,406` endpoints analyzed)

- **Setup Violated Endpoints:** `0` (`0.000 ns` TNS across all clock domains)
- **Hold Violated Endpoints:** `0` (`0.000 ns` TNS across all clock domains)

| Clock Domain | Constraint | Actual Fmax | Logic Levels |
| :--- | :--- | :--- | :--- |
| `clk_27` | `27.000 MHz` | `83.739 MHz` | `9` |
| `eth_ref_clk` | `50.000 MHz` | `141.005 MHz` | `7` |
| `ulpi_clk` | `59.999 MHz` | `63.775 MHz` | `15` |
| `clk_25` (SoC) | `18.000 MHz` | `19.257 MHz` | `37` |
| `pix_clk` (HDMI) | `108.000 MHz` | `129.891 MHz` | `7` |
| `ddr_clk_x1` (QuickDDR3) | `74.250 MHz` | `79.761 MHz` | `12` |
