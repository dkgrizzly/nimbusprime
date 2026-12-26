<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# PanoNimbus

**PanoNimbus** turns a **Pano Logic G2 Rev B** (`XC6SLX150-2FGG484`, `16 MB` SPI flash, `128 MB` DDR2), **G2 Rev C** (`XC6SLX100-3FGG484`, `8 MB` SPI flash), or **G1** (`XC3S1600E-5FGG320C`, `1 MB`/`4 MB` SPI flash, `32 MB` Mobile LPDDR — Option A) into a **Research Machines Nimbus PC-186**.

> **Status:** Milestones **M0–M12 complete + G1 hardware bring-up verified** — MS-DOS 3.10C welcome disk (`v1.32f`/`v1.31a`/`v1.40d`), IBM Mode (`SETPC`/`SETPC3`), stock `8.000 MHz` and Turbo modes, Intel 8087 FPU, clean-room IBM Mode Utility Board (PN 20162), USB HID + FAT MSC, MDIO/DHCP + built-in HTTP `xterm.js` web serial console, TFTP/HTTP/SIO-B Ethernet bridge, PanoMac `0xA5` UART KVM, and **Xilinx ISE 14.7 timing closed (`0` errors)** across **G2 Rev B**, **G2 Rev C**, and **G1**.

## Architecture Highlights

- **Mostly-RTL RM Nimbus PC-186:** Runs the **Next186** `80186` CPU (`8.000 MHz` paced or `25 MHz` Turbo) with `ESC` (`0xD8–0xDF`) hardware **8087 FPU** intercept, enhanced `80186` Peripheral Control Block (`pcb186` with hardware `DMA0`/`DMA1`, `2 MHz` Timers 0–2, ICU), port `$0080` RAM banking (`1 MB` / `1.5 MB` DDR2 + `16 KB` L1 cache with 1-cycle host invalidate + `64 KB` zero-wait BIOS BRAM), **Video Gate Array (`$0000–$002F`, yielding `$0021` when IBM Mode trapping is active)** with `40 KB` dual-port BRAM VRAM, **IBM Mode Utility Board (PN 20162, `$0030–$003F`)** with 0-slip synchronous NMI I/O trapping and Philips `PCF8573` I2C RTC, **AY-3-8910 PSG** -> `WM8750BL` I2S audio, **Z80-SIO** (ChB reset preserves `WR2` vector / `WR1[2]` SAV), **User 6522 VIA**, quadrature mouse/joysticks, `8031` IPC + `ER59256` NVRAM, `$0092` cascade IRQ controller, and `WD2793` FDC / `SASI` host front-ends natively in Spartan-6/Spartan-3E RTL.
- **Native `1280×1024@60` DVI-I / VGA Display:** Integer scales `640×250` (`2× H × 4× V = 1280×1000`) and `320×250` (`4× H × 4× V = 1280×1000`) with a `12 px` top/bottom Nimbus border at `108.000 MHz` (`DCM_CLKGEN` `M=54, D=25`). `CH7301C` drives simultaneous digital DVI and analog VGA on `DVI0` (DVI-I), mirrored on `DVI1` alongside DDC2 debug UART (`AA21`/`AB19`) and a hardware `80×32` OSD overlay.
- **Hazard3 RV32IC Control Plane (`128 KB` TCM):** Runs from a single-copy `128 KB` BRAM TCM (`PORTB_SHARED_RW=1`, ~37% used at `49,110 B`). Handles DDR2 calibration, `64 MB` DDR2 SASI RAMDisk (`0x8200_0000–0x85FF_FFFF`, `2×32 MB` LUN 0/1 FAT16 default or `1×64 MB` LUN 0 via `~d`), clean-room 80-bit IEEE-754 **Intel 8087 FPU** engine (`~f`), `CH7301C` / `WM8750BL` I2C bring-up, `pano_ldr`-safe SPI flash BIOS ROM pack (`v1.32f` default, `v1.31a` & `v1.40d` selectable) and persistent `ER59256` NVRAM (**no floppy images stored in SPI flash**), **USB 2.0 Host** (`USB3300`/`USB2514`: HID keyboard/mouse/gamepad + FAT16/FAT32 Mass Storage for swappable floppy `.img` and SASI HD images), **DDC2 UART KVM + OSD menu** (ASCII `~` escape commands plus **PanoMac `0xA5` 7-byte binary UART KVM** for keyboard and absolute/relative mouse, with **USB HID / KVM OSD menu routing** where `F12` toggles and menu keys are consumed while OSD is open), and **Ethernet** (`88E1119R` 100/1000 GMII/MII: **MDIO link detection + non-blocking DHCP client** with APIPA `169.254.x.x` fallback and RFC 5737 `192.0.2.186` in simulation, **built-in HTTP `xterm.js` web serial console** at `/` + `/uart`, TFTP/HTTP image loading, and Z80-SIO Ch B UDP/RM-Net bridge).

## Verified FPGA Implementations (Xilinx ISE 14.7)

| Board | Device | Timing Errors (`TRCE`) | LUTs | Flip-Flops | Block RAM | Mult/DSP | Compressed `.bin` |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **G2 Rev B** (default) | `XC6SLX150-2FGG484` | **0** (`Score: 0`) | 23,179 (25% LUT6) | 10,080 (5%) | 142 / 268 (`RAMB16BWER`, 52%) | 1 (1%) | `3.58 MB` |
| **G2 Rev C** | `XC6SLX100-3FGG484` | **0** (`Score: 0`) | 23,122 (36% LUT6) | 9,922 (7%) | 142 / 268 (`RAMB16BWER`, 52%) | 1 (1%) | `2.89 MB` |
| **G1** (Option A) | `XC3S1600E-5FGG320C` | **0** (`Score: 0`) | 22,171 (75% LUT4) | 8,736 (29%) | 36 / 36 (`RAMB16`, 100%) | 1 (2%) | `723,920 B` |

> **G1 Option A Notes:** Keeps `40 KB` DP-BRAM VRAM in BRAM, runs the single-domain SoC at `16.667 MHz` (`50/3 MHz`, **2.08×** stock 8 MHz Nimbus with exact `8/2 MHz` Bresenham pacing), executes `ctrl_fw_g1` XIP from `32 MB` LPDDR via a `4 KB` `icache_g1`, places the `4 KB` HTTP console TX ring in LPDDR (`0x801F_E000`), maps the `64 KB` Nimbus BIOS ROM into LPDDR via a `4 KB` L1 cache, provides a **`24 MB` LPDDR SASI RAMDisk**, **Intel 8087 FPU**, **PN 20162 Utility Board**, `80×25` hardware OSD (sync `RAMB16` font ROM with lowercase folding and full punctuation), `ISP1760BE` USB host, `KSZ8721BL` 10/100 MII Ethernet, and **`1280×1024@60` (`108.000 MHz`)** VGA output.

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — Hardware architecture, clock plan, Nimbus I/O map, BRAM/DDR2/SPI flash maps, control plane services, and G2 errata.
- [docs/IBM_UTILITY_BOARD.md](docs/IBM_UTILITY_BOARD.md) — Clean-room RM Nimbus IBM Mode Utility Board (PN 20162) register, NMI trap, and `PCF8573` I2C RTC specification.
- [docs/MILESTONES.md](docs/MILESTONES.md) — Phased simulation-first verification and ISE timing-closure roadmap (M0–M12 & Hardware Bring-Up).
- [docs/BRINGUP.md](docs/BRINGUP.md) — G1/G2 flashing, cabling, DHCP/HTTP `xterm.js` web console, TFTP/HTTP disk loading, and UART/USB KVM/OSD bring-up checklist.

## Build & Verification

Set `NIMBUS_MEDIA_DIR` to the directory containing your user-supplied Nimbus ROMs (`roms/`) and `nimbus-welcome.img` (never committed to Git):

```sh
make check-media NIMBUS_MEDIA_DIR=/path/to/nimbus
make test-m0 test-m1 test-m2 test-m3 test-m4 test-m5 test-m6 test-m7
make test-m8-g1-core test-m9-g1-elab test-m10-g1-soc test-m12-pack-g1
make bit-g2b bit-g2c pack-flash
make bit-g1 spi-over-jtag-g1 pack-flash-g1
```

## License

GNU General Public License v3.0 or later (`GPL-3.0-or-later`). See [LICENSE](LICENSE).
- Bundled **Next186** (`rtl/third_party/next186/`): `LGPL-2.1-or-later` (Nicolae Dumitrache, with adaptations from David Kuder).
- Bundled **Hazard3** (`rtl/third_party/hazard3/`): `Apache-2.0` (Luke Wren).
