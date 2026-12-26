<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# PanoNimbus Architecture Specification

## 1. System Overview

**PanoNimbus** simulates a **Research Machines Nimbus PC-186** on a **Pano Logic G2 Rev B** (`XC6SLX150-2FGG484`, `16 MB` SPI flash, `128 MB` DDR2), **G2 Rev C** (`XC6SLX100-3FGG484`, `8 MB` SPI flash), or **G1** (`XC3S1600E-5FGG320C`, `1 MB`/`4 MB` SPI flash, `32 MB` Mobile LPDDR — Option A).

The gateware uses a **Mostly-RTL Nimbus + Hazard3 Control Plane** architecture:

```text
+-----------------------------------------------------------------------------+
|                        panonimbus_soc (clk_50 / clk_25)                     |
|                                                                             |
|  +-----------------------------------------------------------------------+  |
|  |                 Mostly-RTL RM Nimbus PC-186 Subsystem                 |  |
|  |  - Next186 80186 + ESC 8087 intercept (8.000 MHz paced / 25 MHz)      |  |
|  |  - nimbus_pcb186 (UMCS..MPCS, RELREG, 2 MHz Timers 0-2, ICU, DMA0/1)  |  |
|  |  - nimbus_mmu_mem ($0080 banking, 16 KB L1 cache, 64 KB BIOS BRAM)    |  |
|  |  - nimbus_vga ($0000-$002F, 7 modes + XOR + IGRB, 40 KB DP-BRAM)     |  |
|  |  - nimbus_ibm_util ($0030-$003F, PN 20162 NMI traps + PCF8573 RTC)    |  |
|  |  - nimbus_ay8910 ($00E0-$00EF, 2 MHz PSG + Kbd IPC -> WM8750 I2S)     |  |
|  |  - nimbus_sio ($00F0, Z80-SIO/2), nimbus_via6522 ($0480 -> INT3)      |  |
|  |  - nimbus_mouse_js ($00A0), nimbus_ipc ($00C0 + ER59256 NVRAM)        |  |
|  |  - nimbus_irq_ctrl ($0092 mask + INT0 cascade priority encoder)       |  |
|  |  - nimbus_fdc_if (WD2793 $0400/$0408) & nimbus_sasi_if ($0410) ->DMA1 |  |
|  +----------------------------------+------------------------------------+  |
|                                     | Block / FPU / HID / SIO-B / NVRAM /OSD|
|  +----------------------------------+------------------------------------+  |
|  |  Hazard3 RV32IC Control Plane (128 KB single-copy TCM, PORTB_SHARED)  |  |
|  |  - DDR2 calibration, CH7301C & WM8750 I2C init, 88E1119R MDIO init    |  |
|  |  - 8087 FPU (80-bit IEEE-754) + 64 MB DDR2 SASI RAMDisk               |  |
|  |  - spi_master: PNRM BIOS pack (v1.32f/v1.31a/v1.40d) + PNCF NVRAM     |  |
|  |  - ulpi_usb_host: USB2514 hub, HID kbd/mouse/pad, FAT32 MSC floppies  |  |
|  |  - eth_mac: MDIO/DHCP, HTTP xterm.js console, TFTP/HTTP, SIO-B UDP    |  |
|  |  - DDC2 UART KVM (ASCII + PanoMac 0xA5 binary) + 80x32 HW OSD         |  |
|  +----------------------------------+------------------------------------+  |
|                                     |                                       |
|  +----------------------------------+------------------------------------+  |
|  |  DDR2 Arbiter + ddr2_ctrl/phy_s6 (128 MB Lockstep DDR2 @ 100/50 MHz)  |  |
|  +-----------------------------------------------------------------------+  |
|                                                                             |
|  +-----------------------------------------------------------------------+  |
|  |  1280x1024@60 Scanout (108 MHz, 2xH x 4xV / 4xH x 4xV) + 80x32 OSD    |  |
|  |  -> Dual CH7301C: DVI0 (DVI-I Digital + Analog VGA) & Mirrored DVI1   |  |
|  +-----------------------------------------------------------------------+  |
+-----------------------------------------------------------------------------+
```

---

## 2. Target Hardware Envelope & Critical G2 Errata

| Parameter | G2 Rev B (`BOARD=g2b`, Default) | G2 Rev C (`BOARD=g2c`, Optional) |
| :--- | :--- | :--- |
| **FPGA Part** | `xc6slx150-2-fgg484` (`92,152` 6-LUTs, `268` `RAMB16`, `180` `DSP48A1`) | `xc6slx100-3-fgg484` (`63,288` 6-LUTs, `268` `RAMB16`, `180` `DSP48A1`) |
| **`SYS_ID`** | `0x504E_0201` (G1: `0x504E_0101`) | `0x504E_0202` |
| **Input Clock** | `125 MHz` (`Y13` from `88E1119R` `CLK125`) | `125 MHz` (`Y13` from `88E1119R` `CLK125`) |
| **DRAM** | `128 MB` Lockstep Dual-Bank DDR2 (`2 × MT47H32M16NF-25E`) | `128 MB` Lockstep Dual-Bank DDR2 |
| **SPI Flash** | `16 MB` `M25P128` (`256 KB` sectors, `pano_ldr` MultiBoot) | `8 MB` `M25P64` (`64 KB` sectors, `pano_ldr` MultiBoot) |
| **Video Output** | `CH7301C` `DVI0` (`0x76`, DVI-I digital + analog VGA) + mirrored `DVI1` (`0x75`) | Same |
| **Debug UART / KVM** | `DVI1` DDC2 (`AA21` TX / `AB19` RX, 115200 8N1) | Same |
| **Audio** | Wolfson `WM8750BL` I2S + I2C (`audio_scl`/`audio_sda`) | Same |
| **USB Host** | `SMSC USB3300` ULPI (`60 MHz`) + `USB2514` 4-port hub (`24 MHz` `W12`) | Same |
| **Ethernet** | Marvell `88E1119R` `100/1000` GMII/MII | Same |
| **Button / LEDs** | Active-low button (`H12`), active-high RGB (`E12`/`F13`/`H13`) | Same |

### Critical G2 Hardware Errata
1. **`eth_rst_n` (`R11`) MUST stay continuously HIGH (`1'b1`)** across all resets and boots; asserting it low stops `Y13` (`125 MHz`) and freezes the FPGA. Reset the Marvell PHY via MDIO `BMCR[15]` only.
2. **`usb_reset` (SMSC `USB3300` Pin 9 active-HIGH reset) MUST stay LOW (`1'b0`)** so `60 MHz` `ulpi_clk` stays active.

---

## 3. Clocking & `1280×1024@60` DVI-I / VGA Video

- **`g2_clock_reset.v` (`PLL_BASE #0`, VCO = `1000 MHz` from `125 MHz` `Y13`):**
  - `clk_125` (`125 MHz`): GMII TX / PHY reference.
  - `clk_100` / `clk_100_90` (`100 MHz`, `0°`/`90°`): DDR2 PHY (`DDR2_CLK_MHZ=100` default; `50` fallback).
  - `clk_50` (`50 MHz`): Synchronous SoC clock for Hazard3, AHB-Lite interconnect, Nimbus RTL peripherals, and exact integer dividers (`clk_50 / 25 = 2.000 MHz` for 80186 PCB timers & `AY-3-8910`; `clk_50 / 50 = 1.000 MHz` for `6522` VIA).
  - `clk_25` (`25 MHz`, phase-locked `1:2` with `clk_50`): `Next186` CPU + BIU domain (zero-CDC synchronous boundary with `clk_50`), Bresenham CE-paced at `8/25` (`8.000 MHz` exact nominal speed) or unpaced `25 MHz` Turbo mode. Also feeds `g2_audio_clkgen.v` (`12.288 MHz` / `11.290 MHz` `WM8750` MCLK).
- **`g2_clock_reset.v` (`PLL_BASE #1`, VCO = `600 MHz`):** `clk_24` (`24.000 MHz`) driven via `ODDR2` on `uhub_clkin` (`W12`).
- **`g2_video_clkgen.v` (`DCM_CLKGEN` + `DCM_SP`, `CLKFX_MD_MAX = 3.0`):**
  - Default **`108.000 MHz`** (`M=54, D=25` from `clk_50`, `0°` and `90°`) for VESA **`1280×1024@60`** (`1688×1066`, `HFP=48`, `HS=112 (+)`, `HBP=248`, `VFP=1`, `VS=3 (+)`, `VBP=38`).
  - **Exact Integer Nimbus Scaling:**
    - 80-column (`640×250`, 2bpp): `2× H × 4× V = 1280×1000`, centered vertically at `y = 12..1011` (`12 px` top/bottom Nimbus border).
    - 40-column (`320×250`, 4bpp): `4× H × 4× V = 1280×1000`, centered vertically at `y = 12..1011`.
  - **Simultaneous DVI + Analog VGA:** `CH7301C` (`0x76` `DVI0`, `0x75` mirrored `DVI1`) is configured with high-clock PLL coefficients (`0x33=0x06`, `0x34=0x26`, `0x36=0xA0`), DAC enable (`0x21=0x09`), and full TMDS + DAC power (`0x49=0xC0`), driving both DVI-D and analog VGA (via passive DVI-I-to-VGA adapter) on `DVI0`.
  - Dynamic `DCM_CLKGEN` reprogramming remains supported for fallback VESA timings (`800×600@60`, `1024×768@60`, `1280×720@60`) via EDID or OSD.

---

## 4. Nimbus RTL Subsystems & I/O Port Map

| Nimbus I/O Port | RTL Module | Behavior |
| :--- | :--- | :--- |
| `$0000 – $002F` | `nimbus_vga.v` | All 7 update modes (`40_TEXT`, `80_TEXT`, `LO_PIXEL`, `HI_PIXEL`, `ANIMATION`, `SCROLL`, `DIRECT`) + XOR bit, auto-inc `X`/`Y`, `yline`/`upmode`/`colours`/`mode`/`status` (HBlank/VBlank), 16-entry IGRB palette, `40 KB` dual-port BRAM VRAM, `1280×1024@60` scanout + `80×32` HW OSD. Yields `$0021` to NMI trapping when `util_trap_en=1`; `rd_hold_release` is gated on `io_rd || !io_rd_raw` so exact `8.000 MHz` pacing never stalls I/O reads. |
| `$0030 – $003F` | `nimbus_ibm_util.v` | Clean-room IBM Mode Utility Board (PN 20162): 0-slip synchronous NMI trapping on IBM-PC I/O ranges (`$0021`, `$0040–$0043`, `$0060–$0063`, `$0378–$037F`, `$03B4–$03BA`, `$03D4–$03DA`, `$03F8–$03FF`) with 2-slot capture + Philips `PCF8573` I2C RTC. See [IBM_UTILITY_BOARD.md](IBM_UTILITY_BOARD.md). |
| `$0080 – $0081` | `nimbus_mmu_mem.v` | RAM banking register (reset `0x07`; `0x07`/`0x0F`/`0x17`/`0x1F` across Bank 0/1/2 `1.5 MB`) + `UMCS`-gated `64 KB` BIOS ROM BRAM + `16 KB` CPU L1 cache over DDR2. |
| `$0092` | `nimbus_irq_ctrl.v` | External IRQ mask (`b0`=Disk `0x80`, `b3`=Mouse `0x88–0x8B`, `b4`=IPC `0x8C`/`0x8F`) + priority encoder driving 80186 `INT0` cascade vector handshake. |
| `$00A0 – $00A5` | `nimbus_mouse_js.v` | Dual 4-way digital joystick ports (`$00A0`/`$00A2`) + hardware quadrature step generator (`$00A4`) fed by Hazard3 `(dx, dy, buttons)`, emitting `0x88–0x8B` IRQs. |
| `$00C0 – $00C3` | `nimbus_ipc.v` | `8031` IPC protocol FSM (`0xE0..0xFE` -> `0xE1`, ops `1/2/5/6`, IRQs `0x8C`/`0x8F`) + 16-word checksummed `ER59256` NVRAM bank with dirty flag for SPI persistence. |
| `$00E0 – $00EF` | `nimbus_ay8910.v` | `2.000 MHz` `AY-3-8910` PSG (3 tone + noise + envelope + log DAC LUT) -> Philips I2S TX (`WM8750BL`) + Port A/B (`reg 14/15`) keyboard IPC bit-bang state machine. |
| `$00F0 – $00F7` | `nimbus_sio.v` | Dual-channel `Z80-SIO/2` (`WR0–WR7`, `RR0–RR2`, status-affects-vector `WR2`, 64 B RX/TX FIFOs). ChB Channel Reset (`0x18`) preserves `WR2` vector and `WR1[2]` SAV (preventing `INT 00h` divide overflow). Ch A = XT Set-1 keyboard; Ch B = Hazard3 Serial-over-UDP / RM-Net stream. |
| `$0400`, `$0408–$040F` | `nimbus_fdc_if.v` | Drive/side/motor/DMA latch (`$0400`) + `WD2793` FSM, `512 B` sector buffer BRAM, HW `DRQ` -> 80186 **DMA1**, Hazard3 block doorbell (`PCM\0` & raw `.img`). |
| `$0410 – $041F` | `nimbus_sasi_if.v` | `SASI/SCSI` phase FSM (`BUS_FREE`/`CMD`/`DATA_IN`/`DATA_OUT`/`STATUS`/`MSG`), CDB capture, `4 KB` block FIFO BRAM, HW `DRQ` -> **DMA1**, Hazard3 block doorbell. |
| `$0480 – $049F` | `nimbus_via6522.v` | `1.000 MHz` User `6522` VIA driving 80186 `INT3` (vector `0x0F`). |
| `$FF00 – $FFFF` | `nimbus_pcb186.v` / `nimbus_core.v` | 80186 PCB: `UMCS`..`MPCS`, `RELREG`/`ESC_TRAP`, `2.000 MHz` Timers 0–2, ICU, and hardware **DMA0 (`$FFC0`) & DMA1 (`$FFD0`)** bus masters. `nimbus_core.v` adds `ESC` (`0xD8–0xDF`) hardware 8087 FPU intercept and 6-bit Bresenham `8.000 MHz` CPU pacing (`8/25` on G2 `25 MHz`, `12/25` on G1 `16.667 MHz`; ungated `cpu_io_rd_ungated` avoids I/O stall deadlocks). |

---

## 5. BRAM, DDR2 & SPI Flash Memory Maps

### 5.1 BRAM Budget (`268 × RAMB16BWER` on G2B & G2C)
- Hazard3 Single-Copy Dual-Port TCM (`128 KB`, `PORTB_SHARED_RW=1`): `64 × RAMB16BWER`
- Nimbus Zero-Wait BIOS ROM BRAM (`64 KB`): `32 × RAMB16BWER`
- Nimbus `Next186` L1 Cache (`16 KB` data + tags): `10 × RAMB16BWER`
- Nimbus Video Gate Array Dual-Port VRAM (`40 KB`): `20 × RAMB16BWER`
- Hardware `80×32` OSD + `1 KB` Sync Font ROM: `3 × RAMB16BWER`
- FDC (`512 B`) + SASI (`4 KB`) + SIO FIFOs: `4 × RAMB16BWER`
- `eth_mac` RX/TX Rings (`5`) + `ulpi_usb_host` CDC Buffers (`4`): `9 × RAMB16BWER`
- **Verified ISE Total: `142 / 268 RAMB16BWER` (`52%`)** on both G2 Rev B and G2 Rev C.

### 5.2 128 MB DDR2 Map (`MEM_ADDR_W = 27`, Hazard3 Base `0x8000_0000`)
| Hazard3 Address Range | Size | Purpose |
| :--- | :--- | :--- |
| `0x8000_0000 – 0x8017_FFFF` | `1.5 MB` | Nimbus PC-186 Main RAM (Banks 0/1/2) |
| `0x8020_0000 – 0x802F_FFFF` | `1 MB` | Mounted Floppy Drive A (`720 KB` raw) |
| `0x8030_0000 – 0x803F_FFFF` | `1 MB` | Mounted Floppy Drive B (`720 KB` raw) |
| `0x8040_0000 – 0x813F_FFFF` | `16 MB` | USB / TFTP / HTTP upload staging & DDR2 calibration test |
| `0x8200_0000 – 0x85FF_FFFF` | `64 MB` | SASI RAMDisk (`2×32 MB` LUN 0/1 default or `1×64 MB` LUN 0) |

### 5.3 SPI Flash Layout (`pano_ldr` MultiBoot Safe — No Floppy Images)
| Region | G2B (`16 MB` `M25P128`, `256 KB` sectors) | G2C (`8 MB` `M25P64`, `64 KB` sectors) |
| :--- | :--- | :--- |
| Golden `pano_ldr` + MultiBoot header | `0x000000 – 0x47FFFF` (protected) | `0x000000 – 0x27FFFF` (protected) |
| PanoNimbus FPGA Bitstream | `0x480000 – 0x8BFFFF` | `0x280000 – 0x5BFFFF` |
| Multi-Slot BIOS ROM Pack (`PNRM`: `v1.32f`, `v1.31a`, `v1.40d`) | `0x900000 – 0x93FFFF` (`256 KB`) | `0x5C0000 – 0x5FFFFF` (`256 KB`) |
| Persistent `ER59256` NVRAM & Settings (`PNCF`) | `0x940000 – 0x94FFFF` (`64 KB`) | `0x600000 – 0x60FFFF` (`64 KB`) |
| **Factory Data / Station MAC** | **`0x8C0000 – 0x8FFFFF` (LOCKED)** | **`0x6B0000 – 0x6BFFFF` (LOCKED)** |
| **`pano_ldr` Settings (Last Sector)** | **`0xFC0000 – 0xFFFFFF` (LOCKED)** | **`0x7F0000 – 0x7FFFFF` (LOCKED)** |

---

## 6. Panologic G1 Architecture (`XC3S1600E-5FGG320C`, Option A)

To fit the complete PanoNimbus feature set inside Spartan-3E's `36 × RAMB16` and `14,752` slices while closing Xilinx ISE 14.7 timing (`0` errors), G1 uses **Option A** (`SYS_ID = 0x504E_0101`):

### 6.1 G1 Clock Domains (`g1_clock_reset.v` + `IDT ICS307M-02LF`)
- **`osc_clk` (`100.000 MHz`, `U10`):** Drives `u_dcm_sys` (`CLKIN_DIVIDE_BY_2`, `CLKDV_DIV=3.0`).
- **`clk_100` (`100.000 MHz`):** Single-clock SDR IOB LPDDR PHY (`lpddr_phy_s3e.v`: 3 explicit `FDRE` reset fanout trees + 8 `FDSE` nibble `oe_mux_nib` FFs).
- **`clk_50` (`50.000 MHz`):** LPDDR controller FSM (`lpddr_ctrl.v`) and `eth_refclk` / fallback pixel clock divider.
- **`clk_25` net (`16.667 MHz` = `50/3 MHz`, `60.000 ns`):** Single-domain synchronous SoC clock (Hazard3 RV32IC + `Next186` + Nimbus RTL + `lpddr_arbiter` + `isp1760_bridge`). `CLK_DIV3=1` sets exact Bresenham pacing steps (`12/25` = `8.000 MHz` CPU, `3/25` = `2.000 MHz` PCB/PSG).
- **`clk_24` (`24.000 MHz`, `u_dcm_usb` `12/25`):** `USB2513` hub clock, divided by 2 -> `12.000 MHz` for `ISP1760BE` and `WM8750BL` USB mode (`250fs = 48.000 kHz` exact).
- **`idt_clk1` (`108.000 MHz`):** `IDT ICS307M-02LF` (`0x31170A`) feeding the 6-stage `nimbus_vga.v` pipeline (`0` LUT levels into BRAM `ADDRB`, sync `1024×8` `nimbus_osd_font` Block ROM) -> `THS8135` VGA DAC (`1280×1024@60`).

### 6.2 G1 BRAM Budget (`36 / 36 RAMB16`, 100%)
| Block | Size | `RAMB16` |
| :--- | :--- | ---: |
| `nimbus_vga` Dual-Port VRAM | `40 KB` (`10240 × 32`) | 20 |
| `boot_sram` (Stage-1 `boot_g1` + `ctrl_fw_g1` `.data`/`.bss`/stack; `.data+.bss <= 4,608 B`, currently `4,272 B`) | `8 KB` (`2048 × 32`) | 4 |
| `icache_g1` (LPDDR-XIP `BL=4` CWF wrap) | `4 KB` + tags | 3 |
| `nimbus_mmu_mem` L1 Cache (`L1_ADDR_BITS=10`) | `4 KB` + tags | 3 |
| `eth_mac` (`KSZ8721BL` MII, `RX_RING_BITS=1`) | RX/TX rings | 3 |
| `nimbus_vga` Compact OSD (`OSD_COMPACT=1`) | `80×25` (`2048 × 16`) | 2 |
| `nimbus_osd_font` (sync Block ROM, lowercase folded + full punctuation) | `1024 × 8` | 1 |
| **Total** | | **36 / 36** |

### 6.3 G1 32 MB Mobile LPDDR Map (`0x8000_0000 – 0x81FF_FFFF`)
| Address Range | Size | Purpose |
| :--- | :--- | :--- |
| `0x8000_0000 – 0x8017_FFFF` | `1.5 MB` | Nimbus RAM (Banks 0/1/2) |
| `0x8018_0000 – 0x8018_FFFF` | `64 KB` | Nimbus BIOS ROM (`BIOS_IN_EXT=1`, R/O cached via L1) |
| `0x8019_0000 – 0x801F_DFFF` | `440 KB` | `ctrl_fw_g1` LPDDR-XIP (`.text`/`.rodata`) |
| `0x801F_E000 – 0x801F_EFFF` | `4 KB` | `LPDDR_CON_TX_BASE` HTTP console TX ring buffer |
| `0x801F_F000 – 0x801F_FFFF` | `4 KB` | `boot_g1` `rd_tap` calibration scratch |
| `0x8020_0000 – 0x802F_FFFF` | `1 MB` | Floppy Drive A image cache |
| `0x8030_0000 – 0x803F_FFFF` | `1 MB` | Floppy Drive B image cache |
| `0x8040_0000 – 0x807F_FFFF` | `4 MB` | TFTP / HTTP / USB staging buffer |
| `0x8080_0000 – 0x81FF_FFFF` | `24 MB` | SASI RAMDisk (`2×12 MB` LUN 0/1 default or `1×24 MB` LUN 0) |

---

## 7. Control Plane Services: KVM, OSD & Networking

- **UART KVM & OSD (`fw/ctrl/kvm_osd.c`):**
  - **ASCII Console:** Normal characters inject XT Set-1 scancodes into `Z80-SIO` Ch A; `~` introduces escape commands (`~m`, `~1/2/3`, `~t`, `~d`, `~f`, `~u`, `~s`, `~r`, `~?`, `~~`).
  - **PanoMac `0xA5` Binary UART KVM:** 7-byte framed packets (`0xA5, type, d0, d1, d2, d3, xor_chk`) supporting absolute mouse (`0x01`), relative mouse (`0x02`), HID key down/up (`0x03`), and control (`0x04`: release all / reset).
  - **USB HID / KVM OSD Routing:** `F12` toggles the hardware OSD overlay from either USB HID or binary UART KVM. While the OSD is open, menu keys (`M`/`Esc`, `1/2/3`, `T`, `D`, `F`, `U`, `S`, `R`, `?`) execute directly and all keys are consumed so they never leak to the Nimbus.
- **MDIO / DHCP & Network Services (`fw/ctrl/net_eth.c`):**
  - **Non-Blocking MDIO + DHCP:** Scans MDIO addresses for a real PHY (`88E1119R` GMII/MII auto-speed sync on G2, `KSZ8721BL` MII on G1), waits for link up + `500 ms` settle, then runs DHCP (`hostname: panonimbus`). Falls back to APIPA (`169.254.x.x`) after a `20 s` timeout; uses RFC 5737 `192.0.2.186` when no MDIO PHY is present (Verilator simulation).
  - **4-Slot TCP HTTP Server (`TCP 80`):** Serves the built-in **`xterm.js` web serial console** (`GET /`, `/index.html`, with offline plain-text fallback), `GET /status` (JSON), `GET /uart?since=<seq>`, `POST /uart`, and `PUT /drvA|/drvB|/sasi|/bios`.
  - **TFTP Server (`UDP 69`):** Streams floppy, SASI, and BIOS images directly into DDR2/LPDDR staging; routes by filename prefix (`drvA*`/`floppyA*`, `drvB*`/`floppyB*`, `sasi*`/`hd*`, `bios*`) and automatically strips the 13-byte `PCM\0` header on floppies.
  - **SIO-B & KVM UDP Bridges:** `Z80-SIO` Ch B serial-over-UDP / RM-Net bridge (`UDP 6186`) and UDP OSD/reset control (`UDP 6187`).
