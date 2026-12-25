#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate a 64 KB FAT16 USB Mass Storage simulation image (hex) for M4 Verilator tests."""

import os
import struct
import sys


def make_fat16_64k() -> bytearray:
    img = bytearray(65536)  # 128 sectors x 512 bytes

    # Sector 0: FAT16 VBR (superfloppy)
    img[0:3] = b"\xEB\x3C\x90"
    img[3:11] = b"PANONIMB"
    struct.pack_into("<H", img, 11, 512)  # Bytes/sector
    img[13] = 1                           # Sectors/cluster
    struct.pack_into("<H", img, 14, 1)    # Reserved sectors
    img[16] = 1                           # Num FATs
    struct.pack_into("<H", img, 17, 16)   # Root entries (1 sector)
    struct.pack_into("<H", img, 19, 128)  # Total sectors
    img[21] = 0xF8
    struct.pack_into("<H", img, 22, 1)    # Sectors/FAT
    img[510] = 0x55
    img[511] = 0xAA

    # Sector 1: FAT16 table (cluster 2 -> 3 -> EOC)
    fat_off = 512
    struct.pack_into("<HHHH", img, fat_off, 0xFFF8, 0xFFFF, 3, 0xFFFF)

    # Sector 2: Root directory with "TEST    IMG" (1024 bytes, cluster 2)
    root_off = 2 * 512
    img[root_off : root_off + 11] = b"TEST    IMG"
    img[root_off + 11] = 0x20             # Archive
    struct.pack_into("<H", img, root_off + 26, 2)     # First cluster = 2
    struct.pack_into("<I", img, root_off + 28, 1024)  # Size = 1024 B (2 sectors)

    # Sector 3..4 (Data cluster 2..3): TEST.IMG contents (magic 0x55AA186E at word 0)
    data_off = 3 * 512
    struct.pack_into("<I", img, data_off, 0x55AA186E)
    for i in range(4, 1024):
        img[data_off + i] = (i * 13 + 7) & 0xFF

    return img


def main() -> int:
    out_path = sys.argv[1] if len(sys.argv) > 1 else "build/m4_usb_fat.hex"
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    img = make_fat16_64k()
    with open(out_path, "w", encoding="ascii") as f:
        for b in img:
            f.write(f"{b:02x}\n")
    print(f"Generated {out_path} ({len(img)} B FAT16 USB stick with TEST.IMG)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
