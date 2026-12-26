<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# PanoNimbus Hardware Bring-Up Guide (Panologic G2 Rev B & Rev C)

This guide covers building, flashing, connecting, and operating **PanoNimbus** (RM Nimbus PC-186 simulation + Hazard3 RV32IMC control plane) on **Panologic G2 Rev B** (`XC6SLX150-2FGG484`, default) and **Panologic G2 Rev C** (`XC6SLX100-3FGG484`).

---

## 1. Prerequisites & Media Preparation

PanoNimbus does **not** redistribute copyrighted RM Nimbus BIOS ROMs or MS-DOS disk images. Provide your own legally obtained ROM pairs and disk images:

```bash
# Validate interleaved BIOS ROM pairs (v1.32f, v1.31a, v1.40d) and welcome disk image
make check-media NIMBUS_MEDIA_DIR=/path/to/nimbus-media
```

This generates gitignored flat `64 KB` BIOS ROMs under `build/` (`nimbus_v132f.rom`, `nimbus_v131a.rom`, `nimbus_v140d.rom`).

---

## 2. Building Bitstreams & `pano_ldr` MultiBoot Flash Images

```bash
# Build Hazard3 control firmware, synthesize via Yosys 0.52, and close timing in Xilinx ISE 14.7:
make bit-g2b      # Panologic G2 Rev B (XC6SLX150-2) -> build/panonimbus_g2b.bin
make bit-g2c      # Panologic G2 Rev C (XC6SLX100-3) -> build/panonimbus_g2c.bin

# Pack pano_ldr-safe MultiBoot SPI flash images (bitstream + PNRM 3-BIOS pack + PNCF NVRAM):
make pack-flash
```

### SPI Flash Layout (`pano_ldr` Safe — NO Floppies in SPI)

| Board | Flash Size | Bitstream Slot | Factory MAC (Protected) | `PNRM` BIOS Pack (3×64 KB) | `PNCF` ER59256 NVRAM | `pano_ldr` Settings (Protected) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **G2 Rev B** | 16 MB (`M25P128`) | `0x480000–0x8BFFFF` | `0x8C0000` (read-only) | `0x900000–0x93FFFF` | `0x940000–0x94FFFF` | `0xFC0000–0xFFFFFF` (untouched) |
| **G2 Rev C** | 8 MB (`M25P64`) | `0x280000–0x5BFFFF` | `0x6B0000` (read-only) | `0x5C0000–0x5FFFFF` | `0x600000–0x60FFFF` | `0x7F0000–0x7FFFFF` (untouched) |

> [!CAUTION]
> Never erase or overwrite the factory MAC sector (`0x8C0000` on G2B / `0x6B0000` on G2C) or the `pano_ldr` settings sector (`0xFC0000` / `0x7F0000`). Only flash the bitstream (`0x480000` / `0x280000`), `PNRM` (`0x900000` / `0x5C0000`), and `PNCF` (`0x940000` / `0x600000`) regions, or install `build/panonimbus_g2b.bin` directly via `pano_ldr`.

---

## 3. Hardware Connections

1. **Video (`1280×1024@60`, `108.000 MHz`):**
   - **DVI0 (DVI-I):** Drives **both** digital DVI TMDS and analog VGA RGBHV simultaneously (`CH7301C` `0x76`: `0x21=0x09`, `0x49=0xC0`). Connect either a DVI monitor or a passive DVI-I-to-VGA adapter.
   - **DVI1 (Micro-HDMI):** Exact pixel-mirrored `1280×1024@60` output (`CH7301C` `0x75`).
   - RM Nimbus `640×250` scales cleanly `2×H × 4×V` (`1280×1000`) and `320×250` scales `4×H × 4×V` (`1280×1000`) centered with a `12 px` border top and bottom.
2. **Audio:** Connect headphones or line-out to the G2 3.5 mm green audio jack (`WM8750BL` 48 kHz 16-bit Philips I2S driven by the hardware `AY-3-8910` PSG).
3. **USB 2.0 (4-Port `USB2514` Hub):**
   - Plug a USB HID keyboard (and optional mouse) into any port. Press **`F12`** to toggle the `80×32` hardware OSD menu.
   - Plug a FAT16/FAT32 USB flash drive containing RM Nimbus floppy `.img` (`PCM\0` or raw 720 KB) files in the root directory. The first `.IMG` auto-mounts on **Drive A:** in DDR2 at boot.
4. **DDC2 Debug / KVM UART (115200 8N1):**
   - Connect a 3.3 V USB-UART adapter to the DVI1 (micro-HDMI) DDC2 pins: **TX (`AB19`)**, **RX (`AA21`)**, and **GND**.
   - Normal keystrokes forward straight to Nimbus keyboard input (`SIO Ch A`).
   - Escape commands:
     - `~m` — Toggle `80×32` Hardware OSD overlay
     - `~1` / `~2` / `~3` — Switch BIOS (`v1.32f` / `v1.31a` / `v1.40d`) & warm-reset Nimbus
     - `~t` — Toggle CPU speed between stock `8.000 MHz` and `25.000 MHz` Turbo
     - `~d` — Toggle `64 MB` DDR2 SASI RAMDisk geometry (`2×32 MB` LUN 0/1 default ↔ `1×64 MB` LUN 0)
     - `~f` — Toggle Intel 8087 FPU (`ESC` hardware intercept -> Hazard3 80-bit IEEE-754)
     - `~u` — Toggle IBM Mode Utility Board (PN 20162, `$0030–$003F`, NMI traps & `PCF8573` RTC)
     - `~s` — Persist `ER59256` NVRAM & settings to SPI flash (`PNCF`)
     - `~r` — Warm-reset RM Nimbus PC-186
     - `~?` — Print live `CS:IP`, Drive A status, RAMDisk/FPU/Utility state, and active BIOS slot
5. **Ethernet (`Marvell 88E1119R`, default IP `192.0.2.186`):**
   - Push floppy, SASI HD, or custom BIOS images live into DDR2/BRAM:
     ```bash
     python3 tools/panonimbus_net.py --host 192.0.2.186 put drvA.img /path/to/nimbus-welcome.img
     python3 tools/panonimbus_net.py --host 192.0.2.186 put sasi.img /path/to/hd.img
     python3 tools/panonimbus_net.py --host 192.0.2.186 put bios.rom build/nimbus_v140d.rom
     ```
   - Query HTTP JSON status: `curl http://192.0.2.186/status`
   - Bridge `Z80-SIO` Channel B over UDP port `6186`:
     ```bash
     python3 tools/panonimbus_net.py --host 192.0.2.186 siob "HELLO"
     ```

---

## 4. Bring-Up LED & UART Checklist

- **Blue LED on power-up:** Hazard3 running DDR2 calibration & I2C init.
- **Green LED solid:** DDR2 calibrated, `CH7301C` + `WM8750BL` initialized, `PNRM` BIOS loaded, RM Nimbus PC-186 released from reset.
- **Expected DDC2 UART boot sequence:**
  1. `=== PanoNimbus G2 Control Plane (ID=0x504E0201) ===` (or `0x504E0202` on G2C)
  2. `[DDR2] init OK tap=4`
  3. `[SPI] Loaded BIOS slot 0 (v1.32f)`
  4. `[NET] Ethernet ready (IP 192.0.2.186, TFTP:69 HTTP:80 SIOB:6186)`
  5. `[USB] HS Mass Storage ready` / `[USB] Mounted FAT image ... on Drive A:` / `[USB] HID Keyboard ready`
  6. `[BOOT] RM Nimbus PC-186 released from reset!`
- **Critical G2 Hardware Notes:**
  - `eth_rst_n` (`R11`) is permanently held HIGH (`1'b1`) in RTL so the `88E1119R` never drops the `125 MHz` `Y13` system clock.
  - `usb_reset` (`C9`) is permanently held LOW (`1'b0`) so the `USB3300` keeps driving `60 MHz` `ulpi_clk`.

---

## 5. Panologic G1 (`XC3S1600E-5FGG320C`, Option A) Bring-Up

### Building & Packing G1 Flash Images

```bash
make bit-g1 spi-over-jtag-g1 pack-flash-g1
```

Outputs:
- `build/panonimbus_g1.bin` (`724,420 B` <= `786,432 B` = `0x0C0000`)
- `build/spi_over_jtag_g1.bit` (JTAG-to-SPI flash programmer helper)
- `build/panonimbus_g1_1mb.bin` (`1 MB` stock `M25P80`: bitstream + `PNFW` + `PNCF` + 1 BIOS `v1.32f`)
- `build/panonimbus_g1_4mb.bin` (`4 MB` upgraded flash: bitstream + `PNFW` + `PNCF` + 3 BIOSes `v1.32f`/`v1.31a`/`v1.40d`)

### G1 Unified SPI Flash Layout

| Region | `1 MB` Stock (`M25P80`) | `4 MB` Upgraded Flash |
| :--- | :--- | :--- |
| FPGA Bitstream (compressed `.bin`) | `0x000000–0x0BFFFF` (`<= 768 KB`) | `0x000000–0x0BFFFF` (`<= 768 KB`) |
| `PNFW` Stage-2 Control FW (FNV-1a verified) | `0x0C0000–0x0CFFFF` (`64 KB`) | `0x0C0000–0x0CFFFF` (`64 KB`) |
| `PNCF` `ER59256` NVRAM & Settings | `0x0D0000–0x0DFFFF` (`64 KB`) | `0x0D0000–0x0DFFFF` (`64 KB`) |
| `PNRM` BIOS Pack | `0x0E0000–0x0FFFFF` (1 slot: `v1.32f`) | `0x0E0000–0x11FFFF` (3 slots: `v1.32f`/`v1.31a`/`v1.40d`) |
| Optional Floppy / SASI Seed Region | — | `0x120000–0x3FFFFF` |

### G1 Flashing & Cabling

1. **Flash via JTAG:** Load `build/spi_over_jtag_g1.bit` over JTAG, then program `build/panonimbus_g1_1mb.bin` (or `panonimbus_g1_4mb.bin`) starting at `0x000000`.
2. **VGA Video:** Connect a standard VGA monitor (`THS8135` DAC, `1280×1024@60` at `108.000 MHz` from `IDT ICS307M-02LF`).
3. **Debug / KVM UART (115200 8N1):** Connect a 3.3 V USB-UART adapter to `E1` (TX) / `E2` (RX) / GND. (`baud_div=144` @ `16.667 MHz`, `114,943` baud, `-0.22%`).
4. **Audio:** 3.5 mm jack (`WM8750BL` in `12.000 MHz` USB mode -> exact `48.000 kHz` 16-bit Philips I2S).
5. **USB & Ethernet:** `ISP1760BE` + `USB2513` hub for HID/MSC; `KSZ8721BL` 10/100 MII Ethernet (default IP `192.0.2.186`).
6. **Expected G1 UART boot banner:**
   - `[G1-BOOT] tap=4 OK -> 0x80190000`
   - `=== PanoNimbus G1 Control Plane (ID=0x504E0101) ===`
   - `[LPDDR] boot_g1 calibrated tap=4`
   - `24 MB` SASI RAMDisk (`2×12 MB` LUN 0/1 default or `1×24 MB` LUN 0 via `~d`), 8087 FPU, and PN 20162 Utility Board ready.
