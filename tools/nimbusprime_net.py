#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""NimbusPrime Host Ethernet Utility: TFTP/HTTP Disk & BIOS Uploader + Z80-SIO Ch B Bridge."""

import argparse
import socket
import struct
import sys


def tftp_put(host: str, remote_name: str, data: bytes, port: int = 69, timeout: float = 3.0) -> int:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(timeout)
    wrq = struct.pack("!H", 2) + remote_name.encode("ascii") + b"\x00octet\x00"
    sock.sendto(wrq, (host, port))
    ack, peer = sock.recvfrom(512)
    op, blk = struct.unpack("!HH", ack[:4])
    if op != 4 or blk != 0:
        raise RuntimeError(f"Unexpected TFTP ACK0: op={op} blk={blk}")

    seq = 1
    off = 0
    while True:
        chunk = data[off : off + 512]
        pkt = struct.pack("!HH", 3, seq & 0xFFFF) + chunk
        sock.sendto(pkt, peer)
        ack, _ = sock.recvfrom(512)
        op, ablk = struct.unpack("!HH", ack[:4])
        if op != 4 or ablk != (seq & 0xFFFF):
            raise RuntimeError(f"Unexpected TFTP ACK {seq}: op={op} blk={ablk}")
        off += len(chunk)
        seq += 1
        if len(chunk) < 512:
            break
    sock.close()
    return off


def main() -> int:
    ap = argparse.ArgumentParser(description="NimbusPrime Ethernet disk/BIOS uploader & SIO-B bridge")
    ap.add_argument("--host", default="192.0.2.186", help="NimbusPrime IPv4 address")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_put = sub.add_parser("put", help="Upload floppy/SASI/BIOS image via TFTP")
    p_put.add_argument("target", choices=["drvA.img", "drvB.img", "sasi.img", "bios.rom"])
    p_put.add_argument("file", help="Local image file path")

    p_sio = sub.add_parser("siob", help="Send a string over Z80-SIO Ch B UDP bridge (port 6186)")
    p_sio.add_argument("text", help="Payload string to send")

    args = ap.parse_args()
    if args.cmd == "put":
        blob = open(args.file, "rb").read()
        sent = tftp_put(args.host, args.target, blob)
        print(f"Uploaded {sent} bytes to {args.host}:{args.target}")
    elif args.cmd == "siob":
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.settimeout(2.0)
        s.sendto(args.text.encode("utf-8"), (args.host, 6186))
        resp, _ = s.recvfrom(512)
        print(f"SIO-B RX: {resp!r}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
