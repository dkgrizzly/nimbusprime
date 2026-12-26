#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify PanoNimbus M12 unified SPI Flash packaging for Panologic G1 (1 MB & 4 MB)."""

import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(__file__))
import mk_flash_g1 as mk1
import mk_flash_g2 as mk2


def verify_g1(flash_mb: int, fw_bytes: bytes, bios_entries: list[tuple[str, bytes]]) -> None:
    fake_bit = b"\xAA\x99\x55\x66" + bytes((i * 13) & 0xFF for i in range(65532))
    img = mk1.pack_flash_g1(
        flash_mb=flash_mb,
        fw_bytes=fw_bytes,
        bios_entries=bios_entries,
        bit_bytes=fake_bit,
        default_slot=0,
    )
    assert len(img) == flash_mb * 1024 * 1024
    # Bitstream check
    assert img[mk1.BIT_OFF : mk1.BIT_OFF + 4] == b"\xAA\x99\x55\x66"
    # PNFW check (matches fw/boot_g1/boot_g1.c)
    magic, ln, csum, rsv = struct.unpack_from("<IIII", img, mk1.PNFW_OFF)
    assert magic == mk1.PNFW_MAGIC and ln == len(fw_bytes) and rsv == 0
    payload = bytes(img[mk1.PNFW_OFF + 16 : mk1.PNFW_OFF + 16 + ln])
    assert payload == fw_bytes
    assert csum == mk2.fnv1a_32(payload)
    # PNCF check
    cmagic, ver, bslot, flags = struct.unpack_from("<IBBB", img, mk1.PNCF_OFF)
    assert cmagic == mk2.PNCF_MAGIC and ver == 1 and bslot == 0 and flags == 0
    csum_cf = struct.unpack_from("<I", img, mk1.PNCF_OFF + 40)[0]
    assert csum_cf == mk2.fnv1a_32(bytes(img[mk1.PNCF_OFF : mk1.PNCF_OFF + 40]))
    # PNRM check
    rmagic, cnt, dslot = struct.unpack_from("<IBB", img, mk1.PNRM_OFF)
    assert rmagic == mk2.PNRM_MAGIC and cnt == len(bios_entries) and dslot == 0
    for idx, (name, blob) in enumerate(bios_entries):
        nm, rel, rlen, rcrc, _ = struct.unpack_from("<8sIIII", img, mk1.PNRM_OFF + 16 + idx * 24)
        assert nm.split(b"\x00", 1)[0].decode("ascii") == name
        assert rlen == 65536
        actual = bytes(img[mk1.PNRM_OFF + rel : mk1.PNRM_OFF + rel + rlen])
        assert actual == blob
        assert rcrc == (zlib.crc32(blob) & 0xFFFFFFFF)


def main() -> int:
    fw_path = "build/ctrl_fw_g1.bin"
    fw_bytes = open(fw_path, "rb").read() if os.path.exists(fw_path) else bytes((i * 7) & 0xFF for i in range(4096))

    bios_all = []
    for name, path in [
        ("v1.32f", "build/nimbus_v132f.rom"),
        ("v1.31a", "build/nimbus_v131a.rom"),
        ("v1.40d", "build/nimbus_v140d.rom"),
    ]:
        if os.path.exists(path):
            blob = open(path, "rb").read()
        else:
            blob = bytes(((i + len(name)) & 0xFF) for i in range(65536))
        bios_all.append((name, blob))

    verify_g1(1, fw_bytes, bios_all[:1])
    verify_g1(4, fw_bytes, bios_all)

    # Reject oversized bitstream (> 768 KB)
    try:
        mk1.pack_flash_g1(1, fw_bytes, bios_all[:1], bit_bytes=b"\x00" * (mk1.BIT_MAX + 1))
        raise AssertionError("Expected ValueError for oversized G1 bitstream")
    except ValueError:
        pass

    # Reject > 1 BIOS slot on 1 MB flash
    try:
        mk1.pack_flash_g1(1, fw_bytes, bios_all[:2])
        raise AssertionError("Expected ValueError for 2 BIOS slots on 1 MB G1 flash")
    except ValueError:
        pass

    print(f"PASS: M12 G1 flash packaging verified (1 MB & 4 MB, fw={len(fw_bytes)} B, bounds enforced)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
