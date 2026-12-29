<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# NimbusPrime

**NimbusPrime** ports **PanoNimbus** (a mostly-RTL **Research Machines Nimbus PC-186** + **Hazard3 RV32IC** control plane) to the **Sipeed Tang Primer 20K Dock** (`GW2A-LV18PG256C8/I7`, `20,736` LUT4, `46 × 18 Kb` BSRAM, `128 MB` DDR3, `4 MB` SPI Flash, MicroSD slot, HDMI, `RTL8201F` 10/100 RMII Ethernet, `USB3317` ULPI USB-OTG Host, `PT8211` stereo audio + PA, and 4 PMOD headers), built with **Gowin EDA (`gw_sh`)**.

## Architecture Highlights

- **Mostly-RTL RM Nimbus PC-186:** Runs the **Next186** `80186` CPU (`8.000 MHz` Bresenham-paced or `25.000 MHz` Turbo) with `ESC` (`0xD8–0xDF`) hardware **8087 FPU** intercept, `pcb186` (hardware `DMA0`/`DMA1`, `2 MHz` Timers 0–2, ICU), port `$0080` RAM banking (`1 MB` / `1.5 MB` DDR3 + `4 KB` L1 cache + `64 KB` BIOS ROM in DDR3), **Video Gate Array (`$0000–$002F`)** with `40 KB` dual-port BSRAM VRAM, **IBM Mode Utility Board (PN 20162, `$0030–$003F`)** with synchronous NMI traps and `PCF8573` RTC, **AY-3-8910 PSG**, **Z80-SIO/2**, **6522 VIA**, quadrature mouse/joysticks, `8031` IPC + `ER59256` NVRAM, `$0092` cascade IRQ controller, and `WD2793` FDC / `SASI` host front-ends.
- **Native HDMI Output (`dvi_tx_gowin.v`):** Drives the Dock HDMI connector via Gowin `OSER10` + `TLVDS_OBUF` (`640×512@60` default at `27/135 MHz` with `640×500` active Nimbus centered via 6 px top/bottom borders, `1280×1024@60` at `108/540 MHz`, or `1280×720@60` at `74.25/371.25 MHz`) with a centered floating `70×21` multi-page OSD overlay (`F12`) inside the `80×25` hardware OSD BRAM.
- **Hazard3 RV32IC Control Plane (DDR3-XIP):** Stage-1 bootloader in `2 KB` BSRAM (`boot_sram`) initializes `128 MB` DDR3 and executes Stage-2 control firmware via a `4 KB` `icache_xip`:
  - `64 MB` DDR3 SASI RAMDisk (`2×32 MB` LUN 0/1 FAT16 default or `1×64 MB` LUN 0) with sector-level lazy DDR3 write-back cache (`1.5 s` idle flush) and Save As
  - Clean-room 80-bit IEEE-754 **Intel 8087 FPU** engine
  - **Floating `70×21` Multi-Page OSD (`F12`):** Menu-driven disk mounting, hierarchical MicroSD/USB FAT16/FAT32 R/W File Manager (browse, mkdir, rename, delete, SD↔USB copy) & double-confirmed formatter, audio volume/mute, system settings (`PNCF` v2), `PCF8573` RTC & `ER59256` NVRAM editor, and 5 Hz CPU status & DDR3 hex monitor
  - **USB-OTG Host (`USB3317` ULPI @ 60 MHz):** Supports **direct High-Speed (`480 Mbps`) and Full-Speed (`12 Mbps`)** composite HID devices (such as USB HID gadgets/KVMs and a **Logitech Unifying Receiver** `046d:c52b` Boot Keyboard + Boot Mouse) as well as **High-Speed/Full-Speed USB 2.0 Hubs** (with FAT16/FAT32 MSC R/W and HID peripherals)
  - **MicroSD Slot (Core Board):** SPI-mode FAT16/FAT32 R/W `.img`/`.rom` mounting and formatting (`CMD9`/`CMD24`)
  - **Ethernet (`RTL8201F` 10/100 RMII + MDIO):** DHCP/APIPA, built-in HTTP `xterm.js` web serial console, TFTP/HTTP image loading, and `Z80-SIO` Ch B UDP bridge
  - **Audio (`PT8211` DAC + `LPA4809` PA):** Stereo 16-bit DAC output to the Dock 3.5 mm jack with 4-bit hardware attenuation, `pa_en` mute gating (`NMB_CTRL[15:11]`), and global `Shift+F10/F11/F12` + HID media key hotkeys
  - **PMOD Expansion:** 4 Dock PMOD ports (half-PMOD reserved for an adapted RM2 wireless module)

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — Target hardware, pinout, BSRAM/LUT4 budget, DDR3 & SPI flash maps, and USB-OTG host design.
- [docs/IBM_UTILITY_BOARD.md](docs/IBM_UTILITY_BOARD.md) — Clean-room RM Nimbus IBM Mode Utility Board (PN 20162) specification.
- [docs/MILESTONES.md](docs/MILESTONES.md) — Sim-first and Gowin EDA verification roadmap (M0–M6).
- [docs/BRINGUP.md](docs/BRINGUP.md) — Tang Primer 20K Dock flashing, cabling, USB-OTG, MicroSD, HDMI, audio, and Ethernet bring-up guide.

## Quick Start (M0 / M1)

```sh
make test-m0
make bit-smoke-tp20k
make synth-budget-tp20k
```

## License

GNU General Public License v3.0 or later (`GPL-3.0-or-later`). See [LICENSE](LICENSE).
- Bundled **Next186** (`rtl/third_party/next186/`): `LGPL-2.1-or-later` (Nicolae Dumitrache, with adaptations from David Kuder).
- Bundled **Hazard3** (`rtl/third_party/hazard3/`): `Apache-2.0` (Luke Wren).
