<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# NimbusPrime Hardware Bring-Up Guide (Tang Primer 20K Dock)

This guide covers building and operating **NimbusPrime** on the **Sipeed Tang Primer 20K** core module (`GW2A-LV18PG256C8/I7`) mounted on the **Dock** carrier board.

## 1. Prerequisites & Media Preparation

NimbusPrime does **not** redistribute copyrighted RM Nimbus BIOS ROMs or MS-DOS disk images. Validate your local ROM pairs and floppy images:

```sh
make check-media NIMBUS_MEDIA_DIR=/path/to/nimbus
```

## 2. Building & Flashing (M1 Smoke Test)

```sh
# Build smoke_tp20k_top bitstream via Gowin EDA (gw_sh):
make bit-smoke-tp20k

# Program SRAM (volatile test) or SPI flash via openFPGALoader:
openFPGALoader -b tangprimer20k build/gowin_smoke/impl/pnr/smoke_tp20k.fs
```

## 3. Dock Hardware Connections

1. **BL702 USB-JTAG / Debug UART (115200 8N1):** Connect the Dock JTAG/UART USB-C port to your host PC (`M11` TX, `T13` RX).
2. **HDMI:** Connect the Dock HDMI port (`1280×1024@60` or `1280×720@60`).
3. **Ethernet:** Connect RJ45 (`RTL8201F` 10/100 RMII).
4. **Audio:** Connect headphones or line-in to the Dock 3.5 mm audio jack (`PT8211` DAC + `LPA4809` PA).
5. **USB-OTG Host:** Connect a Logitech Unifying Receiver (`046d:c52b`) directly or via a USB 2.0 Hub (ensure 5 V VBUS is supplied on the OTG port).
6. **MicroSD:** Insert a FAT16/FAT32 microSD card into the Core board TF slot for `.img`/`.rom` loading.
7. **PMODs:** 4 Dock PMOD headers are available; half of one PMOD is reserved for an adapted RM2 wireless module.
