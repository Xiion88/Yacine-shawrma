#!/usr/bin/env python3
"""Regenerate caisse.ico with classic BMP/DIB entries (Windows XP compatible).

PNG-compressed ICO entries are Vista+ only; on XP the NSIS header and
shortcuts fall back to a red-X error icon (seen on kindmops' iDiPOS,
V2.3.4 photo). Pillow's ICO writer always emits PNG, so build the ICO
manually: 32bpp BGRA XOR bitmap + 1bpp AND mask per size.
"""
import struct
import sys
from pathlib import Path

from PIL import Image

SIZES = [16, 24, 32, 48]
ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "assets" / "images" / "caisse-icon.png"
TARGETS = [ROOT / "packaging" / "caisse.ico", ROOT / "src" / "caisse.ico"]


def dib_entry(img: Image.Image, size: int) -> bytes:
    im = img.resize((size, size), Image.LANCZOS).convert("RGBA")
    px = im.load()
    xor = bytearray()
    for y in range(size - 1, -1, -1):  # bottom-up
        for x in range(size):
            r, g, b, a = px[x, y]
            xor += bytes((b, g, r, a))
    row_bytes = ((size + 31) // 32) * 4  # AND rows padded to 32 bits
    and_mask = bytearray()
    for y in range(size - 1, -1, -1):
        row = bytearray(row_bytes)
        for x in range(size):
            if px[x, y][3] < 128:
                row[x // 8] |= 0x80 >> (x % 8)
        and_mask += row
    header = struct.pack(
        "<IiiHHIIiiII",
        40,            # biSize
        size,          # biWidth
        size * 2,      # biHeight (XOR + AND)
        1,             # biPlanes
        32,            # biBitCount
        0,             # biCompression = BI_RGB
        len(xor) + len(and_mask),
        0, 0, 0, 0,
    )
    return header + bytes(xor) + bytes(and_mask)


def main() -> int:
    img = Image.open(SRC).convert("RGBA")
    entries = [(s, dib_entry(img, s)) for s in SIZES]
    header = struct.pack("<HHH", 0, 1, len(entries))
    offset = len(header) + 16 * len(entries)
    directory = bytearray()
    body = bytearray()
    for size, data in entries:
        directory += struct.pack(
            "<BBBBHHII", size, size, 0, 0, 1, 32, len(data), offset
        )
        body += data
        offset += len(data)
    ico = header + bytes(directory) + bytes(body)
    assert b"\x89PNG" not in ico, "PNG data leaked into ICO"
    for target in TARGETS:
        target.write_bytes(ico)
        print(f"wrote {target} ({len(ico)} bytes, DIB sizes {SIZES})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
