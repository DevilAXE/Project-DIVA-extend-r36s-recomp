"""Lee los volcados [peek] de DIVAEX_PEEK y muestra cómo cambian unos campos.

    python scripts/peekfields.py err.txt 08D21560 2E0 134 138 2A4 2A8

El primer argumento tras el archivo es la base del volcado; los demás, desplazamientos
hexadecimales de palabras de 32 bits. Imprime una fila por muestra (cada 5 s) solo
cuando algún campo cambia.
"""
import re
import sys

path, base = sys.argv[1], int(sys.argv[2], 16)
offs = [int(x, 16) for x in sys.argv[3:]]
pat = re.compile(r"\[peek\] ([0-9A-F]{8}):((?: [0-9A-F]{8})+)")
snaps, cur = [], None
for line in open(path, encoding="utf-8", errors="replace"):
    m = pat.match(line)
    if not m:
        continue
    addr = int(m.group(1), 16)
    if addr == base:
        cur = {}
        snaps.append(cur)
    if cur is None:
        continue
    for i, w in enumerate(m.group(2).split()):
        cur[addr + 4 * i] = int(w, 16)
last = None
for n, snap in enumerate(snaps):
    vals = tuple(snap.get(base + o) for o in offs)
    if vals != last:
        print(f"muestra {n:4d}: " + "  ".join(f"+{o:X}={v:08X}" if v is not None else f"+{o:X}=?" for o, v in zip(offs, vals)))
        last = vals
print(f"{len(snaps)} muestras")
