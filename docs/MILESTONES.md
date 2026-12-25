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
