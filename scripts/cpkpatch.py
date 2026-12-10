"""Prototipo (B3.3): copia un CPK y sustituye archivos añadiéndolos al final y corrigiendo su fila en
la tabla TOC (FileOffset, FileSize, ExtractSize). El ITOC no se toca.

    python scripts/cpkpatch.py <original.cpk> <salida.cpk> <nombre_en_cpk>=<archivo> [...]

La salida no puede ser el original ni un enlace duro suyo: se escribe un archivo nuevo.
"""
import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
from cpk import _TYPES, _FLAG_DEFAULT, _FLAG_ROW, UtfTable, _utf_decrypt, Cpk  # noqa: E402


def toc_fields(raw: bytes):
    """Para cada fila del TOC: nombre y la posición (dentro de la tabla) de sus campos de tamaño y lugar."""
    t = UtfTable(raw)
    blob = raw if raw[:4] == b"@UTF" else _utf_decrypt(raw)
    _ver, rows_off, _s, _d, _n, ncols, row_w, nrows = struct.unpack_from(">HHIIIHHI", blob, 8)
    out = []
    for r in range(nrows):
        pos, where = 8 + rows_off + r * row_w, {}
        for col in t.columns:
            if col.flags & _FLAG_ROW:
                where[col.name] = (pos, _TYPES[col.type][0])
                pos += _TYPES[col.type][1]
        d = t.rows[r].get("DirName") or ""
        name = t.rows[r].get("FileName") or ""
        out.append((f"{d}/{name}" if d else name, where))
    return out, raw[:4] != b"@UTF"


def main():
    src, dst, pairs = sys.argv[1], sys.argv[2], sys.argv[3:]
    if os.path.normcase(os.path.abspath(src)) == os.path.normcase(os.path.abspath(dst)):
        raise SystemExit("la salida es el original")
    if os.path.exists(dst):
        os.remove(dst)   # puede ser un enlace duro al original: se borra el enlace, no el original
    shutil.copyfile(src, dst)

    c = Cpk(src)
    toc_off, content = c.info["TocOffset"], c.info.get("ContentOffset") or 0
    base = min(toc_off, content) if content else toc_off
    align = c.info.get("Align") or 1
    c.f.seek(toc_off + 0x10)
    head = c.f.read(8)
    size = struct.unpack_from(">I", head if head[:4] == b"@UTF" else _utf_decrypt(head), 4)[0]
    c.f.seek(toc_off + 0x10)
    raw = c.f.read(8 + size)
    c.close()
    rows, encrypted = toc_fields(raw)
    table = bytearray(_utf_decrypt(raw) if encrypted else raw)

    with open(dst, "r+b") as f:
        for pair in pairs:
            name, path = pair.split("=", 1)
            data = open(path, "rb").read()
            hit = [w for n, w in rows if n == name]
            if len(hit) != 1:
                raise SystemExit(f"{name}: {len(hit)} filas en el TOC")
            w = hit[0]
            f.seek(0, 2)
            end = f.tell()
            off = (end + align - 1) // align * align
            f.write(b"\0" * (off - end) + data)
            for col, value in (("FileOffset", off - base), ("FileSize", len(data)), ("ExtractSize", len(data))):
                p, fmt = w[col]
                struct.pack_into(fmt, table, p, value)
            print(f"{name}: {len(data)} bytes en 0x{off:X}")
        pad = (f.seek(0, 2) + align - 1) // align * align - f.tell()
        f.write(b"\0" * pad)
        f.seek(toc_off + 0x10)
        f.write(_utf_decrypt(bytes(table)) if encrypted else bytes(table))
    print("TOC", "cifrado" if encrypted else "sin cifrar", "actualizado")


if __name__ == "__main__":
    main()
