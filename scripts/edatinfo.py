"""Lista las cabeceras de archivos .EDAT (DLC de PSP): firma, versión, licencia,
tipo e identificador de contenido. Solo lee las primeras 0x80 bytes; no descifra nada.

    python scripts/edatinfo.py <carpeta o archivos...>

Cabecera NPD (igual que en PPSSPP): +0 "NPD\\0", +4 versión, +8 licencia, +0xC tipo,
+0x10 content id (0x30 bytes, p. ej. "JP0001-ULJM05681_00-..."), +0x80 flags...
"""
import os
import struct
import sys


def files(args):
    for a in args:
        if os.path.isdir(a):
            for root, _, names in os.walk(a):
                for n in sorted(names):
                    if n.upper().endswith(".EDAT"):
                        yield os.path.join(root, n)
        else:
            yield a


for path in files(sys.argv[1:]):
    with open(path, "rb") as f:
        h = f.read(0x90)
    size = os.path.getsize(path)
    if h[:4] != b"NPD\0":
        print(f"{path}: {size} bytes, sin firma NPD ({h[:4]!r})")
        continue
    ver, lic, typ = struct.unpack(">III", h[4:16])
    cid = h[0x10:0x40].split(b"\0")[0].decode("ascii", "replace")
    flags = struct.unpack(">I", h[0x80:0x84])[0]
    print(f"{path}: {size} bytes, v{ver} licencia {lic} tipo {typ} flags {flags:08X} id {cid}")
