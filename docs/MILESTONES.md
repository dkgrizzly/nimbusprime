<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# NimbusPrime Milestone Roadmap

All milestones follow a **sim-first + Gowin EDA (`gw_sh`)** methodology on the **Sipeed Tang Primer 20K Dock** (`GW2A-LV18PG256C8/I7`).

| Milestone | Scope | Status |
| :--- | :--- | :--- |
| **M0** | Tang-only cleanup, NimbusPrime docs, license/privacy hygiene, reusable `icache_xip` & `fw/boot` migration | **Complete** |
| **M1** | Tang Primer 20K Dock `.cst`/`.sdc`, `tp20k_clock_reset.v`, `dvi_tx_gowin.v`, `smoke_tp20k_top.v`, `gw_sh` smoke bitstream & GW2A-18C resource budget probe | **Complete** |
| **M2** | `128 MB` DDR3 controller/PHY integration (`ddr3_arbiter`), `boot.c` DDR3-XIP loader, Verilator DDR3 model | **Complete** |
| **M3** | `RTL8201F` RMII Ethernet MAC (`eth_mac.v` RMII mode), `PT8211` DAC audio adapter, Core MicroSD SPI controller + FAT driver | **Complete** |
| **M4** | `USB3317` ULPI USB-OTG Host direct FS/LS + HS Hub modes (Logitech Unifying `046d:c52b` composite Boot Kbd + Mouse, plus USB 2.0 Hub + MSC) | **Complete** |
| **M5** | Full `nimbusprime_soc.v` + `nimbusprime_tp20k_top.v` integration, Verilator full-SoC regression (USB direct + hub, RMII Eth, DDR3-XIP) | Planned |
| **M6** | Gowin EDA timing closure, SPI flash packager (`mk_flash_tp20k.py`), and Tang Primer 20K Dock hardware bring-up | Planned |

## Measured GW2A-18C Resource Budget (M3 `budget_probe_top`)

Full-system GowinSynthesis (`GW2A-LV18PG256C8/I7`, `clk_25` domain + `quickddr3` `ASYNC_CLK=1` + `ddr3_arbiter` + dual `spi_master` + `ulpi_usb_host` + `eth_mac` `RMII_MODE=1` + `nimbus_machine` `AUDIO_DAC_PT8211=1` + `hazard3_cpu_2port` `NUM_IRQS=6`), alongside `build/boot.elf` (`668` bytes, `8.2%` of `8 KB` boot SRAM) and `build/ctrl.elf` (`54,596` bytes, `12.0%` of `444 KB` DDR3 XIP window):

| Configuration | Logic (`20,736` max) | Breakdown (`LUT / ALU / RAM16`) | Registers (`16,173` max) | BSRAM (`46` max) |
| :--- | :--- | :--- | :--- | :--- |
| `ENABLE_FPU=1` (8087 trap enabled) | `20,415` (`99%`) | `18,062 LUT, 1,369 ALU, 164 RAM16` | `7,330` (`46%`) | `43` (`94%`) |
| `ENABLE_FPU=0` (`DISABLE_FPU=1`) | `20,367` (`99%`) | `18,015 LUT, 1,368 ALU, 164 RAM16` | `7,251` (`45%`) | `43` (`94%`) |
