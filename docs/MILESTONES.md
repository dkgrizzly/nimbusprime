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
| **M7** | Hardware audio volume/mute RTL (`NMB_CTRL[15:11]`, `pa_en`), `PNCF` v2 (`48 B`), floating `70×21` multi-page OSD, RTC/NVRAM editor, 5 Hz CPU/DDR3 monitor | **Complete** |
| **M8** | Full R/W FAT16/FAT32 engine (`test-m8-fat`), SD `CMD24`/`CMD9` & USB `WRITE(10)`/`READ CAPACITY(10)`, `1.5 s` lazy write-back cache, File Manager, double-confirmed formatter | **Complete** |

## Live Hardware Bring-Up Summary (M6, Tang Primer 20K Dock)

- **QuickDDR3 Silicon Fixes (`GW2A-18C`):** `PLL_L[0]` placement (`constraints/tang_primer_20k_dock.cst`), `CLKOUTD_SRC="CLKOUTP"` + preserved `hclk_stop_ce` dual-`DHCEN` gating (`rtl/third_party/quickddr3/ddr3_pll_gw2a.v`) eliminating 1-FCLK write-word shifts, and dynamic 16-step `PSDA` calibration (`0x1000_0028[4:0]` = `ddr_sw_rst` + `psda_in[3:0]`) empirically finding passing steps `[5..10]` (`EYE=0000011111100000`, `135°`) and centering at `P=7` (`157.5°`).
- **Stage-1 Bootloader & Hardware SPI (`fw/boot/boot.c`, `1,916 / 2,048 B`):** Prints DDR3 telemetry (`C=`, `E=`, `EYE=`, `P=`), probes `XT25F64B` JEDEC ID (`000B4017`) at `3.0 MHz` (`clk_div=2` in `fw/ctrl/spi_flash.c`), exposes a `'!'` UART rescue entry window (~400 ms after `J=...`), and provides checksummed `BOOT`/`FLSH` UART rescue loading (`pnfw.bin` `@ 0x1C0000`, `pnrm.bin` `@ 0x300000`, `pncf.bin` `@ 0x380000`, all `FOK` first try). Stage-2 also supports TFTP `pnfw.bin` self-flashing with FNV-1a readback verification.
- **640×512@60 HDMI Mode (`VIDEO_MODE=2`, default):** Added `640×512@60` (`27.000 MHz` `pix_clk`, `135.000 MHz` `clk_tmds_5x`, `640×500` active Nimbus centered with 6 px top/bottom border, `80×25` OSD overlay) plus dedicated `rst_hdmi_n` `OSER10` reset in `dvi_tx_gowin.v`, propagated `VIDEO_MODE` through `nimbusprime_soc.v` / `nimbus_machine.v`, and updated `/status` and OSD banner.
- **USB3317 480 Mbps High-Speed Bring-Up (`u_pll_ulpi` + `u_wait_zero`):** Added a 1:1 `rPLL` (`u_pll_ulpi` on `T15` / `RPLL1_T_in`, `CLKOUTP` with `PSDA_SEL="1110"` = `-45°`) to put `ulpi_clk_int` on `PRIMARY` global routing (eliminating `PR1014` generic-routing skew) and refactored `u_wait_tmo` to a registered `u_wait_zero` flag (raising `ulpi_clk_pll` Fmax from `55.69 MHz` to `83.625 MHz`). Fixed HS `RXCMD.RxEvent == 2` disconnect detection, `0x50 -> 0x45` FS fallback, `512 B` config descriptor parsing, `PID_NYET` Status OUT handling, `OTG_CTRL = 0x66`, and hotplug `u_line_st` wiping. Verified live 480 Mbps High-Speed USB HID KVM enumeration (`38EB:0005 Kbd Mouse`) with working keyboard input and Welcome Disk (`737,280 B`) TFTP upload & mount on `A:`.
- **Live Autonomous Bring-Up Verified:** Cold Stage-1 -> Stage-2 boot (`PNCF` NVRAM + `PNRM` BIOS `v1.32f`), `[BOOT] RM Nimbus PC-186 released from reset!`, `RTL8201F` RMII link up (`PHY addr=0x01, ID=0x001C`), DHCP IPv4 lease, ICMP echo (`56..1400 B`, `0%` loss), HTTP `GET /status` (`640x512`, `64 MB` `2x32M` RAMDisk, `fpu_8087`, `ibm_util`) + Web UI, live Welcome Disk (`737,280 B`) TFTP upload & mount, and live USB-OTG HS KVM keyboard/mouse enumeration & keyboard input.

## OSD & Storage Management Summary (Phase 1 / M7 & Phase 2 / M8)

- **Phase 1 — Audio RTL, `PNCF` v2 & Floating `70×21` OSD (`4f0179a`):**
  - Added 4-bit hardware audio attenuation (`NMB_CTRL[15:12]`) and mute (`NMB_CTRL[11]`) in `nimbus_ahb_bridge.v` / `nimbus_ay8910.v` (`(pcm_signed * audio_gain)[19:4]`), gating `pa_en = !audio_mute` in `nimbusprime_soc.v` (verified in `tb_nimbus_m3_unit.v`).
  - Upgraded `PNCF` persistence to v2 (`48 B`, auto-migrating v1 `44 B`) with audio attenuation/mute and added `spi_reset_nvram_defaults()`.
  - Built centered floating `70×21` multi-page OSD (`fw/ctrl/kvm_osd.c`) with HID modifier isolation while open, global audio hotkeys (`Shift+F10/F11/F12` + HID media keys), read-only hierarchical FAT16/FAT32 browser (`fw/ctrl/fat_fs.{h,c}`), `PCF8573` RTC & `ER59256` NVRAM editor, and 5 Hz CPU status & DDR3 hex monitor.
- **Phase 2 — Full R/W FAT16/FAT32, Write-Back Cache, File Manager & Formatter:**
  - Added `sd_card_write_sector()` (`CMD24`), `sd_read_csd_sectors()` (`CMD9` v1/v2 with bounded token wait), `usb_msc_write_sector()` (`SCSI WRITE(10)`), and `usb_msc_read_capacity()` (`SCSI READ CAPACITY(10)`), plus `CMD9` CSD v2.0 support in Verilator `SdCardSim`.
  - Extended `fw/ctrl/fat_fs.{h,c}` to a host-testable R/W FAT16/FAT32 engine (`mkdir`, `rename`, `delete`, unaligned RMW writes for `+13 B` `PCM\0`, same-volume & SD↔USB copy with progress callback, MBR+VBR+FSInfo+FAT1/FAT2 volume formatting) verified by `sim/tests/test_fat_fs.c` (`make test-m8-fat`).
  - Added sector-level DDR3 write-back cache (`g_wb[3]`, dirty bitmaps in `fw/ctrl/blk_srv.c`) with `1.5 s` lazy idle flush, synchronous flush on eject/remount/blank/format/reset, manual Flush All (`~w`), and Save As.
  - Extended the `70×21` OSD to a 10-item Main Menu with full File Manager, double-confirmed FAT32/FAT16 MicroSD & USB formatter, SASI RAMDisk reformat, and inline ASCII input/confirm modals (`build/pnfw.bin` `~84 KB`, flashed to `0x1C0000` with `FOK` and verified live).

## Final GW2A-18C Place-and-Route & Timing Closure (`bit-tp20k`, `VIDEO_MODE=2`, `ENABLE_FPU=0`)

Production bitstream `build/gowin_tp20k/nimbusprime_tp20k/impl/pnr/nimbusprime_tp20k.fs` (`18.000 MHz` SoC, `74.250 MHz` QuickDDR3 `FREQ_MODE=1`, `27.000 MHz` `640x512@60` HDMI, `60.000 MHz` ULPI via `u_pll_ulpi`, `50.000 MHz` RMII, `ENABLE_FPU=0`):

| Resource | Usage (`GW2A-LV18PG256C8/I7`) | Utilization |
| :--- | :--- | :--- |
| **Logic** | `19,445 / 20,736` (`17,413 LUT, 1,492 ALU, 90 RAM16`) | `94%` |
| **Registers (FF)** | `7,587 / 16,173` (`7,566` Logic FF + `21` I/O FF, `0` Latches) | `47%` |
| **CLS** | `10,210 / 10,368` | `99%` |
| **BSRAM** | `43 / 46` (`3 SP, 12 SDPB, 26 DPB, 2 pROM`) | `94%` |
| **DSP** | `1 / 24` (`2 MULT18X18`) | `5%` |
| **rPLL** | `4 / 4` (`u_pll_soc`, `u_pll_vid`, `u_qddr3`, `u_pll_ulpi`) | `100%` |
| **I/O Ports** | `107 / 207` | `52%` |

### Static Timing Analysis

- **Setup Violated Endpoints:** `0` (`0.000 ns` TNS across all clock domains)
- **Hold Violated Endpoints:** `0` (`0.000 ns` TNS across all clock domains)

| Clock Domain | Constraint | Actual Fmax | Logic Levels |
| :--- | :--- | :--- | :--- |
| `clk_27` | `27.000 MHz` | `98.690 MHz` | `9` |
| `eth_ref_clk` | `50.000 MHz` | `139.723 MHz` | `8` |
| `ulpi_clk_pll` | `59.999 MHz` | `81.774 MHz` | `9` |
| `clk_25` (SoC) | `18.000 MHz` | `18.537 MHz` | `38` |
| `pix_clk` (HDMI) | `27.000 MHz` | `127.910 MHz` | `8` |
| `ddr_clk_x1` (QuickDDR3) | `74.250 MHz` | `75.934 MHz` | `16` |
