#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""NimbusPrime Tang Primer 20K Dock (W25Q32 4 MB) SPI Flash Packager.

Flash Partition Map (matching fw/boot/boot.c and fw/ctrl/spi_flash.c):
  0x000000 - 0x1BFFFF (1.75 MB): Gowin GW2A-18C FPGA bitstream (.bin)
  0x1C0000 - 0x1FFFFF (256 KB) : PNFW Stage-2 Control Firmware (16 B header + ctrl.bin)
  0x300000 - 0x37FFFF (512 KB) : PNRM Multi-Slot Nimbus BIOS Pack (up to 4 x 64 KB ROMs)
  0x380000 - 0x38FFFF (64 KB)  : PNCF Persistent ER59256 NVRAM + Settings
"""

import argparse
import os
import struct
import sys
import zlib

FLASH_SIZE = 4 * 1024 * 1024  # 0x400000 (W25Q32)

BIT_OFF = 0x000000
BIT_END = 0x1C0000

PNFW_OFF = 0x1C0000
PNFW_END = 0x200000
PNFW_MAGIC = 0x504E4657  # "PNFW"
PNFW_MAX_LEN = 0x0003FFE0

PNRM_OFF = 0x300000
PNRM_END = 0x380000
PNRM_MAGIC = 0x504E524D  # "PNRM"

PNCF_OFF = 0x380000
PNCF_END = 0x390000
PNCF_MAGIC = 0x504E4346  # "PNCF"

# Checksummed RM Nimbus ER59256 default NVRAM words (verified on v1.32f/v1.31a/v1.40d)
DEFAULT_NVRAM = [
    0x7F01, 0xEB01, 0x00E8, 0x2000, 0x0000, 0x0000, 0x0000, 0x0000,
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x8B00, 0x0000, 0x0000,
]


def fnv1a_32(data: bytes) -> int:
    """Compute 32-bit FNV-1a hash matching fw/boot/boot.c and fw/ctrl/spi_flash.c."""
    h = 0x811C9DC5
    for b in data:
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def build_pnfw(ctrl_bytes: bytes) -> bytes:
    """Build 16-byte PNFW header followed by Stage-2 ctrl.bin payload."""
    if not (1 <= len(ctrl_bytes) <= PNFW_MAX_LEN):
        raise ValueError(
            f"ctrl.bin length {len(ctrl_bytes)} B out of range (1..{PNFW_MAX_LEN})"
        )
    hdr = struct.pack("<IIII", PNFW_MAGIC, len(ctrl_bytes), fnv1a_32(ctrl_bytes), 0)
    blob = hdr + ctrl_bytes
    if len(blob) > (PNFW_END - PNFW_OFF):
        raise ValueError(f"PNFW image {len(blob)} B exceeds PNFW partition")
    return blob


def build_pnrm(bios_entries: list[tuple[str, bytes]], default_slot: int = 0) -> bytes:
    """Build PNRM multi-slot Nimbus BIOS pack (4 KB header + 1..4 x 64 KB ROMs)."""
    if not (1 <= len(bios_entries) <= 4):
        raise ValueError("PNRM requires 1..4 BIOS slots")
    if not (0 <= default_slot < len(bios_entries)):
        raise ValueError(f"Invalid default BIOS slot {default_slot}")

    hdr = bytearray(0x1000)
    struct.pack_into("<IBB10x", hdr, 0, PNRM_MAGIC, len(bios_entries), default_slot)

    body = bytearray()
    rel = 0x1000
    for idx, (name, blob) in enumerate(bios_entries):
        if len(blob) != 65536:
            raise ValueError(f"BIOS slot {name} must be exactly 65536 bytes, got {len(blob)}")
        nm = name.encode("ascii")[:7].ljust(8, b"\x00")
        crc = zlib.crc32(blob) & 0xFFFFFFFF
        struct.pack_into("<8sIIII", hdr, 16 + idx * 24, nm, rel, len(blob), crc, 0)
        body.extend(blob)
        rel += len(blob)

    pack = bytes(hdr) + bytes(body)
    if len(pack) > (PNRM_END - PNRM_OFF):
        raise ValueError(f"PNRM pack {len(pack)} B exceeds PNRM partition ({PNRM_END - PNRM_OFF} B)")
    return pack


def build_pncf(
    bios_slot: int = 0,
    pace_8mhz: bool = False,
    ram_1536k: bool = False,
) -> bytes:
    """Build 44-byte PNCF persistent ER59256 NVRAM + settings record."""
    if not (0 <= bios_slot < 4):
        raise ValueError(f"Invalid bios_slot {bios_slot}")
    flags = (1 if pace_8mhz else 0) | (2 if ram_1536k else 0)
    buf = bytearray(44)
    struct.pack_into("<IBBBB", buf, 0, PNCF_MAGIC, 1, bios_slot, flags, 0)
    for i, w in enumerate(DEFAULT_NVRAM):
        struct.pack_into("<H", buf, 8 + i * 2, w)
    struct.pack_into("<I", buf, 40, fnv1a_32(bytes(buf[:40])))
    return bytes(buf)


def pack_full_image(
    ctrl_bytes: bytes | None = None,
    bit_bytes: bytes | None = None,
    bios_entries: list[tuple[str, bytes]] | None = None,
    default_slot: int = 0,
    pace_8mhz: bool = False,
    ram_1536k: bool = False,
    include_pncf: bool = True,
) -> bytearray:
    """Pack requested partitions into a 4 MB (0xFF-erased) W25Q32 flash image."""
    assert BIT_END <= PNFW_OFF < PNFW_END <= PNRM_OFF < PNRM_END <= PNCF_OFF < PNCF_END <= FLASH_SIZE

    img = bytearray(b"\xFF" * FLASH_SIZE)

    if bit_bytes is not None:
        max_bit = BIT_END - BIT_OFF
        if len(bit_bytes) > max_bit:
            raise ValueError(f"Bitstream {len(bit_bytes)} B exceeds BIT partition ({max_bit} B)")
        img[BIT_OFF : BIT_OFF + len(bit_bytes)] = bit_bytes

    if ctrl_bytes is not None:
        pnfw = build_pnfw(ctrl_bytes)
        img[PNFW_OFF : PNFW_OFF + len(pnfw)] = pnfw

    if bios_entries is not None:
        pnrm = build_pnrm(bios_entries, default_slot=default_slot)
        img[PNRM_OFF : PNRM_OFF + len(pnrm)] = pnrm

    if include_pncf:
        pncf = build_pncf(bios_slot=default_slot, pace_8mhz=pace_8mhz, ram_1536k=ram_1536k)
        assert len(pncf) <= (PNCF_END - PNCF_OFF)
        img[PNCF_OFF : PNCF_OFF + len(pncf)] = pncf

    return img


def _write_blob(path: str, data: bytes | bytearray) -> None:
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def main() -> int:
    ap = argparse.ArgumentParser(description="Pack NimbusPrime Tang Primer 20K W25Q32 SPI flash partitions")
    ap.add_argument("--ctrl", default=None, help="Path to Stage-2 control firmware binary (ctrl.bin)")
    ap.add_argument("--pnfw-out", default=None, help="Output path for PNFW partition (flash @ 0x1C0000)")
    ap.add_argument(
        "--bios",
        action="append",
        default=None,
        help="BIOS entry as NAME=PATH (e.g. v1.32f=build/nimbus_v132f.rom), up to 4 slots",
    )
    ap.add_argument("--default-slot", type=int, default=0, help="Default PNRM BIOS slot (0..3)")
    ap.add_argument("--pnrm-out", default=None, help="Output path for PNRM partition (flash @ 0x300000)")
    ap.add_argument("--pncf-out", default=None, help="Output path for PNCF partition (flash @ 0x380000)")
    ap.add_argument("--pace-8mhz", action="store_true", help="Default to stock 8.000 MHz CPU pacing in PNCF")
    ap.add_argument("--ram-1536k", action="store_true", help="Default to 1536 KB Nimbus RAM in PNCF")
    ap.add_argument("--bit", default=None, help="Path to raw FPGA bitstream (.bin) for full image")
    ap.add_argument("--full-out", default=None, help="Output path for full 4 MB W25Q32 SPI flash image")
    args = ap.parse_args()

    if not any([args.pnfw_out, args.pnrm_out, args.pncf_out, args.full_out]):
        ap.error("At least one of --pnfw-out, --pnrm-out, --pncf-out, or --full-out is required")

    ctrl_bytes = None
    if args.ctrl is not None:
        with open(args.ctrl, "rb") as f:
            ctrl_bytes = f.read()

    bios_entries = None
    if args.bios:
        bios_entries = []
        for spec in args.bios:
            if "=" not in spec:
                raise SystemExit(f"Invalid --bios spec '{spec}', expected NAME=PATH")
            name, path = spec.split("=", 1)
            with open(path, "rb") as f:
                bios_entries.append((name, f.read()))

    bit_bytes = None
    if args.bit is not None:
        with open(args.bit, "rb") as f:
            bit_bytes = f.read()

    if args.pnfw_out is not None:
        if ctrl_bytes is None:
            raise SystemExit("--pnfw-out requires --ctrl")
        pnfw = build_pnfw(ctrl_bytes)
        _write_blob(args.pnfw_out, pnfw)
        print(f"Wrote {args.pnfw_out}: PNFW {len(pnfw)} B (payload={len(ctrl_bytes)} B) @ 0x{PNFW_OFF:06x}")

    if args.pnrm_out is not None:
        if not bios_entries:
            raise SystemExit("--pnrm-out requires at least one --bios NAME=PATH")
        pnrm = build_pnrm(bios_entries, default_slot=args.default_slot)
        _write_blob(args.pnrm_out, pnrm)
        print(f"Wrote {args.pnrm_out}: PNRM {len(pnrm)} B ({len(bios_entries)} slots, default={args.default_slot}) @ 0x{PNRM_OFF:06x}")

    if args.pncf_out is not None:
        pncf = build_pncf(
            bios_slot=args.default_slot,
            pace_8mhz=args.pace_8mhz,
            ram_1536k=args.ram_1536k,
        )
        _write_blob(args.pncf_out, pncf)
        print(f"Wrote {args.pncf_out}: PNCF {len(pncf)} B (slot={args.default_slot}) @ 0x{PNCF_OFF:06x}")

    if args.full_out is not None:
        img = pack_full_image(
            ctrl_bytes=ctrl_bytes,
            bit_bytes=bit_bytes,
            bios_entries=bios_entries,
            default_slot=args.default_slot,
            pace_8mhz=args.pace_8mhz,
            ram_1536k=args.ram_1536k,
            include_pncf=True,
        )
        _write_blob(args.full_out, img)
        print(
            f"Wrote {args.full_out}: full 4 MB W25Q32 image "
            f"(bit={len(bit_bytes) if bit_bytes else 0} B, "
            f"ctrl={len(ctrl_bytes) if ctrl_bytes else 0} B, "
            f"bios_slots={len(bios_entries) if bios_entries else 0})"
        )

    return 0


if __name__ == "__main__":
    sys.exit(main())
