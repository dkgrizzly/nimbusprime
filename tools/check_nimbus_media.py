#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate user-supplied RM Nimbus BIOS ROM pairs and PCM/raw floppy disk images.

Interleaves sys-2 (even/low bytes) + sys-1 (odd/high bytes) into flat 64 KB BIOS
images inside build/ (gitignored) without committing copyrighted assets.
"""

import argparse
import binascii
import os
import struct
import sys

ROM_SETS = {
    "v1.32f": {
        "even": ("sys-2-1.32f-22779-1989-10-20.rom", 0x0BE3DB64),
        "odd":  ("sys-1-1.32f-22779-1989-10-20.rom", 0x786C31E8),
        "out":  "nimbus_v132f.rom",
    },
    "v1.31a": {
        "even": ("sys2-1.31a-16129-1986-06-18.rom", 0xB224359D),
        "odd":  ("sys1-1.31a-16128-1986-06-18.rom", 0x6416EB05),
        "out":  "nimbus_v131a.rom",
    },
    "v1.40d": {
        "even": ("sys-2-1.40d.rom", 0xB0826B0B),
        "odd":  ("sys-1-1.40d.rom", 0xB8D3DC0B),
        "out":  "nimbus_v140d.rom",
    },
}

# Expected 80186 reset vector at FFFF0: MOV AX,0xF038; MOV DX,0xFFA0; OUT DX,AX; JMP F000:0004
EXPECTED_RESET_PREFIX = bytes.fromhex("b838f0baa0ffefea040000f0")


def crc32_u32(data: bytes) -> int:
    return binascii.crc32(data) & 0xFFFFFFFF


def validate_and_interleave_roms(roms_dir: str, out_dir: str) -> int:
    found = 0
    for ver, spec in ROM_SETS.items():
        even_name, even_crc = spec["even"]
        odd_name, odd_crc = spec["odd"]
        even_path = os.path.join(roms_dir, even_name)
        odd_path = os.path.join(roms_dir, odd_name)
        if not (os.path.isfile(even_path) and os.path.isfile(odd_path)):
            print(f"SKIP: BIOS {ver} pair not found in {roms_dir}")
            continue

        even_data = open(even_path, "rb").read()
        odd_data = open(odd_path, "rb").read()
        if len(even_data) != 32768 or len(odd_data) != 32768:
            print(f"ERROR: BIOS {ver} ROM size mismatch ({len(even_data)}, {len(odd_data)})", file=sys.stderr)
            return -1

        ec = crc32_u32(even_data)
        oc = crc32_u32(odd_data)
        if ec != even_crc or oc != odd_crc:
            print(
                f"ERROR: BIOS {ver} CRC32 mismatch "
                f"(even=0x{ec:08X} exp 0x{even_crc:08X}, odd=0x{oc:08X} exp 0x{odd_crc:08X})",
                file=sys.stderr,
            )
            return -1

        flat = bytearray(65536)
        flat[0::2] = even_data
        flat[1::2] = odd_data
        if bytes(flat[0xFFF0:0xFFFC]) != EXPECTED_RESET_PREFIX:
            print(
                f"ERROR: BIOS {ver} interleaved reset vector mismatch: {flat[0xFFF0:0xFFFC].hex()}",
                file=sys.stderr,
            )
            return -1

        os.makedirs(out_dir, exist_ok=True)
        out_path = os.path.join(out_dir, spec["out"])
        with open(out_path, "wb") as f:
            f.write(flat)
        print(f"OK: BIOS {ver} -> {out_path} (64 KB, flat CRC32=0x{crc32_u32(flat):08X})")
        found += 1
    return found


def validate_floppy_image(img_path: str, out_dir: str) -> bool:
    if not os.path.isfile(img_path):
        print(f"SKIP: floppy image not found at {img_path}")
        return False

    data = open(img_path, "rb").read()
    offset = 0
    if data[:4] == b"PCM\x00":
        sec_code, tracks, spt = struct.unpack(">HHH", data[4:10])
        sides = data[12]
        sec_sz = sec_code if sec_code >= 128 else (128 << sec_code)
        offset = 13
        expected = tracks * spt * sides * sec_sz
        if len(data) - offset != expected:
            print(
                f"ERROR: PCM image payload size {len(data) - offset} != expected {expected}",
                file=sys.stderr,
            )
            return False
        print(
            f"OK: PCM floppy {os.path.basename(img_path)} "
            f"({tracks}T x {sides}H x {spt}S x {sec_sz}B = {expected} B + 13 B header)"
        )
    else:
        print(f"OK: raw floppy {os.path.basename(img_path)} ({len(data)} B)")

    boot = data[offset:offset + 512]
    oem = boot[3:11].decode("ascii", errors="replace")
    bps, spc, res, fats, roots, tot_sec, media, spf, bpb_spt, bpb_heads = struct.unpack(
        "<HBHBHHBHHH", boot[11:28]
    )
    if bps != 512 or tot_sec == 0:
        print(f"ERROR: unexpected FAT12 BPB in {img_path} (bps={bps}, tot_sec={tot_sec})", file=sys.stderr)
        return False

    os.makedirs(out_dir, exist_ok=True)
    raw_out = os.path.join(out_dir, "nimbus_welcome_raw.img")
    with open(raw_out, "wb") as f:
        f.write(data[offset:])
    print(
        f"OK: FAT12 BPB OEM='{oem.strip()}' bps={bps} spc={spc} fats={fats} "
        f"sectors={tot_sec} media=0x{media:02X} ({bpb_spt}S/{bpb_heads}H) -> {raw_out}"
    )
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="Validate RM Nimbus BIOS ROMs and floppy images.")
    ap.add_argument("--media-dir", default=os.environ.get("NIMBUS_MEDIA_DIR", ""), help="Directory containing roms/ and nimbus-welcome.img")
    ap.add_argument("--out-dir", default="build", help="Output directory for flat build artifacts")
    args = ap.parse_args()

    if not args.media_dir or not os.path.isdir(args.media_dir):
        print("ERROR: set --media-dir or NIMBUS_MEDIA_DIR to your RM Nimbus media folder", file=sys.stderr)
        return 1

    roms_dir = os.path.join(args.media_dir, "roms")
    n_roms = validate_and_interleave_roms(roms_dir, args.out_dir)
    if n_roms <= 0:
        print("ERROR: no valid RM Nimbus BIOS ROM pairs found", file=sys.stderr)
        return 1

    welcome_path = os.path.join(args.media_dir, "nimbus-welcome.img")
    if not validate_floppy_image(welcome_path, args.out_dir):
        return 1

    print(f"Media check OK: {n_roms} BIOS ROM sets + welcome disk validated.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
