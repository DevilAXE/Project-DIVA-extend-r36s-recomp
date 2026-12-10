"""Cabecera de un parche xdelta3 (VCDIFF, RFC 3284): a qué archivo se aplica, qué produce
y cuántas ventanas tiene. No aplica nada.

    python scripts/xdeltainfo.py <parche.xdelta>...
"""
import os
import sys


def varint(b, i):
    v = 0
    while True:
        c = b[i]
        i += 1
        v = (v << 7) | (c & 0x7F)
        if not c & 0x80:
            return v, i


for path in sys.argv[1:]:
    b = open(path, "rb").read()
    print(f"== {os.path.basename(path)} ({len(b)} bytes)")
    if b[:3] != b"\xd6\xc3\xc4":
        print("   no es VCDIFF")
        continue
    ind, i = b[4], 5
    if ind & 0x01:      # VCD_DECOMPRESS: id del compresor secundario
        print(f"   compresor secundario {b[i]}")
        i += 1
    if ind & 0x02:      # VCD_CODETABLE
        n, i = varint(b, i)
        i += n
    if ind & 0x04:      # VCD_APPHEADER: xdelta3 pone "destino//origen/"
        n, i = varint(b, i)
        print(f"   cabecera de la aplicación: {b[i:i + n].decode('utf-8', 'replace')!r}")
        i += n
    # Ventanas: tamaño del origen que usa cada una y del destino que produce.
    windows, target, src_max = 0, 0, 0
    while i < len(b):
        win = b[i]; i += 1
        if win & 0x03:   # VCD_SOURCE o VCD_TARGET
            seg_len, i = varint(b, i)
            seg_pos, i = varint(b, i)
            src_max = max(src_max, seg_pos + seg_len)
        delta_len, i = varint(b, i)
        start = i
        tgt_len, i = varint(b, i)
        target += tgt_len
        windows += 1
        i = start + delta_len
    print(f"   {windows} ventanas, destino de {target} bytes, origen leído hasta el byte {src_max}")
