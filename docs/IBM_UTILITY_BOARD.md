<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# RM Nimbus IBM Mode Utility Board (PN 20162) — Clean-Room Specification

This document describes the clean-room hardware model implemented in [`rtl/nimbus/nimbus_ibm_util.v`](../rtl/nimbus/nimbus_ibm_util.v) to support RM Nimbus PC-186 IBM Mode (`SETPC` / `SETPC3`) and real-time clock (`CLOCK.SYS`) software.

## I/O Port Map (`$0030`–`$003F`)

All registers are 16-bit word-aligned.

| Port | Direction | Bits | Description |
| :--- | :--- | :--- | :--- |
| `$0030` | Write | `[11]` | Trap enable (`1` = enable IBM-PC I/O port trapping, `0` = disable). Clears latched trap slots and resets Slot 0 address to `$0030`. |
| `$0030` | Read | `[15]` | I2C SDA input level (wired-AND host + PCF8573 slave). |
| | | `[14]` | Slot 0 direction (`1` = write/`OUT`, `0` = read/`IN`). |
| | | `[13]` | Slot 0 `/BHE` (low byte even access = `1`, high byte or word = `0`). |
| | | `[12]` | Slot 1 valid / second trapped cycle available (also set on even 16-bit `OUT` split). |
| | | `[11]` | Trap enable readback (probed by both `CLOCK.SYS` and `SETPC3`). |
| | | `[10:0]` | Slot 0 trapped 11-bit I/O port address (`$030` when cleared/no trap). |
| `$0034` | Write | `[15]` | I2C `SDA_OUT` (`1` = high, `0` = low). |
| | | `[14]` | I2C `SDA_OE` (`1` = drive SDA, `0` = release/float high for ACK or read). |
| | | `[13]` | I2C `SCL` clock output. |
| `$0034` | Read | `[15:0]` | Slot 0 captured write data (bus-aligned). |
| `$0038` | Read | `[14:0]` | Slot 1 status/address (same bit layout as `$0030`, bit `[15]=1`). |
| `$003C` | Read | `[15:0]` | Slot 1 captured write data (bus-aligned). |

## Trapped IBM-PC I/O Port Ranges

When `util_en && trap_en`, any CPU `IN` or `OUT` cycle targeting these ranges raises a synchronous 0-slip `INT 2` (NMI) on the exact instruction cycle before the next instruction executes:

- `$0021` — 8259 PIC IMR (odd byte only; `$0020` is untouched)
- `$0040`–`$0043` — 8253/8254 PIT
- `$0060`–`$0063` — 8255 PPI
- `$0378`–`$037F` — LPT1 parallel port
- `$03B4`–`$03BA` — MDA CRT controller & status
- `$03D4`–`$03DA` — CGA CRT controller, mode, color, & status
- `$03F8`–`$03FF` — COM1 8250/16450 UART

A 16-bit word write to an even address (e.g., `OUT 0x3D4, AX`) automatically populates both Slot 0 (`addr`) and Slot 1 (`addr + 1`) and sets `$0030[12] = 1`.

## Philips PCF8573 Real-Time Clock (I2C `0xD0` W / `0xD1` R)

- **Mode Byte `0x10`**: Select status read (`0x00` = battery/power OK, bit 0 = power-fail flag).
- **Mode Byte `0x20`**: `TIME_SET` — clears seconds, sub-second divider, and power-fail flag.
- **Registers (auto-incrementing on multi-byte R/W):**
  - `0`: Hours (BCD `00`–`23`)
  - `1`: Minutes (BCD `00`–`59`)
  - `2`: Day of month (BCD `01`–`31`)
  - `3`: Month (BCD `01`–`12`)
  - `5`: Year minus 1900 (binary, defaults to `89` = 1989)
  - `7`: Last-seen month shadow (BCD)
- Hazard3 can also read/write the RTC directly via `NMB_RTC_TIME` (`0x1000_6094`) and `NMB_RTC_DATE` (`0x1000_6098`).
