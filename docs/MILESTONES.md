<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# PanoNimbus Milestone Roadmap

All milestones follow a **sim-first** methodology: verified in Icarus Verilog, Verilator, and Python host testbenches before Xilinx ISE 14.7 synthesis/timing closure and hardware bring-up on **Panologic G2 Rev B** (default) and **G2 Rev C** (optional).

## Status Summary

| Milestone | Scope | Status |
| :--- | :--- | :--- |
| **M0** | Repo Bootstrap, Docs, G2B/G2C Constraints, Reusable G2 RTL, `Hazard3`/`Next186`, Media Validator & G2 Smoke Tests | **Complete (Sim Verified)** |
| **M1** | Core RTL Nimbus (`Next186` + `nimbus_pcb186` HW DMA0/1 + `$0080` MMU/L1 Cache + `IPC/NVRAM` + `Z80-SIO` + `IRQ`) & Real `v1.32f` BIOS Boot | **Complete (Sim Verified)** |
| **M2** | Hardware Video Gate Array (`$0000–$0031`, `40 KB` DP-BRAM VRAM) + `1280×1024@60` (`108 MHz`) DVI-I/VGA Scanout & `80×32` HW OSD | **Complete (Sim Verified)** |
| **M3** | `WD2793` FDC + `SASI/SCSI` HD (`DMA1`), `AY-3-8910` (`WM8750` I2S), Mouse Quadrature, `6522` VIA -> Boot `nimbus-welcome.img` (`v1.32f`/`v1.31a`/`v1.40d`) | **Complete (Sim Verified)** |
| **M4** | Full `Hazard3` Control Plane (`128 MB` DDR2 Calib, `CH7301C`/`WM8750` I2C, SPI `PNRM`/`PNCF`, DDC2 UART KVM + OSD, `USB3300`/`USB2514` HID + FAT32 MSC) | **Complete (Sim Verified)** |
| **M5** | Ethernet Networking (`88E1119R` GMII/MII): TFTP/HTTP Disk & BIOS Loader + `Z80-SIO` Ch B Serial-over-TCP / RM-Net Bridge | **Complete (Sim Verified)** |
| **M6** | Xilinx ISE 14.7 Timing Closure (`0` Errors on `BOARD=g2b` & `BOARD=g2c`), `pano_ldr` MultiBoot Flash Packaging & Hardware Bring-Up | **Complete (Timing Closed — 0 Errors)** |
| **M7** | `128 KB` Hazard3 TCM (`PORTB_SHARED_RW=1`), `64 MB` DDR2 SASI RAMDisk, Intel 8087 FPU (`ESC` -> 80-bit IEEE-754) & Clean-Room IBM Mode Utility Board (PN 20162) | **Complete (Sim Verified & Timing Closed — 0 Errors)** |
| **M8** | G1 Option A Low-BRAM Core Modes (`BIOS_IN_EXT=1`, `L1=4 KB`, `OSD_COMPACT=80×25`, `MCLK_USB_12M=1`) | **Complete (Sim Verified)** |
| **M9** | G1 Board Support RTL & Unified Single-Clock SoC (`lpddr_ctrl`, `lpddr_phy_s3e`, `isp1760_bridge`, `icache_g1`, `lpddr_arbiter`, `panonimbus_g1_soc`) | **Complete (Elab Verified)** |
| **M10** | G1 Stage-1 `boot_g1` (`728 B`), LPDDR-XIP `ctrl_fw_g1`, `ISP1760` USB Driver & Full G1 Verilator SoC Sim | **Complete (Sim Verified)** |
| **M11** | G1 Xilinx ISE 14.7 Timing Closure (`0` Errors on `XC3S1600E-5FGG320C`: `108 MHz` VGA, `100/50 MHz` LPDDR, `16.667 MHz` SoC) | **Complete (Timing Closed — 0 Errors)** |
| **M12** | G1 Unified `1 MB`/`4 MB` SPI Flash Packager (`mk_flash_g1.py`), Bounds Tests, Full Documentation & Regression | **Complete (Verified)** |
| **Post-M12** | Hardware Bring-Up, KVM/OSD Polish, DHCP, HTTP `xterm.js` Console & SIO/8 MHz Pacing Fixes | **Complete (Hardware Verified on G1)** |

---

## Milestone Details

### M0 — Repo Bootstrap, Constraints, Reference RTL & G2 Smoke Tests
- Initialize `~/panologic/panonimbus` with `GPL-3.0-or-later` license, `README.md`, `docs/ARCHITECTURE.md`, `docs/MILESTONES.md`, and hygiene validators (`tools/check_licenses.py`, `tools/check_privacy.py`).
- Port G2B/G2C pin constraints (`constraints/pano_g2.ucf`, `constraints/smoke_g2.ucf`), reusable G2 board RTL (`g2_clock_reset.v`, `g2_video_clkgen.v` updated to `108 MHz` `M=54/D=25`, `g2_audio_clkgen.v`, `dvi_ch7301_tx.v`, `ddr2_ctrl.v`, `ddr2_phy_s6.v`, `ulpi_usb_host.v`, `eth_mac.v`, `spi_master.v`, `idt_i2c_ctrl.v`, `boot_sram.v`, `timer_irq.v`, `gpio_ctrl.v`, `uart_dbg.v`), `Hazard3`, `Next186`, and DDR2/ULPI sim models.
- Add `tools/check_nimbus_media.py` to validate user-supplied `v1.32f`/`v1.31a`/`v1.40d` interleaved ROM pairs, emit flat `64 KB` BIOS images under `build/`, and validate `PCM\0` / raw floppy images (`nimbus-welcome.img`).
- **Verification:** `make check-licenses check-privacy test-smoke-g2 test-next186-compile check-media`.

### M1 — Core RTL Nimbus Compute, Banking, IPC/NVRAM, Z80-SIO & `v1.32f` BIOS Boot
- Build `nimbus_pcb186.v` (adding full hardware DMA0 & DMA1 masters on top of `pcb186.v`), `nimbus_mmu_mem.v` (`$0080` banking, `64 KB` BIOS BRAM, `16 KB` L1 cache), `nimbus_ipc.v` (`8031` IPC + `ER59256` NVRAM), `nimbus_sio.v` (`Z80-SIO/2`), and `nimbus_irq_ctrl.v` (`$0092` mask + `INT0` cascade).
- **Verification:** Unit testbenches + Verilator boot of unpatched interleaved `v1.32f` BIOS past reset, `UMCS`, RAM bank probe, NVRAM checksum verification, and timer/IRQ setup.

### M2 — Hardware Video Gate Array, `1280×1024@60` DVI-I/VGA Scanout & HW OSD
- Implement `nimbus_vga.v` (all 7 update modes + XOR + IGRB palette + `40 KB` dual-port BRAM VRAM) and `1280×1024@60` (`108 MHz`) pixel-exact integer scaler (`2×H×4×V` / `4×H×4×V` + `12 px` border) + `80×32` hardware OSD compositor driving `dvi_ch7301_tx.v`.
- **Verification:** Unit tests for every VGA mode + Verilator PNG frame capture of the real `v1.32f` RM Nimbus sign-on screen at `1280×1024` (with and without OSD).

### M3 — Storage, Audio, Mouse/VIA RTL & Real `nimbus-welcome.img` Boot
- Implement `nimbus_fdc_if.v` (`WD2793` + `512 B` buffer + `DMA1` `DRQ`), `nimbus_sasi_if.v` (`SASI/SCSI` + `4 KB` FIFO + `DMA1` `DRQ`), `nimbus_ay8910.v` (`2 MHz` PSG -> `WM8750` Philips I2S + keyboard bit-bang), `nimbus_mouse_js.v`, and `nimbus_via6522.v` (`INT3`).
- **Verification:** Verilator boots `nimbus-welcome.img` (`PCM\0`) to MS-DOS / RM Welcome Desktop across `v1.32f`, `v1.31a`, and `v1.40d`, capturing PNG frames, non-zero I2S audio, XT keyboard input, mouse cursor motion, and SASI HD R/W.

### M4 — Full `Hazard3` Control Plane, DDR2, SPI BIOS/NVRAM, DDC2 KVM & USB 2.0
- Integrate `panonimbus_soc.v` and `panonimbus_g2_top.v` with `fw/ctrl/` on `Hazard3`: `128 MB` DDR2 `rd_tap` calibration, `CH7301C` DVI-I/VGA & `WM8750` I2C init, SPI flash `PNRM` BIOS pack & `PNCF` NVRAM persistence, DDC2 UART KVM + interactive OSD menu, and `ulpi_usb_host` (`USB2514` hub + HID keyboard/mouse/gamepad + FAT32 USB Mass Storage).
- **Verification:** Full-SoC Verilator test with simulated SPI flash and virtual USB hub + HID + FAT32 stick containing `nimbus-welcome.img`, testing OSD BIOS/disk switching, NVRAM save/reload, and `eth_rst_dropped=0`.

### M5 — Ethernet Networking (`88E1119R` GMII/MII)
- Implement lightweight IPv4/UDP/TCP/TFTP/HTTP stack on `Hazard3` (`eth_mac`): TFTP/HTTP loading of floppy/HD/BIOS images into DDR2, `Z80-SIO` Ch B Serial-over-TCP / RM-Net UDP bridge, and remote status/KVM commands.
- **Verification:** Verilator virtual GMII/MII testbench loading `nimbus-welcome.img` over TFTP/HTTP into DDR2 and booting it, plus bidirectional `Z80-SIO` Ch B TCP/UDP loopback.

### M6 — Xilinx ISE 14.7 Timing Closure, MultiBoot Flash Packaging & Bring-Up
- Close timing (`0` errors) in Xilinx ISE 14.7 on `BOARD=g2b` (`XC6SLX150-2`) and `BOARD=g2c` (`XC6SLX100-3`) across `125 MHz` GMII, `108 MHz` DVI-I/VGA, `100 MHz` DDR2, `50 MHz` SoC, and `25 MHz` Next186 domains.
- Build `tools/mk_flash_g2.py` to generate `pano_ldr`-safe MultiBoot flash images (protecting locked factory MAC `0x8C0000`/`0x6B0000` and `pano_ldr` settings `0xFC0000`/`0x7F0000`) and finalize hardware bring-up documentation.

### M7 — 128 KB TCM, 64 MB SASI RAMDisk, Intel 8087 FPU & IBM Mode Utility Board (PN 20162)
- **128 KB Hazard3 TCM (`PORTB_SHARED_RW=1`):** Expanded `boot_sram.v` to `128 KB` (`BOOT_ADDR_BITS=15`, `ctrl.ld`) with a single shared Port B RAM (`142/268` `RAMB16BWER` = 52%, down from `206` duplicated) and unconditional Port B reads so `db_req` is off the `ENB` critical path (`ctrl_64k.ld` retained as fallback).
- **64 MB DDR2 SASI RAMDisk:** Multi-LUN SASI server (`fw/ctrl/blk_srv.c`) over `0x8200_0000–0x85FF_FFFF` (`2×32 MB` LUN 0/1 FAT16 default for MS-DOS 3.10C or `1×64 MB` LUN 0 toggled via `~d`, LUN ≥ 2 returns `CHECK CONDITION 0x02`).
- **Intel 8087 FPU:** Hardware `ESC` (`0xD8–0xDF`) intercept in `Next186_CPU` -> pure RV32IC 80-bit IEEE-754 engine in `fw/ctrl/fpu8087.c` (no libgcc soft-float), `$0080` banking translation, and 1-cycle `nimbus_mmu_mem` L1 cache invalidation (`NMB_MMU_INV`). Toggleable via `~f`.
- **Clean-Room IBM Mode Utility Board (PN 20162):** `rtl/nimbus/nimbus_ibm_util.v` (`$0030–$003F`), 0-slip synchronous NMI trapping on `$0021`, `$0040–$0043`, `$0060–$0063`, `$0378–$037F`, `$03B4–$03BA`, `$03D4–$03DA`, `$03F8–$03FF` with 2-slot capture and even 16-bit word-OUT splitting, plus Philips `PCF8573` I2C slave RTC (`0xD0`/`0xD1`). Documented in [docs/IBM_UTILITY_BOARD.md](IBM_UTILITY_BOARD.md) and toggleable via `~u`.
- **ULPI Turnaround Timing Fix:** Decoupled `chirp_tmo`, `chirp_k_cnt`, `u_err_*`, `u_rx_*`, and `u_hs_chirp_ok` clears from combinational `ulpi_dir` inside `U_IDLE` in `rtl/usb/ulpi_usb_host.v`, closing `USB_ULPI_IN` cleanly on both boards.
- **Verification & Timing:**
  - Verilator/Icarus: `make test-m7-unit test-m7-soc` plus full regression (`test-m0`, `test-m1-unit`, `test-m2-vga-unit`, `test-m3-unit`, `test-m4-g2-elab`, `test-m4-soc`, `test-m5-eth`, `test-m6-pack`).
  - **G2 Rev B (`XC6SLX150-2FGG484`):** `Timing errors: 0, Score: 0` (`clk_50 +0.397 ns`, `clk_25 +0.270 ns`, `clk_108 +0.323 ns`, `clk_100 +0.678 ns`, `clk_125 +0.918 ns`, `eth_rxc +1.039 ns`, `USB_ULPI_IN +0.629 ns`, `23,179` LUTs, `10,080` FFs, `142` `RAMB16BWER`, `1` `DSP48A1`, `12/16` `BUFG`, `.bin` `3,579,422 B`).
  - **G2 Rev C (`XC6SLX100-3FGG484`):** `Timing errors: 0, Score: 0` (`clk_50 +0.165 ns`, `clk_25 +3.490 ns`, `clk_108 +0.174 ns`, `clk_100 +0.513 ns`, `clk_125 +0.426 ns`, `eth_rxc +1.458 ns`, `USB_ULPI_IN +0.014 ns`, `23,122` LUTs, `9,922` FFs, `142` `RAMB16BWER`, `1` `DSP48A1`, `12/16` `BUFG`, `.bin` `2,893,156 B`).

### M8–M12 — Panologic G1 Option A Port (`XC3S1600E-5FGG320C`)
- **M8 (`1421382`):** Parameterized low-BRAM Option A modes preserving G2 defaults (`BIOS_IN_EXT=1`, `L1_ADDR_BITS=10`, `OSD_COMPACT=1`, `MCLK_USB_12M=1`). Verified via `test-m8-g1-core`.
- **M9 (`439d8dd`):** Ported `lpddr_ctrl.v`, `lpddr_phy_s3e.v`, `g1_clock_reset.v`, `spi_over_jtag_g1.v`; added 0-BRAM `isp1760_bridge.v`, `4 KB` `icache_g1.v`, `lpddr_arbiter.v`, `panonimbus_g1_soc.v`, `panonimbus_g1_top.v`, and fixed `eth_mac.v` `RX_RING_BITS=1` init loop. Verified via `test-m9-g1-elab`.
- **M10 (`d57cff7`):** Implemented `boot_g1` (`728 B` in `8 KB` `boot_sram`: LPDDR `rd_tap` calibration + `PNFW` FNV-1a loader + `fence.i`), `ctrl_fw_g1` (`30,384 B` LPDDR-XIP @ `0x8019_0000`), and `usb_isp1760_g1.c`. Verified end-to-end in `test-m10-g1-soc` (`idt=0x31170A`, `WM8750` `R8=1`, `ISP1760`, 8087 FPU, PN 20162, `24 MB` SASI RAMDisk, MII ARP/ICMP/HTTP).
- **M11 (`fd43a1c`):** Closed Xilinx ISE 14.7 timing (`Timing errors: 0, Score: 0`) on `XC3S1600E-5FGG320C` via:
  - `lpddr_phy_s3e.v`: 3 explicit `clk_100` `FDRE` reset fanout trees + 8 explicit `FDSE` nibble `oe_mux_nib` FFs.
  - `nimbus_osd_font.v` + `nimbus_vga.v`: 1-cycle synchronous `1024×8` Block ROM font (`1` `RAMB16`, lowercase pre-folded) + 6-stage `108.000 MHz` scanout pipeline (`0` LUT levels into BRAM `ADDRB`).
  - G1 `DCM_SP` `CLKDV_DIV=3.0` (`16.667 MHz` single-domain SoC, exact `12/25` `8.000 MHz` and `3/25` `2.000 MHz` Bresenham steps in `nimbus_core.v`/`nimbus_machine.v`), UART `baud_div=144`, I2C `div=41`.
  - **G1 Option A Measured Results (`XC3S1600E-5FGG320C`):** `NGDBUILD 0 errors / 0 warnings`, **`Timing errors: 0, Score: 0`** (`TS_idt_clk1 +0.027 ns`, `clk_100 +1.029 ns`, `clk_50 +6.502 ns`, `clk_25/16.67M +1.778 ns`, `clk_24 +12.044 ns`, `eth_rxc +31.847 ns`, `eth_txc +28.208 ns`, hold `0` err), `8,737` FFs (`29%`), `22,193` LUT4s (`75%`), `13,402` occupied slices (`90%`, `0%` unrelated), `36/36` `RAMB16` (`100%`), `175/250` IOBs (`70%`), `5` `ODDR2`, `8/24` `BUFGMUX`, `2/8` `DCM`, `1/36` `MULT18X18SIO`, `.bin` **`724,420 B`** (`62,012 B` spare below `0x0C0000`).
- **M12 (`1946158`):** Added `tools/mk_flash_g1.py` (`--flash-mb 1` / `4`), `tools/test_m12_pack_g1.py`, `pack-flash-g1` / `test-m12-pack-g1` targets, full G1/G2 documentation, and final regression.

### Post-M12 — Hardware Bring-Up, Remote Console & Bug Fixes
- **`e408dec`:** Added PanoMac `0xA5` 7-byte binary UART KVM protocol (keyboard + absolute/relative mouse + control) to `fw/ctrl/kvm_osd.c`.
- **`ae85060`:** Fixed OSD lowercase folding, missing punctuation glyphs in `rtl/video/nimbus_osd_font.v`, and the G1 Turbo speed label (`16.667 MHz [Turbo]`).
- **`102024d`:** Routed USB HID and binary UART KVM keys directly to OSD menu commands when OSD is active (`F12` toggle; menu keys consumed so they never leak to the Nimbus).
- **`ffad141`:** Added MDIO PHY link detection (`88E1119R` GMII/MII auto-sync on G2, `KSZ8721BL` MII on G1), non-blocking DHCP client (`panonimbus`, 20 s APIPA `169.254.x.x` fallback, RFC 5737 `192.0.2.186` in simulation), and dynamic OSD IP display.
- **`e62f96b`:** Added built-in HTTP `xterm.js` web serial console (`GET /`, `/index.html`, `/uart?since=`, `POST /uart`, offline plain-text fallback), 4-slot TCP HTTP server, console TX/RX rings (`4 KB` LPDDR `0x801F_E000` on G1, `2 KB` `.bss` on G2), expanded ASCII-to-XT injection, and TFTP mount polish.
- **`3f37790`:** Fixed Z80-SIO ChB Channel Reset (`0x18`) wiping `WR2` vector / `WR1[2]` SAV (eliminating `INT 00h` divide overflow on keystrokes) and fixed 8 MHz pacing lockup (6-bit Bresenham sums, ungated `cpu_io_rd_ungated`, and guarded `rd_hold_release` reset in `nimbus_vga.v`). Added ChB reset vector preservation regression to `sim/tb/tb_nimbus_m1_unit.v`.
- **Latest G1 ISE 14.7 Build (`3f37790`, `XC3S1600E-5FGG320C`):** `Timing errors: 0, Score: 0 (Setup/Max: 0, Hold: 0)`, min period `56.310 ns` (`17.759 MHz`), `8,736` FFs (`29%`), `22,171` LUT4s (`75%`), `13,170` occupied slices (`89%`, `0%` unrelated), `36/36` `RAMB16` (`100%`), `1/36` `MULT18X18SIO`, `.bin` **`723,920 B`** (`ctrl_fw_g1.elf`: `.text=41,842 B`, `.data=8 B`, `.bss=4,264 B` → `4,272 / 4,608 B` SRAM limit).
- **Note:** G2 bitstreams (`bit-g2b` / `bit-g2c`) have not yet been rebuilt since `ae85060` / `3f37790`.
