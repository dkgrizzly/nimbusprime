#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify NimbusPrime M6 Tang Primer 20K (W25Q32 4 MB) SPI Flash packaging."""

import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(__file__))
import mk_flash_tp20k as mk


def fnv1a_32_shift_add(data: bytes) -> int:
    """Bit-exact shift-add FNV-1a matching fw/boot/boot.c."""
    h = 0x811C9DC5
    for b in data:
        h ^= b
        h = (h + (h << 1) + (h << 4) + (h << 7) + (h << 8) + (h << 24)) & 0xFFFFFFFF
    return h


def main() -> int:
    repo_root = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))

    ctrl_path = os.path.join(repo_root, "build", "ctrl.bin")
    if os.path.exists(ctrl_path):
        with open(ctrl_path, "rb") as f:
            ctrl_bytes = f.read()
    else:
        ctrl_bytes = bytes(((i * 37 + 11) & 0xFF) for i in range(4096))

    # 1. Verify shift-add FNV-1a matches mk.fnv1a_32 exactly
    for vec in [b"", b"NimbusPrime", b"\x00\xFF\x55\xAA" * 64, ctrl_bytes]:
        assert fnv1a_32_shift_add(vec) == mk.fnv1a_32(vec)

    # 2. Verify PNFW partition
    pnfw = mk.build_pnfw(ctrl_bytes)
    magic, length, csum, rsvd = struct.unpack_from("<IIII", pnfw, 0)
    assert magic == mk.PNFW_MAGIC
    assert length == len(ctrl_bytes)
    assert csum == fnv1a_32_shift_add(ctrl_bytes)
    assert rsvd == 0
    assert pnfw[16:] == ctrl_bytes

    # 3. Verify PNRM multi-BIOS partition
    bios_entries: list[tuple[str, bytes]] = []
    for name, rel_path in [
        ("v1.32f", "build/nimbus_v132f.rom"),
        ("v1.31a", "build/nimbus_v131a.rom"),
        ("v1.40d", "build/nimbus_v140d.rom"),
    ]:
        full_path = os.path.join(repo_root, rel_path)
        if os.path.exists(full_path):
            with open(full_path, "rb") as f:
                blob = f.read()
        else:
            blob = bytes(((i + len(name) * 13) & 0xFF) for i in range(65536))
        bios_entries.append((name, blob))

    pnrm = mk.build_pnrm(bios_entries, default_slot=0)
    pmagic, cnt, dslot = struct.unpack_from("<IBB", pnrm, 0)
    assert pmagic == mk.PNRM_MAGIC and cnt == len(bios_entries) and dslot == 0
    for idx, (name, blob) in enumerate(bios_entries):
        nm, rel, ln, crc, flags = struct.unpack_from("<8sIIII", pnrm, 16 + idx * 24)
        assert nm.split(b"\x00", 1)[0].decode("ascii") == name
        assert rel == 0x1000 + idx * 65536
        assert ln == 65536
        assert crc == (zlib.crc32(blob) & 0xFFFFFFFF)
        assert flags == 0
        assert pnrm[rel : rel + ln] == blob

    # 4. Verify PNCF NVRAM/config records (default & flagged)
    pncf0 = mk.build_pncf(bios_slot=0, pace_8mhz=False, ram_1536k=False)
    cmagic, ver, bslot, flags = struct.unpack_from("<IBBB", pncf0, 0)
    assert cmagic == mk.PNCF_MAGIC and ver == 1 and bslot == 0 and flags == 0
    for i, expected in enumerate(mk.DEFAULT_NVRAM):
        assert struct.unpack_from("<H", pncf0, 8 + i * 2)[0] == expected
    assert struct.unpack_from("<I", pncf0, 40)[0] == mk.fnv1a_32(pncf0[:40])

    pncf1 = mk.build_pncf(bios_slot=2, pace_8mhz=True, ram_1536k=True)
    cmagic1, ver1, bslot1, flags1 = struct.unpack_from("<IBBB", pncf1, 0)
    assert cmagic1 == mk.PNCF_MAGIC and ver1 == 1 and bslot1 == 2 and flags1 == 3
    assert struct.unpack_from("<I", pncf1, 40)[0] == mk.fnv1a_32(pncf1[:40])

    # 5. Verify full 4 MB W25Q32 packed image & 0xFF gaps
    bit_path = os.path.join(
        repo_root, "build", "gowin_tp20k", "nimbusprime_tp20k", "impl", "pnr", "nimbusprime_tp20k.bin"
    )
    if os.path.exists(bit_path):
        with open(bit_path, "rb") as f:
            bit_bytes = f.read()
    else:
        bit_bytes = b"\xFF\xFF\xFF\xFF" + bytes(((i * 19) & 0xFF) for i in range(65532))

    img = mk.pack_full_image(
        ctrl_bytes=ctrl_bytes,
        bit_bytes=bit_bytes,
        bios_entries=bios_entries,
        default_slot=0,
        pace_8mhz=False,
        ram_1536k=False,
        include_pncf=True,
    )
    assert len(img) == mk.FLASH_SIZE
    assert bytes(img[mk.BIT_OFF : mk.BIT_OFF + len(bit_bytes)]) == bit_bytes
    assert bytes(img[mk.PNFW_OFF : mk.PNFW_OFF + len(pnfw)]) == pnfw
    assert bytes(img[mk.PNRM_OFF : mk.PNRM_OFF + len(pnrm)]) == pnrm
    assert bytes(img[mk.PNCF_OFF : mk.PNCF_OFF + len(pncf0)]) == pncf0
    assert img[0x200000:0x300000] == b"\xFF" * (0x300000 - 0x200000)
    assert img[0x390000:0x400000] == b"\xFF" * (0x400000 - 0x390000)

    print("PASS: M6 TP20K W25Q32 SPI flash packaging verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
