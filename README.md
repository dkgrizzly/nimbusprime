<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# PanoNimbus

**PanoNimbus** turns a **Pano Logic G2 Rev B** (`XC6SLX150-2FGG484`, `16 MB` SPI flash, `128 MB` DDR2) — with optional **G2 Rev C** (`XC6SLX100-3FGG484`, `8 MB` SPI flash) support — into a **Research Machines Nimbus PC-186**.

> **Status:** Milestones **M0–M7 complete** — simulation verified through real RM Nimbus MS-DOS 3.10C boot (`v1.32f`/`v1.31a`/`v1.40d`), `128 KB` Hazard3 TCM (`PORTB_SHARED_RW=1`), `64 MB` DDR2 SASI RAMDisk, Intel 8087 FPU, clean-room IBM Mode Utility Board (PN 20162), USB 2.0 HID + FAT MSC, Ethernet TFTP/HTTP/SIO-B bridge, and **Xilinx ISE 14.7 timing closed (`0` errors)** on both **G2 Rev B (`XC6SLX150-2`)** and **G2 Rev C (`XC6SLX100-3`)**.

## Architecture Highlights

- **Mostly-RTL RM Nimbus PC-186:** Runs the **Next186** `80186` CPU (`8.000 MHz` paced or `25 MHz` Turbo) with `ESC` (`0xD8–0xDF`) hardware **8087 FPU** intercept, enhanced `80186` Peripheral Control Block (`pcb186` with hardware `DMA0`/`DMA1`, `2 MHz` Timers 0–2, ICU), port `$0080` RAM banking (`1 MB` / `1.5 MB` DDR2 + `16 KB` L1 cache with 1-cycle host invalidate + `64 KB` zero-wait BIOS BRAM), **Video Gate Array (`$0000–$0031`)** with `40 KB` dual-port BRAM VRAM, **IBM Mode Utility Board (PN 20162, `$0030–$003F`)** with 0-slip synchronous NMI I/O trapping and Philips `PCF8573` I2C RTC, **AY-3-8910 PSG** -> `WM8750BL` I2S audio, **Z80-SIO**, **User 6522 VIA**, quadrature mouse/joysticks, `8031` IPC + `ER59256` NVRAM, `$0092` cascade IRQ controller, and `WD2793` FDC / `SASI` host front-ends natively in Spartan-6 RTL.
- **Native `1280×1024@60` DVI-I / VGA Display:** Integer scales `640×250` (`2× H × 4× V = 1280×1000`) and `320×250` (`4× H × 4× V = 1280×1000`) with a `12 px` top/bottom Nimbus border at `108.000 MHz` (`DCM_CLKGEN` `M=54, D=25`). `CH7301C` drives simultaneous digital DVI and analog VGA on `DVI0` (DVI-I), mirrored on `DVI1` alongside DDC2 debug UART (`AA21`/`AB19`) and a hardware `80×32` OSD overlay.
- **Hazard3 RV32IC Control Plane (`128 KB` TCM):** Runs from a single-copy `128 KB` BRAM TCM (`PORTB_SHARED_RW=1`, ~24% used). Handles DDR2 calibration, `64 MB` DDR2 SASI RAMDisk (`0x8200_0000–0x85FF_FFFF`, `2×32 MB` LUN 0/1 FAT16 default or `1×64 MB` LUN 0 via `~d`), clean-room 80-bit IEEE-754 **Intel 8087 FPU** engine (`~f`), `CH7301C` / `WM8750BL` I2C bring-up, `pano_ldr`-safe SPI flash BIOS ROM pack (`v1.32f` default, `v1.31a` & `v1.40d` selectable) and persistent `ER59256` NVRAM (**no floppy images stored in SPI flash**), **USB 2.0 Host** (`USB3300`/`USB2514`: HID keyboard/mouse/gamepad + FAT16/FAT32 Mass Storage for swappable floppy `.img` and SASI HD images), **DDC2 UART KVM + OSD menu**, and **Ethernet** (`88E1119R` 100/1000 GMII/MII: TFTP/HTTP image loading + Z80-SIO Ch B UDP/RM-Net bridge).

## Verified Spartan-6 Implementation (Xilinx ISE 14.7)

| Board | Device | Timing Errors (`TRCE`) | Slice LUTs | Slice Registers | `RAMB16BWER` | `DSP48A1` | Compressed `.bin` |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **G2 Rev B** (default) | `XC6SLX150-2FGG484` | **0** (`Score: 0`) | 23,179 (25%) | 10,080 (5%) | 142 (52%) | 1 (1%) | `3.58 MB` |
| **G2 Rev C** | `XC6SLX100-3FGG484` | **0** (`Score: 0`) | 23,122 (36%) | 9,922 (7%) | 142 (52%) | 1 (1%) | `2.89 MB` |

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — Hardware architecture, clock plan, Nimbus I/O map, BRAM/DDR2/SPI flash maps, and G2 errata.
- [docs/IBM_UTILITY_BOARD.md](docs/IBM_UTILITY_BOARD.md) — Clean-room RM Nimbus IBM Mode Utility Board (PN 20162) register, NMI trap, and `PCF8573` I2C RTC specification.
- [docs/MILESTONES.md](docs/MILESTONES.md) — Phased simulation-first verification and ISE timing-closure roadmap (M0–M7).
- [docs/BRINGUP.md](docs/BRINGUP.md) — Hardware flashing, cabling, USB/Ethernet image loading, and DDC2 UART KVM/OSD bring-up checklist.

## Build & Verification

Set `NIMBUS_MEDIA_DIR` to the directory containing your user-supplied Nimbus ROMs (`roms/`) and `nimbus-welcome.img` (never committed to Git):

```sh
make check-media NIMBUS_MEDIA_DIR=/path/to/nimbus
make test-m0 test-m1 test-m2 test-m3 test-m4 test-m5 test-m6 test-m7
make bit-g2b bit-g2c pack-flash
```

## License

GNU General Public License v3.0 or later (`GPL-3.0-or-later`). See [LICENSE](LICENSE).
- Bundled **Next186** (`rtl/third_party/next186/`): `LGPL-2.1-or-later` (Nicolae Dumitrache, with adaptations from David Kuder).
- Bundled **Hazard3** (`rtl/third_party/hazard3/`): `Apache-2.0` (Luke Wren).
