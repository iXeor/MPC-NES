#!/usr/bin/env python3
"""Convert GNU Unifont's all-plane .hex.gz file into the dense BMP table.

Usage: python tools/make_unifont_bmp.py unifont_all-18.0.02.hex.gz out.bin
"""
import gzip
import sys


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    bmp = bytearray(0x10000 * 32)
    count = 0
    with gzip.open(sys.argv[1], "rt", encoding="utf-8") as f:
        for line in f:
            if ":" not in line:
                continue
            code, data = line.strip().split(":", 1)
            cp = int(code, 16)
            if cp > 0xFFFF:
                continue
            raw = bytes.fromhex(data)
            base = cp * 32
            if len(raw) == 32:
                bmp[base:base + 32] = raw
            elif len(raw) == 16:
                for row in range(16):
                    bmp[base + row * 2] = raw[row]
            else:
                raise ValueError(f"unexpected glyph length {len(raw)} at U+{cp:04X}")
            count += 1
    with open(sys.argv[2], "wb") as f:
        f.write(bmp)
    print(f"wrote {len(bmp)} bytes for {count} BMP glyphs to {sys.argv[2]}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
