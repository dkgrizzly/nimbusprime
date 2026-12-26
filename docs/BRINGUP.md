<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# PanoNimbus Hardware Bring-Up Guide (Panologic G2 Rev B, G2 Rev C & G1)

This guide covers building, flashing, connecting, and operating **PanoNimbus** (RM Nimbus PC-186 simulation + Hazard3 RV32IC control plane) on **Panologic G2 Rev B** (`XC6SLX150-2FGG484`, default), **Panologic G2 Rev C** (`XC6SLX100-3FGG484`), and **Panologic G1** (`XC3S1600E-5FGG320C`, Option A).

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
   - Plug a USB HID keyboard (and optional mouse) into any port.
   - **OSD Keyboard Controls** (USB HID or PanoMac `0xA5` binary UART KVM): Press **`F12`** at any time to toggle the hardware OSD menu. While the OSD is open, all keys are consumed so menu presses never leak to the Nimbus:
     - `M` / `Esc` — Close OSD
     - `1` / `2` / `3` — Switch BIOS (`v1.32f` / `v1.31a` / `v1.40d`) & warm-reset Nimbus
     - `T` — Toggle CPU speed (`8.000 MHz` stock ↔ `25.000 MHz` Turbo on G2 / `16.667 MHz` Turbo on G1)
     - `D` — Toggle SASI RAMDisk geometry (`2×32 MB` ↔ `1×64 MB` on G2 / `2×12 MB` ↔ `1×24 MB` on G1)
     - `F` — Toggle Intel 8087 FPU (`ESC` hardware intercept -> Hazard3 80-bit IEEE-754)
     - `U` — Toggle IBM Mode Utility Board (PN 20162, `$0030–$003F`, NMI traps & `PCF8573` RTC)
     - `S` — Save `ER59256` NVRAM & settings to SPI flash (`PNCF`)
     - `R` — Warm-reset RM Nimbus PC-186
     - `?` — Print live `CS:IP`, IP, Drive A, and BIOS status on UART
   - Plug a FAT16/FAT32 USB flash drive containing RM Nimbus floppy `.img` (`PCM\0` or raw 720 KB) files in the root directory. The first `.IMG` auto-mounts on **Drive A:** in DDR2 at boot.
4. **DDC2 Debug / KVM UART (115200 8N1):**
   - Connect a 3.3 V USB-UART adapter to the DVI1 (micro-HDMI) DDC2 pins: **TX (`AB19`)**, **RX (`AA21`)**, and **GND**.
   - **ASCII Mode:** Normal keystrokes forward straight to Nimbus keyboard input (`Z80-SIO` Ch A). Escape commands start with `~`:
     - `~m` — Toggle hardware OSD overlay
     - `~1` / `~2` / `~3` — Switch BIOS (`v1.32f` / `v1.31a` / `v1.40d`) & warm-reset Nimbus
     - `~t` — Toggle CPU speed between stock `8.000 MHz` and Turbo (`25 MHz` G2 / `16.667 MHz` G1)
     - `~d` — Toggle SASI RAMDisk geometry (`2×32 MB` ↔ `1×64 MB` on G2 / `2×12 MB` ↔ `1×24 MB` on G1)
     - `~f` — Toggle Intel 8087 FPU (`ESC` hardware intercept -> Hazard3 80-bit IEEE-754)
     - `~u` — Toggle IBM Mode Utility Board (PN 20162, `$0030–$003F`, NMI traps & `PCF8573` RTC)
     - `~s` — Persist `ER59256` NVRAM & settings to SPI flash (`PNCF`)
     - `~r` — Warm-reset RM Nimbus PC-186
     - `~?` — Print live `CS:IP`, IP, Drive A status, and active BIOS slot
     - `~~` — Inject a literal `~` keystroke to the Nimbus
   - **PanoMac `0xA5` Binary UART KVM Protocol:** For host video-capture/KVM bridges, send 7-byte framed packets `[0xA5, type, d0, d1, d2, d3, chk]` where `chk = type ^ d0 ^ d1 ^ d2 ^ d3`:
     - `0x01` (`ABS`) — Absolute pointer `[x_hi, x_lo, (btn<<7)|y_hi, y_lo]` mapped from `1280×1024`
     - `0x02` (`REL`) — Relative mouse `[dx, dy, buttons, 0]`
     - `0x03` (`KEY`) — USB HID key `[usage, down, 0, 0]` (routes to OSD when open or `F12`)
     - `0x04` (`CTRL`) — Control `[0x00 = release all, 0x01 = reset]`
5. **Ethernet (`Marvell 88E1119R` on G2 / `KSZ8721BL` on G1):**
   - **Automatic MDIO + DHCP:** On real hardware, the firmware scans MDIO for the PHY, waits for link up + `500 ms` settle, and requests a DHCP lease (`hostname: panonimbus`). The OSD updates live (`Link Wait...` → `DHCP...` → `<ip> [TFTP/HTTP/SIOB]`). If DHCP times out after `20 s`, it falls back to APIPA (`169.254.x.x`). In Verilator simulation (no MDIO PHY), it uses static RFC 5737 IP `192.0.2.186`.
   - **Built-in HTTP `xterm.js` Web Serial Console:** Open `http://<ip>/` in a browser for a live interactive console duplicating the UART (toolbar buttons for `~?`, `~m`, `~t`, `~d`, `~s`, `~r`, local echo toggle, and automatic plain-text fallback when offline). Backed by `GET /uart?since=<seq>`, `POST /uart`, and `GET /status` (JSON).
   - **TFTP Disk / BIOS Upload (`UDP 69`):** Push images live into DDR2/LPDDR with standard `curl -T` or `tools/panonimbus_net.py`. Filenames are routed by prefix (`drvA*`/`floppyA*`, `drvB*`/`floppyB*`, `sasi*`/`hd*`, `bios*`); 13-byte `PCM\0` floppy headers are stripped automatically, and raw `737,280 B` `.img`/`.ima` images are supported directly:
     ```bash
     # Using curl (TFTP):
     curl -sS -T /path/to/nimbus-welcome.img tftp://<ip>/drvA_welcome.img

     # Using HTTP PUT:
     curl -sS --http1.0 -X PUT --data-binary @/path/to/image.img http://<ip>/drvA

     # Using helper script (TFTP):
     python3 tools/panonimbus_net.py --host <ip> put drvA.img /path/to/nimbus-welcome.img
     python3 tools/panonimbus_net.py --host <ip> put sasi.img /path/to/hd.img
     python3 tools/panonimbus_net.py --host <ip> put bios.rom build/nimbus_v140d.rom
     ```
   - **Bridge `Z80-SIO` Channel B over UDP port `6186`:**
     ```bash
     python3 tools/panonimbus_net.py --host <ip> siob "HELLO"
     ```

---

## 4. Bring-Up LED & UART Checklist

- **Blue LED on power-up:** Hazard3 running DDR2 calibration & I2C init.
- **Green LED solid:** DDR2 calibrated, `CH7301C` + `WM8750BL` initialized, `PNRM` BIOS loaded, RM Nimbus PC-186 released from reset.
- **Expected DDC2 UART boot sequence:**
  1. `=== PanoNimbus G2 Control Plane (ID=0x504E0201) ===` (or `0x504E0202` on G2C)
  2. `[DDR2] init OK tap=4`
  3. `[SPI] Loaded BIOS slot 0 (v1.32f)`
  4. `[NET] PHY addr=... ID=0x..., waiting for link` → `[NET] Link UP, settling...` → `[NET] DHCP IP <ip> (TFTP:69 HTTP:80 SIOB:6186)` (or `[NET] Ethernet ready (IP 192.0.2.186, ...)` in simulation without MDIO PHY)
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
- `build/panonimbus_g1.bin` (`723,920 B` <= `786,432 B` = `0x0C0000`)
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

> **G1 Control Firmware Budget:** `ctrl_fw_g1` executes XIP from LPDDR (`0x8019_0000`) while its `.data`/`.bss` and stack share `8 KB` `boot_sram` with `boot_g1`. Keep `.data + .bss <= 4,608 B` (currently `4,272 B`).

### G1 Flashing & Cabling

1. **Flash via JTAG (`openFPGALoader`):**
   ```bash
   # Load JTAG-to-SPI bridge bitstream, then flash full image at 0x000000:
   openFPGALoader -c dirtyJtag -f --external-flash --offset 0x000000 build/panonimbus_g1_4mb.bin
   # Or fast firmware-only PNFW update (leaves bitstream, PNCF, and PNRM intact):
   openFPGALoader -c dirtyJtag -f --external-flash --offset 0x0C0000 build/panonimbus_g1_pnfw.bin
   ```
   (Using `build/spi_over_jtag_g1.bit` if your JTAG programmer requires loading the SPI bridge explicitly first.)
2. **VGA Video:** Connect a standard VGA monitor (`THS8135` DAC, `1280×1024@60` at `108.000 MHz` from `IDT ICS307M-02LF`).
3. **Debug / KVM UART (115200 8N1):** Connect a 3.3 V USB-UART adapter to `E1` (TX) / `E2` (RX) / GND (`baud_div=144` @ `16.667 MHz`, `114,943` baud, `-0.22%`). Supports both ASCII `~` commands and PanoMac `0xA5` binary KVM packets.
4. **Audio:** 3.5 mm jack (`WM8750BL` in `12.000 MHz` USB mode -> exact `48.000 kHz` 16-bit Philips I2S).
5. **USB & Ethernet:** `ISP1760BE` + `USB2513` hub for HID/MSC; `KSZ8721BL` 10/100 MII Ethernet with MDIO link detection + DHCP, built-in HTTP `xterm.js` console (`http://<ip>/`), and TFTP/HTTP image mounting (RFC 5737 `192.0.2.186` in simulation without MDIO PHY).
6. **Expected G1 UART boot banner:**
   - `[G1-BOOT] tap=<n> OK -> 0x80190000`
   - `=== PanoNimbus G1 Control Plane (ID=0x504E0101) ===`
   - `[LPDDR] boot_g1 calibrated tap=<n>`
   - `[SPI] Loaded PNCF NVRAM & config` / `[SPI] Loaded BIOS slot <n> (<ver>)`
   - `[NET] PHY addr=... ID=0x..., waiting for link`
   - `[BOOT] RM Nimbus PC-186 released from reset!`
   - `[NET] Link UP, settling...`
   - `[NET] DHCP IP <ip> (TFTP:69 HTTP:80 SIOB:6186)`
   - Turbo speed is **`16.667 MHz`** (`8.000 MHz` exact in stock mode), with `24 MB` SASI RAMDisk (`2×12 MB` LUN 0/1 default or `1×24 MB` LUN 0 via `~d`), 8087 FPU, and PN 20162 Utility Board ready.
