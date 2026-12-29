<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# NimbusPrime Hardware Bring-Up Guide (Tang Primer 20K Dock)

This guide covers building, packaging, flashing, and operating **NimbusPrime** on the **Sipeed Tang Primer 20K** core module (`GW2A-LV18PG256C8/I7`) mounted on the **Dock** carrier board.

## 1. Prerequisites & Media Preparation

NimbusPrime does **not** redistribute copyrighted RM Nimbus BIOS ROMs or MS-DOS disk images. Validate and stage your local ROM pairs and floppy images into `build/` before packaging flash:

```sh
make check-media NIMBUS_MEDIA_DIR=/path/to/nimbus
```

That step extracts `build/nimbus_v132f.rom`, `build/nimbus_v131a.rom`, `build/nimbus_v140d.rom` (64 KB interleaved ROMs), and `build/nimbus_welcome_raw.img` if found under `NIMBUS_MEDIA_DIR`.

## 2. Building & Packaging (`gw_sh` + `mk_flash_tp20k.py`)

```sh
# 1. Build full SoC bitstream (18.000 MHz SoC, 640x512@60 HDMI, 8087 FPU off by default)
make bit-tp20k

# Optional flags:
#   VIDEO_MODE=0   -> 1280x1024@60 HDMI (108.000 MHz pixel clock)
#   VIDEO_MODE=1   -> 1280x720@60 HDMI (74.250 MHz pixel clock)
#   ENABLE_FPU=1   -> Compile-time 8087 FPU enable

# 2. Build Stage-2 control firmware (ctrl.bin) and pack W25Q32 partitions:
#    Produces build/pnfw.bin (@ 0x1C0000), build/pncf.bin (@ 0x380000),
#    and build/pnrm.bin (@ 0x300000) when ROMs are present in build/
make flash-prep-tp20k

# 3. Verify packager header formats & FNV-1a checksums match boot.c:
make test-m6-pack
```

## 3. JTAG Detection & Flashing (`openFPGALoader`)

Verify the onboard BL702 USB-JTAG probe and SPI flash before programming:

```sh
openFPGALoader -b tangprimer20k --detect -f
```

### Option A: Optional Volatile Smoke Check
```sh
make bit-smoke-tp20k
openFPGALoader -b tangprimer20k build/gowin_smoke/smoke_tp20k/impl/pnr/smoke_tp20k.fs
```

### Option B: Persistent SPI Partitions (`boot.c` UART Rescue Loader + SRAM Bitstream) or `make flash-tp20k`

Note on Tang Primer 20K Dock BL702 USB-JTAG bridges: the onboard BL702 enters external-SPI-flash mode at `6 MHz`, which can suffer single-bit glitches when programming or verifying flash directly over JTAG. Always load SRAM bitstreams at `1.5 MHz`:

```sh
openFPGALoader -b tangprimer20k --freq 1500000 -m build/gowin_tp20k/nimbusprime_tp20k/impl/pnr/nimbusprime_tp20k.fs
```

Stage-1 bootloader (`fw/boot/boot.c`, `1,916 / 2,048 B`) probes SPI flash via the SoC's `3.0 MHz` hardware SPI master (`clk_div=2` in `fw/ctrl/spi_flash.c`) and exposes a checksummed `BOOT`/`FLSH` UART rescue protocol (`115200 8N1`). It enters rescue mode automatically whenever `0x1C0000` does not hold a valid `PNFW` image, or on demand when `'!'` is sent during the ~400 ms rescue window after `J=...` (skipped in Verilator). Stage-2 control firmware also supports Ethernet TFTP self-flashing to `0x1C0000` with FNV-1a readback verification (push any filename starting with `pnfw`, e.g. `pnfw.bin`). If your JTAG probe writes SPI flash cleanly, `make flash-tp20k` programs all partitions in sequence:

| Offset | Size | File | Contents |
| :--- | :--- | :--- | :--- |
| `0x000000` | `~907 KB` | `nimbusprime_tp20k.fs` | GW2A-18C FPGA bitstream (`-f --skip-reset`) |
| `0x1C0000` | `~84 KB` | `build/pnfw.bin` | `PNFW` 16 B header + `ctrl.bin` (`--external-flash -o 0x1C0000`) |
| `0x300000` | `~196 KB` | `build/pnrm.bin` | `PNRM` 1..4 × 64 KB RM Nimbus BIOS slots (if present) |
| `0x380000` | `48 B` | `build/pncf.bin` | `PNCF` v2 default checksummed `ER59256` NVRAM + settings (incl. audio atten/mute) |

For fast bitstream iteration once `pnfw.bin` and `pnrm.bin` are already in SPI flash:

```sh
make flash-sram-tp20k
```

## 4. Debug UART (`115200 8N1`) Expected Boot Sequence

Connect a serial terminal (`115200 8N1`, no flow control) to the Dock BL702 USB-UART port (`M11` TX, `T13` RX) before resetting (`S0` button or `openFPGALoader -b tangprimer20k -r`):

1. Stage-1 Bootloader (`fw/boot/boot.c` from `2 KB` `boot_sram`):
   Sweeps `PSDA` (`0..15`) via `0x1000_0028[4:0]` (`ddr_sw_rst` + `psda_in[3:0]`), logs the 16-step write-eye bitmask, selects the eye center (`P=7`, `157.5°` inside `[5..10]` on verified Dock silicon), probes SPI flash JEDEC ID (`000B4017` on `XT25F64B`), and loads Stage-2 (`PNFW`) from `0x1C0000`:
   ```text
   [TP20K-BOOT] C=64643434 E=0 EYE=0000011111100000 P=00000007 DDR3 OK J=000B4017 OK -> 0x80190000
   ```
2. Stage-2 Control Plane (`fw/ctrl/`, DDR3-XIP at `0x8019_0000`):
   ```text
   === NimbusPrime TP20K Control Plane (ID=0x4E502001) ===
   [DDR3] QuickDDR3 init_done OK
   [SPI] Loaded PNCF NVRAM & config   (or: Using default ER59256 NVRAM)
   [SPI] Loaded BIOS slot 0 (v1.32f)
   [SD] ...                            (scans Core TF slot if card inserted)
   [NET] PHY addr=00000001 ID=0x0000001C, waiting for link
   [USB] PHY=0424:0006 dbg=01 rx=00
   [USB] Root HS (480M) attach       (or: FS (12M) attach)
   [USB] <VIDPID> cfg=01 tot=...
   [USB] <VIDPID> Kbd Mouse
   [BOOT] RM Nimbus PC-186 released from reset!
   [NET] Link UP, settling...
   [NET] DHCP IP <board-ip> (TFTP:69 HTTP:80 SIOB:6186)
   ```

## 5. Dock Hardware Interfaces, LEDs, and Buttons

### Onboard LEDs (`led_n[5:0]`, Active-Low)
| Signal | Pin | Active State Meaning |
| :--- | :--- | :--- |
| `led_n[0]` | `L16` | Red fault LED (on if Stage-1 sees `DDR3 FAIL`, `BAD PNFW`, or `BAD SUM`) |
| `led_n[1]` | `L14` | Green running LED (set by `board_init_all()` once DDR3 passes) |
| `led_n[2]` | `N14` | Blue boot LED (Stage-1 & early Stage-2 init) |
| `led_n[3]` | `N16` | `ddr_calib_err` (lit if QuickDDR3 calibration failed) |
| `led_n[4]` | `A13` | `ddr_init_done` (lit when QuickDDR3 completes calibration) |
| `led_n[5]` | `C13` | `pll_locked` (lit when both SoC `18 MHz` and Video PLLs are locked) |

### Pushbuttons (`btn_n[4:0]`, Active-Low)
- `btn_n[0]` (`T10`, `LVCMOS33`): Global FPGA/board reset (`S0`).
- `btn_n[1..4]` (`T3`, `T2`, `D7`, `C7`, `LVCMOS15`): OSD / user trigger (`S1..S4`).

### Peripherals
1. **HDMI & Floating `70×21` OSD (`F12`):** `640×512@60` (`VIDEO_MODE=2`, default), `1280×1024@60` (`VIDEO_MODE=0`), or `1280×720@60` (`VIDEO_MODE=1`) TMDS video + `80×25` OSD overlay.
   - Toggle OSD with `F12` (HID modifiers are isolated from the Nimbus while the OSD is open). Navigate menus with Arrow keys, `Enter`, `Esc`, `PgUp`/`PgDn`, `Home`/`End`, and `Tab` (with inline ASCII text entry modals for filenames/labels).
   - **10-Item Main Menu:** Disks (mount/eject/blank 720 KB FAT12/Save As/Flush All), File Manager (SD/USB browse, mkdir, rename, delete, SD↔USB copy with progress bar), Format Media (double-confirmed FAT32/FAT16 MicroSD & USB formatter + SASI RAMDisk reformat), Audio (volume slider & mute), System Settings (`PNCF` v2), RTC (`PCF8573`) & `ER59256` NVRAM editor, 5 Hz CPU Status & DDR3 Hex Monitor, and Network/HW Info.
   - **Write-Back Cache:** Disk images mounted from MicroSD or USB use sector-level dirty bitmaps in DDR3 with a `1.5 s` lazy idle flush (`4` sectors/poll), synchronous flush before eject/remount/format/reset, manual Flush Now (`~w` over UART/HTTP), and Save As.
2. **Core MicroSD Slot (`SPI`, `CMD9`/`CMD24`):** Format a card FAT16 or FAT32 (or use the OSD formatter) and place files in the root directory or subdirectories (browsable via the OSD):
   - `DRVA.IMG` (mounted on Floppy `A:`, up to `720 KB`)
   - `DRVB.IMG` (mounted on Floppy `B:`, up to `720 KB`)
   - `SASI.IMG` (streamed into `64 MB` DDR3 SASI RAMDisk)
   - `BIOS.ROM` (optional `64 KB` Nimbus BIOS override when `PNRM` is absent or for testing)
   - Any other `*.IMG` (`<= 720 KB`) is auto-mounted on `A:` if `DRVA.IMG` is not present.
3. **USB-OTG Host (`USB3317` ULPI):**
   - Supply `5 V` VBUS on the Dock Type-C OTG port (or use a powered USB 2.0 hub / OTG power Y-cable if the Dock board does not source `5 V` VBUS on Type-C OTG).
   - Supports **direct** connection of High-Speed (`480 Mbps`), Full-Speed (`12 Mbps`), and Low-Speed HID devices — including USB HID KVM gadgets and composite **Logitech Unifying Receiver (`046d:c52b`)** (Boot Keyboard + Boot Mouse polled concurrently) — as well as a **USB 2.0 High-Speed Hub** (with `SPLIT` transactions for downstream LS/FS Unifying/HID devices and direct HS Mass Storage `*.IMG` scanning).
4. **Ethernet (`RTL8201F` 10/100 RMII):**
   - Uses W25Q32 Unique-ID derived unicast MAC `02:4E:50:xx:xx:xx`.
   - Obtains an IPv4 address via DHCP (with APIPA fallback), serves the HTTP control/console UI (`GET /`, `GET /status`), replies to ICMP echo (`56..1400 B`), and accepts TFTP uploads (`tools/nimbusprime_net.py` with RFC 1350 retransmit for `drvA.img`, `drvB.img`, `sasi.img`, `bios.rom`, and `pnfw.bin` self-flashing to `0x1C0000`) and Z80-SIO Ch B UDP bridging:
     ```sh
     python3 tools/nimbusprime_net.py --host <board-ip> put drvA.img build/nimbus_welcome_raw.img
     ```
     (Use static `192.0.2.186` in Verilator simulation.)
5. **Audio (`PT8211` DAC + `LPA4809` PA):** Outputs 16-bit stereo Nimbus AY-8910 / MSM5205 / sound audio on the Dock 3.5 mm jack with 4-bit hardware attenuation (`NMB_CTRL[15:12]`) and `pa_en = !audio_mute` gating (`NMB_CTRL[11]`). Global hotkeys work even with the OSD closed: `Shift+F10` (Mute), `Shift+F11` (Vol-), `Shift+F12` (Vol+), and USB HID media keys (`0x7F`/`0x80`/`0x81`).
   - All `~` UART/HTTP commands remain backward-compatible (`~?` help, `~m` mute, `~-`/`~+` volume, `~w` flush all dirty write-back sectors).
6. **PMODs & RM2 Reservation:** All 4 Dock PMOD headers remain unencumbered, with half of one PMOD (4 I/O pins + `3V3`/`GND`) reserved for an adapted RM2 wireless module.

## 6. Troubleshooting

| Symptom | Likely Cause & Fix |
| :--- | :--- |
| `[TP20K-BOOT] BAD PNFW` + Red LED | Missing or stale `pnfw.bin` at `0x1C0000`. Run `make flash-prep-tp20k` and re-flash `0x1C0000`. |
| `[TP20K-BOOT] BAD SUM` + Red LED | Incomplete flash write at `0x1C0000` (`ctrl.bin`). Re-flash `pnfw.bin` with `--verify`. |
| `[TP20K-BOOT] DDR3 FAIL` or `led_n[3]` lit | QuickDDR3 calibration failure; verify `u_qddr3` PLL lock (`led_n[5]`/`led_n[4]`) and power supply current. |
| `[SPI] No PNRM BIOS pack @ 0x00300000` | No ROMs packed at `0x300000`. Run `make check-media` + `make flash-tp20k`, or place `BIOS.ROM` (`64 KB`) on MicroSD root or upload via TFTP (`bios.rom`). |
| Unifying receiver / USB device not detected | Check `5 V` VBUS power at the Type-C OTG port; try a powered USB 2.0 hub or OTG power injector. |
