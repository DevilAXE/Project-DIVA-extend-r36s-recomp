"""Compara dos EBOOT (ELF de PSP con la misma estructura) y agrupa las diferencias en
tramos, separando código y datos. Sirve para ver qué cambió un parche de traducción.

    python scripts/ebootdiff.py <original.elf> <parcheado.elf> <fin_del_codigo_hex>

El fin del código es una dirección relativa al módulo (p. ej. la última función conocida).
"""
import struct
import sys


def load(path):
    d = open(path, "rb").read()
    phoff, phnum = struct.unpack_from("<I", d, 28)[0], struct.unpack_from("<H", d, 44)[0]
    for i in range(phnum):
        t, off, va, pa, fs = struct.unpack_from("<IIIII", d, phoff + i * 32)
        if t == 1:
            return d[off:off + fs]
    raise SystemExit("sin PT_LOAD")


a, b = load(sys.argv[1]), load(sys.argv[2])
code_end = int(sys.argv[3], 16)
n = min(len(a), len(b))
spans, i = [], 0
while i < n:
    if a[i] == b[i]:
        i += 1
        continue
    j = i
    while j < n and (a[j] != b[j] or (j + 16 < n and a[j:j + 16] != b[j:j + 16])):
        j += 1
    spans.append((i, j))
    i = j
code = [s for s in spans if s[0] < code_end]
data = [s for s in spans if s[0] >= code_end]
print(f"tamaño {len(a)} / {len(b)}; tramos distintos: {len(spans)} "
      f"({len(code)} en código, {len(data)} en datos)")
print(f"bytes distintos en código: {sum(e - s for s, e in code)}, en datos: {sum(e - s for s, e in data)}")
for s, e in code[:40]:
    words = []
    for k in range(s & ~3, min(e, s + 32), 4):
        words.append(f"{struct.unpack_from('<I', a, k)[0]:08X}->{struct.unpack_from('<I', b, k)[0]:08X}")
    print(f"  código 0x{0x08804000 + s:08X} +{e - s}: {' '.join(words)}")
for s, e in data[:12]:
    print(f"  datos  0x{0x08804000 + s:08X} +{e - s}: {b[s:min(e, s + 48)]!r}")
