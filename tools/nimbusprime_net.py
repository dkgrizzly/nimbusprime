#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""NimbusPrime Host Ethernet Utility: TFTP/HTTP Disk & BIOS Uploader + Z80-SIO Ch B Bridge."""

import argparse
import socket
import struct
import sys


def tftp_put(
    host: str,
    remote_name: str,
    data: bytes,
    port: int = 69,
    timeout: float = 0.5,
    retries: int = 8,
) -> int:
    """Upload bytes via RFC 1350 TFTP with retransmit on timeout and stale-ACK filtering."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(timeout)
    try:
        wrq = struct.pack("!H", 2) + remote_name.encode("ascii") + b"\x00octet\x00"
        peer = None
        for _ in range(retries):
            sock.sendto(wrq, (host, port))
            try:
                while True:
                    ack, src = sock.recvfrom(512)
                    op, blk = struct.unpack("!HH", ack[:4])
                    if op == 4 and blk == 0:
                        peer = src
                        break
                    if op == 5:
                        raise RuntimeError(f"TFTP error on WRQ: blk={blk}")
            except TimeoutError:
                continue
            if peer is not None:
                break
        if peer is None:
            raise TimeoutError("TFTP timeout waiting for WRQ ACK0")

        seq = 1
        off = 0
        while True:
            chunk = data[off : off + 512]
            pkt = struct.pack("!HH", 3, seq & 0xFFFF) + chunk
            acked = False
            for _ in range(retries):
                sock.sendto(pkt, peer)
                try:
                    while True:
                        ack, _ = sock.recvfrom(512)
                        op, ablk = struct.unpack("!HH", ack[:4])
                        if op == 4 and ablk == (seq & 0xFFFF):
                            acked = True
                            break
                        if op == 5:
                            raise RuntimeError(f"TFTP error at block {seq}: code={ablk}")
                except TimeoutError:
                    continue
                if acked:
                    break
            if not acked:
                raise TimeoutError(f"TFTP timeout at block {seq} (off={off})")
            off += len(chunk)
            seq += 1
            if len(chunk) < 512:
                break
        return off
    finally:
        sock.close()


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
