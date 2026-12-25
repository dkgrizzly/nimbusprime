#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify PanoNimbus M6 pano_ldr-safe SPI Flash packaging for G2 Rev B (16 MB) & G2 Rev C (8 MB)."""

import os
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
import mk_flash_g2 as mk


def verify_board(board: str, bios_entries: list[tuple[str, bytes]]) -> None:
    fake_bit = b"\xAA\x99\x55\x66" + bytes((i * 17) & 0xFF for i in range(65532))
    img = mk.pack_flash(board, bios_entries, bit_bytes=fake_bit, default_slot=0)
    lay = mk.LAYOUTS[board]
    assert len(img) == lay["flash_size"]
    # Bitstream check
    assert img[lay["bit_off"] : lay["bit_off"] + 4] == b"\xAA\x99\x55\x66"
    # PNRM check
    magic, cnt, dslot = struct.unpack_from("<IBB", img, lay["pnrm_off"])
    assert magic == mk.PNRM_MAGIC and cnt == len(bios_entries) and dslot == 0
    for idx, (name, blob) in enumerate(bios_entries):
        nm, rel, ln, crc, _ = struct.unpack_from("<8sIIII", img, lay["pnrm_off"] + 16 + idx * 24)
        assert nm.split(b"\x00", 1)[0].decode("ascii") == name
        assert ln == 65536
        actual = bytes(img[lay["pnrm_off"] + rel : lay["pnrm_off"] + rel + ln])
        assert actual == blob
    # PNCF check
    cmagic, ver, bslot, flags = struct.unpack_from("<IBBB", img, lay["pncf_off"])
    assert cmagic == mk.PNCF_MAGIC and ver == 1 and bslot == 0 and flags == 0
    csum_got = struct.unpack_from("<I", img, lay["pncf_off"] + 40)[0]
    assert csum_got == mk.fnv1a_32(bytes(img[lay["pncf_off"] : lay["pncf_off"] + 40]))
    # Guardrails: Factory MAC & pano_ldr sectors completely untouched (0xFF)
    assert img[lay["mac_off"] : lay["mac_off"] + 65536] == b"\xFF" * 65536
    assert img[lay["ldr_off"] : lay["ldr_off"] + 65536] == b"\xFF" * 65536


def main() -> int:
    bios_entries = []
    for name, path in [
        ("v1.32f", "build/nimbus_v132f.rom"),
        ("v1.31a", "build/nimbus_v131a.rom"),
        ("v1.40d", "build/nimbus_v140d.rom"),
    ]:
        if os.path.exists(path):
            blob = open(path, "rb").read()
        else:
            blob = bytes(((i + len(name)) & 0xFF) for i in range(65536))
        bios_entries.append((name, blob))

    verify_board("g2b", bios_entries)
    verify_board("g2c", bios_entries)
    print("PASS: M6 pano_ldr-safe MultiBoot flash packaging verified for G2B (16 MB) & G2C (8 MB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
