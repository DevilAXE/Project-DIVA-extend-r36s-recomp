#!/usr/bin/env python3
"""Convierte capturas PPM (P6) del host a PNG, sin dependencias.

Uso: python scripts/ppm2png.py <archivo.ppm>... (escribe <archivo>.png al lado)
"""
import struct
import sys
import zlib


def ppm_to_png(path: str) -> str:
    data = open(path, "rb").read()
    parts = data.split(maxsplit=4)
    if parts[0] != b"P6":
        raise ValueError(f"{path}: no es P6")
    w, h, pixels = int(parts[1]), int(parts[2]), parts[4]
    raw = b"".join(b"\0" + pixels[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(tag: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))

    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    out = path[:-4] + ".png"
    open(out, "wb").write(png)
    return out


if __name__ == "__main__":
    for p in sys.argv[1:]:
        print(ppm_to_png(p))
