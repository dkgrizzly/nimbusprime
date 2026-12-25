<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# PanoNimbus

**PanoNimbus** turns a **Pano Logic G2 Rev B** (`XC6SLX150-2FGG484`, `16 MB` SPI flash, `128 MB` DDR2) — with optional **G2 Rev C** (`XC6SLX100-3FGG484`, `8 MB` SPI flash) support — into a **Research Machines Nimbus PC-186**.

> **Status:** Milestone M0 complete (repo bootstrap, architecture & milestone docs, G2B/G2C pin constraints, reusable G2 RTL, `Hazard3` + `Next186` cores, media validators, and G2 smoke tests).

## Architecture Highlights

- **Mostly-RTL RM Nimbus PC-186:** Runs the **Next186** `80186` CPU (`8.000 MHz` paced or `25 MHz` Turbo), enhanced `80186` Peripheral Control Block (`pcb186` with hardware `DMA0`/`DMA1`, `2 MHz` Timers 0–2, ICU), port `$0080` RAM banking (`1 MB` / `1.5 MB` DDR2 + `16 KB` L1 cache + `64 KB` zero-wait BIOS BRAM), **Video Gate Array (`$0000–$0031`)** with `40 KB` dual-port BRAM VRAM, **AY-3-8910 PSG** -> `WM8750BL` I2S audio, **Z80-SIO**, **User 6522 VIA**, quadrature mouse/joysticks, `8031` IPC + `ER59256` NVRAM, `$0092` cascade IRQ controller, and `WD2793` FDC / `SASI` host front-ends natively in Spartan-6 RTL.
- **Native `1280×1024@60` DVI-I / VGA Display:** Integer scales `640×250` (`2× H × 4× V = 1280×1000`) and `320×250` (`4× H × 4× V = 1280×1000`) with a `12 px` top/bottom Nimbus border at `108.000 MHz` (`DCM_CLKGEN` `M=54, D=25`). `CH7301C` drives simultaneous digital DVI and analog VGA on `DVI0` (DVI-I), mirrored on `DVI1` alongside DDC2 debug UART (`AA21`/`AB19`) and a hardware `80×32` OSD overlay.
- **Hazard3 RV32IMC Control Plane:** Handles DDR2 calibration, `CH7301C` / `WM8750BL` I2C bring-up, `pano_ldr`-safe SPI flash BIOS ROM pack (`v1.32f` default, `v1.31a` & `v1.40d` selectable) and persistent `ER59256` NVRAM (**no floppy images stored in SPI flash**), **USB 2.0 Host** (`USB3300`/`USB2514`: HID keyboard/mouse/gamepad + FAT32 Mass Storage for swappable floppy `.img` and SASI HD images), **DDC2 UART KVM + OSD menu**, and **Ethernet** (`88E1119R` 100/1000 GMII/MII: TFTP/HTTP image loading + Z80-SIO Ch B Serial-over-TCP / RM-Net bridge).

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — Hardware architecture, clock plan, Nimbus I/O map, BRAM/DDR2/SPI flash maps, and G2 errata.
- [docs/MILESTONES.md](docs/MILESTONES.md) — Phased simulation-first verification and ISE timing-closure roadmap (M0–M6).

## Quick Verification (M0)

Set `NIMBUS_MEDIA_DIR` to the directory containing your user-supplied Nimbus ROMs (`roms/`) and `nimbus-welcome.img` (never committed to Git):

```sh
make check-licenses check-privacy test-smoke-g2
make check-media NIMBUS_MEDIA_DIR=/path/to/nimbus
```

## License

GNU General Public License v3.0 or later (`GPL-3.0-or-later`). See [LICENSE](LICENSE).
- Bundled **Next186** (`rtl/third_party/next186/`): `LGPL-2.1-or-later` (Nicolae Dumitrache, with adaptations from David Kuder).
- Bundled **Hazard3** (`rtl/third_party/hazard3/`): `Apache-2.0` (Luke Wren).
