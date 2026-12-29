<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# NimbusPrime Milestone Roadmap

All milestones follow a **sim-first + Gowin EDA (`gw_sh`)** methodology on the **Sipeed Tang Primer 20K Dock** (`GW2A-LV18PG256C8/I7`).

| Milestone | Scope | Status |
| :--- | :--- | :--- |
| **M0** | Tang-only cleanup, NimbusPrime docs, license/privacy hygiene, reusable `icache_xip` & `fw/boot` migration | **In Progress** |
| **M1** | Tang Primer 20K Dock `.cst`/`.sdc`, `tp20k_clock_reset.v`, `dvi_tx_gowin.v`, `smoke_tp20k_top.v`, `gw_sh` smoke bitstream & GW2A-18C resource budget probe | **In Progress** |
| **M2** | `128 MB` DDR3 controller/PHY integration (`ddr3_arbiter`), `boot.c` DDR3-XIP loader, Verilator DDR3 model | Planned |
| **M3** | `RTL8201F` RMII Ethernet MAC (`eth_mac.v` RMII mode), `PT8211` DAC audio adapter, Core MicroSD SPI controller + FAT driver | Planned |
| **M4** | `USB3317` ULPI USB-OTG Host direct FS/LS + HS Hub modes (Logitech Unifying `046d:c52b` composite Boot Kbd + Mouse, plus USB 2.0 Hub + MSC) | Planned |
| **M5** | Full `nimbusprime_soc.v` + `nimbusprime_tp20k_top.v` integration, Verilator full-SoC regression (USB direct + hub, RMII Eth, DDR3-XIP) | Planned |
| **M6** | Gowin EDA timing closure, SPI flash packager (`mk_flash_tp20k.py`), and Tang Primer 20K Dock hardware bring-up | Planned |
