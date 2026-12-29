<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# NimbusPrime Architecture Specification

## 1. Target Hardware: Sipeed Tang Primer 20K Dock

| Resource | Specification |
| :--- | :--- |
| **FPGA Device** | Gowin `GW2A-LV18PG256C8/I7` (`GW2A-18C`, PBGA256) |
| **Logic & Memory** | `20,736` LUT4, `15,552` FFs, `46 × 18 Kb` BSRAM, `24 × 18×18` DSP, `4 × rPLL` |
| **Oscillator** | `27.000 MHz` (`H11`, `LVCMOS33`) |
| **DRAM** | `128 MB` DDR3 (`16-bit`, `IMD128M16R39CG8GNF-125`, `SSTL15` Bank `VCCIO=1.5V`) |
| **SPI Flash** | `4 MB` / `8 MB` (`W25Q32` / `XT25F64B`, JEDEC `0x0B4017`, MSPI pins `M9`/`L10`/`R10`/`P10` via `use_mspi_as_gpio`) |
| **MicroSD (Core)** | SDIO/SPI slot (`N10` CLK, `R14` CMD/MOSI, `M8` DAT0/MISO, `N11` DAT3/CS_n, `D15` CD_n) |
| **Debug UART / JTAG** | Onboard BL702 USB-JTAG + UART (`M11` TX, `T13` RX, 115200 8N1) |
| **Video (Dock)** | HDMI TMDS (`G16/H15` CLK, `H14/H16`, `J15/K16`, `K14/K15` data via `OSER10` + `TLVDS_OBUF`) |
| **Ethernet (Dock)** | Realtek `RTL8201F` 10/100 RMII (`A9` 50M REF_CLK, `M6` CRS_DV, `F15/C9` RXD, `E16` TXEN, `D16/E14` TXD, `F14/F16` MDC/MDIO) |
| **USB-OTG (Dock)** | `USB3317` ULPI PHY (`T15` 60M CLK, `K12` DIR, `K13` NXT, `K11` STP, `G11..R12` DATA[7:0]) |
| **Audio (Dock)** | `PT8211` 16-bit stereo DAC + `LPA4809` PA (`N15` BCK, `P16` WS, `P15` DIN, `R16` PA_EN) |
| **Shared Reset** | `F10` (`phy_rst_n`, active-low) is wired to both `RTL8201F` and `USB3317` RESETB |
| **Buttons / LEDs** | `btn_n[0]`=`T10` (`LVCMOS33`), `btn_n[1..4]`=`T3/T2/D7/C7` (`LVCMOS15`); `led_n[5:0]`=`L16/L14/N14/N16/A13/C13` |
| **PMOD Ports (Dock)** | 4 PMOD headers; half of one PMOD is reserved for an adapted RM2 wireless module |

### Critical Tang Primer 20K Hardware Notes
1. **Shared `phy_rst_n` (`F10`):** Both `RTL8201F` and `USB3317` share `F10` active-low reset. Keep `F10` asserted low only during board reset, then drive it high continuously (reset individual PHYs via MDIO `BMCR[15]` or ULPI `FUNC_CTRL` register writes).
2. **Mixed Bank Voltages:** `btn_n[1..4]` (`T3`, `T2`, `D7`, `C7`) sit in the 1.5 V DDR3 I/O bank and must use `IO_TYPE=LVCMOS15 BANK_VCCIO=1.5`.
3. **Dual-Purpose Config Pins:** Gowin EDA must enable `use_mspi_as_gpio`, `use_sspi_as_gpio`, `use_ready_as_gpio`, and `use_done_as_gpio`.
4. **USB-OTG Host VBUS:** Verify/provide 5 V VBUS on the Dock Type-C OTG port (or use an externally powered hub / OTG power injector if the Dock revision leaves VBUS unpowered).

---

## 2. Clocking Plan (`tp20k_clock_reset.v` & `ddr3_pll_gw2a.v`)

From the `27.000 MHz` crystal (`H11`):
- **`u_pll_soc` (`rPLL`):** `IDIV_SEL=2, FBDIV_SEL=19, ODIV_SEL=4, DYN_SDIV_SEL=10` -> `CLKOUT = 180.000 MHz`, `CLKOUTD = 18.000 MHz` exact (`clk_25` net, single-domain synchronous SoC clock for Hazard3, Nimbus PC-186, SPI, UART `115,385` baud with `UART_BAUD=155`, and `PT8211` DAC divider; `8.000 MHz` CPU and `2.000 MHz` PSG use exact `8/18` and `2/18` Bresenham enables).
- **`u_pll_vid` (`rPLL` + `CLKDIV` `DIV_MODE="5"`):**
  - `VIDEO_MODE=0` (`1280×1024@60`, default): `IDIV_SEL=0, FBDIV_SEL=19, ODIV_SEL=2` -> `540.000 MHz` TMDS `FCLK`, `108.000 MHz` `pix_clk`.
  - `VIDEO_MODE=1` (`1280×720@60` fallback): `IDIV_SEL=3, FBDIV_SEL=54, ODIV_SEL=2` -> `371.250 MHz` TMDS `FCLK`, `74.250 MHz` `pix_clk`.
- **`u_qddr3` (`ddr3_pll_gw2a.v`, `FREQ_MODE=1`, `ASYNC_CLK=0`):** Placed at `PLL_L[0]` (`constraints/tang_primer_20k_dock.cst`), `27 / 1 * 11 = 297.000 MHz` DDR3 CK / `74.250 MHz` `clk_x1`, bridged safely to the `18.000 MHz` SoC clock via `ddr3_toggle_cdc.v` (`0` `RAM16`). Uses `CLKOUTD_SRC="CLKOUTP"` + preserved 2-inverter `hclk_stop_ce` dual-`DHCEN` gating to eliminate 1-FCLK write-word shifts, plus dynamic 16-step `PSDA` write-eye calibration (`0x1000_0028[4:0]` = `ddr_sw_rst` + `psda_in[3:0]`; live Dock silicon measures passing steps `[5..10]` = `135°` eye and centers at `P=7`, `157.5°`).
- **`eth_ref_clk` (`A9`, `50.000 MHz`):** RMII reference clock domain for `RTL8201F`.
- **`ulpi_clk` (`T15`, `60.000 MHz`):** ULPI synchronous clock input from `USB3317`.

---

## 3. GW2A-18C Resource & BSRAM Budget (`ENABLE_FPU=0` default)

Because `GW2A-18C` has `20,736` LUT4s and `46 × 18 Kb` BSRAMs (`~103.5 KB`), NimbusPrime uses the DDR3-XIP architecture with Hazard3 in polling mode (`CSR_M_MANDATORY=0, CSR_M_TRAP=0, NUM_IRQS=1`) and `ENABLE_FPU=0` by default (pass `make bit-tp20k ENABLE_FPU=1` for compile-time 8087 FPU inclusion):

| Resource | M5 Production PnR (`ENABLE_FPU=0`) | Utilization |
| :--- | :--- | ---: |
| **Logic** | `19,165 / 20,736` (`17,153 LUT, 1,472 ALU, 90 RAM16`) | `93%` |
| **Registers (FF)** | `7,571 / 16,173` (`7,550` Logic FF + `21` I/O FF, `0` Latches) | `47%` |
| **CLS** | `10,098 / 10,368` | `98%` |
| **BSRAM** | `43 / 46` (`3 SP, 12 SDPB, 26 DPB, 2 pROM`) | `94%` |
| **DSP** | `0.5 / 24` (`1 MULT18X18`) | `3%` |
| **rPLL** | `3 / 4` (`u_pll_soc`, `u_pll_vid`, `u_qddr3`) | `75%` |

Key BSRAM consumers include: `nimbus_vga` `40 KB` DP-VRAM (`20`), `nimbus_vga` Compact `80×25` OSD (`2`) + `1024×8` font (`1`), `nimbus_mmu_mem` `4 KB` L1 (`L1_ADDR_BITS=10`, `BIOS_IN_EXT=1`), `icache_xip` `4 KB`, `boot_sram` `2 KB` (`512 × 32`, `BOOT_ADDR_BITS=9`, `1` BSRAM), `eth_mac` RMII rings (`3`), `ulpi_usb_host` CDC (`2`), and `nimbus_sasi_if` / `fdc_if` / `sio` buffers.

---

## 4. Planned `128 MB` DDR3 & `4 MB` SPI Flash Maps

### 4.1 128 MB DDR3 (`0x8000_0000 – 0x87FF_FFFF`)
| Address Range | Size | Purpose |
| :--- | :--- | :--- |
| `0x8000_0000 – 0x8017_FFFF` | `1.5 MB` | RM Nimbus PC-186 Main RAM (Banks 0/1/2) |
| `0x8018_0000 – 0x8018_FFFF` | `64 KB` | Active Nimbus BIOS ROM (`BIOS_IN_EXT=1`, cached via L1) |
| `0x8019_0000 – 0x801F_DFFF` | `440 KB` | `ctrl_fw` DDR3-XIP `.text` / `.rodata` |
| `0x801F_E000 – 0x801F_EFFF` | `4 KB` | HTTP console TX ring buffer |
| `0x8020_0000 – 0x802F_FFFF` | `1 MB` | Mounted Floppy Drive A (`720 KB` raw) |
| `0x8030_0000 – 0x803F_FFFF` | `1 MB` | Mounted Floppy Drive B (`720 KB` raw) |
| `0x8040_0000 – 0x813F_FFFF` | `16 MB` | TFTP / HTTP / USB / MicroSD staging buffer |
| `0x8200_0000 – 0x85FF_FFFF` | `64 MB` | SASI RAMDisk (`2×32 MB` LUN 0/1 default or `1×64 MB` LUN 0) |

### 4.2 4 MB SPI Flash (`W25Q32`)
| Offset Range | Size | Purpose |
| :--- | :--- | :--- |
| `0x000000 – 0x1BFFFF` | `1.75 MB` | FPGA Bitstream (`.fs` / `.bin`; M5 `.bin` is `~887 KB`) |
| `0x1C0000 – 0x1FFFFF` | `256 KB` | `PNFW` Stage-2 Control Firmware (16 B header + `ctrl.bin`) |
| `0x300000 – 0x37FFFF` | `512 KB` | `PNRM` Multi-Slot Nimbus BIOS Pack (`v1.32f`, `v1.31a`, `v1.40d`) |
| `0x380000 – 0x38FFFF` | `64 KB` | `PNCF` Persistent `ER59256` NVRAM + Settings |

---

## 5. USB-OTG Host Design (`USB3317` ULPI): Direct & Hub Modes

Unlike Pano G2 (which always sat behind a `USB2514` High-Speed hub), the Tang Primer 20K Dock exposes a single Type-C USB-OTG port directly on `USB3317`:
1. **Direct Full-Speed / Low-Speed Device (including Logitech Unifying Receiver `046d:c52b`):**
   - `USB3317` performs Chirp-K detection at port reset (`FUNC_CTRL` `XcvrSelect=01`, `TermSelect=1` for Full-Speed when no HS chirp occurs).
   - Direct FS/LS transactions run **without `SPLIT`** (`use_split=0`) over ULPI (`60 MHz` -> `12 Mbps` / `1.5 Mbps`).
   - Composite HID devices (such as Logitech Unifying Receiver: Interface 0 Boot Keyboard `SubClass=1, Protocol=1`, Interface 1 Boot Mouse `SubClass=1, Protocol=2`) are enumerated by parsing all configuration/interface/endpoint descriptors so both keyboard and mouse interrupt IN endpoints are polled concurrently.
2. **USB 2.0 Hub Mode:**
   - When a High-Speed USB 2.0 hub (`bDeviceClass == 0x09`) is plugged in, `usb_host.c` enumerates the hub ports, routes HS downstream devices directly (`use_split=0`), and routes LS/FS downstream devices (including a Logitech Unifying Receiver plugged into a hub) using ULPI **SPLIT** (`SSPLIT` / `CSPLIT`, `use_split=1`).
