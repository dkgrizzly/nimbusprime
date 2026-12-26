#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""PanoNimbus SPI Flash Packager for Panologic G1 (1 MB M25P80 / 4 MB upgraded flash).

Unified G1 SPI flash map (Option A, XC3S1600E-5FGG320C):
  0x000000 - 0x0BFFFF : FPGA bitstream (<= 786,432 B = 768 KB)
  0x0C0000 - 0x0CFFFF : PNFW Stage-2 control firmware (16 B header + <= 0xFFE0 B payload)
  0x0D0000 - 0x0DFFFF : PNCF persistent ER59256 NVRAM & settings
  0x0E0000 - 0x0FFFFF : PNRM BIOS pack (1 MB flash: 1 slot, e.g. v1.32f)
  0x0E0000 - 0x11FFFF : PNRM BIOS pack (4 MB flash: up to 3 slots: v1.32f/v1.31a/v1.40d)
  0x120000 - 0x3FFFFF : Optional floppy / SASI image region (4 MB flash only)
"""

import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
import mk_flash_g2 as mk2

PNFW_MAGIC = 0x504E4657  # "PNFW"

BIT_OFF    = 0x000000
BIT_MAX    = 0x0C0000    # 786,432 B
PNFW_OFF   = 0x0C0000
PNFW_MAX   = 0x00FFE0    # Matches fw/boot_g1/boot_g1.c PNFW_MAX_LEN
PNCF_OFF   = 0x0D0000
PNRM_OFF   = 0x0E0000
OPT_FLPA_OFF = 0x120000
OPT_FLPB_OFF = 0x220000
OPT_SASI_OFF = 0x320000


def build_pnfw_block(fw_bytes: bytes) -> bytes:
    if len(fw_bytes) == 0 or len(fw_bytes) > PNFW_MAX:
        raise ValueError(f"PNFW payload {len(fw_bytes)} B out of range (1..{PNFW_MAX} B)")
    csum = mk2.fnv1a_32(fw_bytes)
    hdr = struct.pack("<IIII", PNFW_MAGIC, len(fw_bytes), csum, 0)
    return hdr + fw_bytes


def pack_flash_g1(
    flash_mb: int,
    fw_bytes: bytes,
    bios_entries: list[tuple[str, bytes]],
    bit_bytes: bytes | None = None,
    default_slot: int = 0,
    pace_8mhz: bool = False,
    floppy_a: bytes | None = None,
    floppy_b: bytes | None = None,
    sasi_img: bytes | None = None,
) -> bytearray:
    if flash_mb not in (1, 4):
        raise ValueError(f"Unsupported G1 flash size: {flash_mb} MB (expected 1 or 4)")
    flash_size = flash_mb * 1024 * 1024
    max_bios = 1 if flash_mb == 1 else 3
    if not (1 <= len(bios_entries) <= max_bios):
        raise ValueError(f"{flash_mb} MB G1 flash supports 1..{max_bios} BIOS slot(s), got {len(bios_entries)}")

    img = bytearray(b"\xFF" * flash_size)

    if bit_bytes is not None:
        if len(bit_bytes) > BIT_MAX:
            raise ValueError(f"G1 bitstream {len(bit_bytes)} B exceeds 768 KB limit ({BIT_MAX} B)")
        img[BIT_OFF : BIT_OFF + len(bit_bytes)] = bit_bytes

    pnfw = build_pnfw_block(fw_bytes)
    img[PNFW_OFF : PNFW_OFF + len(pnfw)] = pnfw

    pncf = mk2.build_pncf_sector(bios_slot=default_slot, pace_8mhz=pace_8mhz)
    img[PNCF_OFF : PNCF_OFF + len(pncf)] = pncf

    pnrm = mk2.build_pnrm_pack(bios_entries, default_slot=default_slot)
    pnrm_max = (0x100000 - PNRM_OFF) if flash_mb == 1 else (OPT_FLPA_OFF - PNRM_OFF)
    if len(pnrm) > pnrm_max:
        raise ValueError(f"PNRM pack {len(pnrm)} B exceeds G1 slot ({pnrm_max} B)")
    img[PNRM_OFF : PNRM_OFF + len(pnrm)] = pnrm

    if flash_mb == 4:
        for label, off, end, data in [
            ("floppy_a", OPT_FLPA_OFF, OPT_FLPB_OFF, floppy_a),
            ("floppy_b", OPT_FLPB_OFF, OPT_SASI_OFF, floppy_b),
            ("sasi",     OPT_SASI_OFF, flash_size,   sasi_img),
        ]:
            if data is not None:
                cap = end - off
                if len(data) > cap:
                    raise ValueError(f"{label} image {len(data)} B exceeds slot ({cap} B)")
                img[off : off + len(data)] = data
    elif any(x is not None for x in (floppy_a, floppy_b, sasi_img)):
        raise ValueError("Optional floppy/SASI images require --flash-mb 4")

    return img


def main() -> int:
    ap = argparse.ArgumentParser(description="Pack PanoNimbus G1 unified SPI flash image (1 MB / 4 MB)")
    ap.add_argument("--flash-mb", type=int, choices=[1, 4], default=1)
    ap.add_argument("--fw", required=True, help="Stage-2 control firmware binary (build/ctrl_fw_g1.bin)")
    ap.add_argument("--bios", action="append", required=True,
                    help="BIOS entry as NAME=PATH (1 slot on 1 MB, up to 3 on 4 MB)")
    ap.add_argument("--default-slot", type=int, default=0)
    ap.add_argument("--bit", default=None, help="Optional G1 FPGA bitstream (build/panonimbus_g1.bin)")
    ap.add_argument("--pace-8mhz", action="store_true", help="Default to stock 8.000 MHz CPU pacing")
    ap.add_argument("--floppy-a", default=None, help="Optional floppy A image (4 MB flash only)")
    ap.add_argument("--floppy-b", default=None, help="Optional floppy B image (4 MB flash only)")
    ap.add_argument("--sasi", default=None, help="Optional SASI seed image (4 MB flash only)")
    ap.add_argument("-o", "--output", required=True, help="Output SPI flash image")
    args = ap.parse_args()

    fw_bytes = open(args.fw, "rb").read()
    bit_bytes = open(args.bit, "rb").read() if args.bit else None
    flp_a = open(args.floppy_a, "rb").read() if args.floppy_a else None
    flp_b = open(args.floppy_b, "rb").read() if args.floppy_b else None
    sasi = open(args.sasi, "rb").read() if args.sasi else None

    entries = []
    for spec in args.bios:
        if "=" not in spec:
            raise SystemExit(f"Invalid --bios spec '{spec}', expected NAME=PATH")
        name, path = spec.split("=", 1)
        entries.append((name, open(path, "rb").read()))

    img = pack_flash_g1(
        flash_mb=args.flash_mb,
        fw_bytes=fw_bytes,
        bios_entries=entries,
        bit_bytes=bit_bytes,
        default_slot=args.default_slot,
        pace_8mhz=args.pace_8mhz,
        floppy_a=flp_a,
        floppy_b=flp_b,
        sasi_img=sasi,
    )
    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    with open(args.output, "wb") as f:
        f.write(img)

    print(
        f"Packed {args.output}: g1-{args.flash_mb}MB size={len(img)} B "
        f"bit={len(bit_bytes) if bit_bytes else 0} B @ 0x{BIT_OFF:06x} "
        f"pnfw={len(fw_bytes)} B @ 0x{PNFW_OFF:06x} "
        f"pncf @ 0x{PNCF_OFF:06x} "
        f"pnrm={len(entries)} BIOS slot(s) @ 0x{PNRM_OFF:06x}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
