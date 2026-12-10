#!/usr/bin/env python3
"""Lector de contenedores CPK de CRIWARE (Python estándar, sin dependencias).

Uso:
    python scripts/cpk.py info    <archivo.cpk>
    python scripts/cpk.py list    <archivo.cpk> [--json]
    python scripts/cpk.py extract <archivo.cpk> <carpeta> [--filter GLOB]

Formato (big-endian salvo CRILAYLA):
    0x00 "CPK "  0x10 tabla @UTF de cabecera (puede ir cifrada con XOR)
    TocOffset:  "TOC "  + @UTF en +0x10, filas DirName/FileName/FileOffset/FileSize/ExtractSize/ID
    ItocOffset: "ITOC"  + @UTF en +0x10 (DataL/DataH con ID/FileSize/ExtractSize)
    Archivos comprimidos: "CRILAYLA" (LZ inverso, cabecera de 0x100 bytes sin comprimir).
"""

from __future__ import annotations

import argparse
import fnmatch
import json
import os
import struct
import sys
from dataclasses import dataclass

# Tipos de columna de @UTF: código -> (formato struct, tamaño)
_TYPES = {
    0x0: (">B", 1), 0x1: (">b", 1), 0x2: (">H", 2), 0x3: (">h", 2),
    0x4: (">I", 4), 0x5: (">i", 4), 0x6: (">Q", 8), 0x7: (">q", 8),
    0x8: (">f", 4), 0x9: (">d", 8),
    0xA: ("string", 4), 0xB: ("data", 8), 0xC: ("u128", 16),
}
_FLAG_NAME, _FLAG_DEFAULT, _FLAG_ROW = 0x10, 0x20, 0x40


def _utf_decrypt(blob: bytes) -> bytes:
    """Quita el XOR de CRIWARE (m=0x655F, m*=0x4115 por byte)."""
    out = bytearray(blob)
    m = 0x655F
    for i in range(len(out)):
        out[i] ^= m & 0xFF
        m = (m * 0x4115) & 0xFFFFFFFF
    return bytes(out)


def _cstr(blob: bytes, off: int) -> str:
    end = blob.find(b"\0", off)
    raw = blob[off:end if end >= 0 else len(blob)]
    for enc in ("utf-8", "cp932"):
        try:
            return raw.decode(enc)
        except UnicodeDecodeError:
            pass
    return raw.decode("latin-1")


@dataclass
class Column:
    name: str
    type: int
    flags: int
    default: object = None


class UtfTable:
    """Tabla @UTF decodificada: ``name``, ``columns`` y ``rows`` (lista de dicts)."""

    def __init__(self, blob: bytes):
        if blob[:4] != b"@UTF":
            blob = _utf_decrypt(blob)
            if blob[:4] != b"@UTF":
                raise ValueError("no es una tabla @UTF")
        self.encrypted = False
        (size,) = struct.unpack_from(">I", blob, 4)
        blob = blob[: 8 + size]
        _ver, rows_off, str_off, data_off, name_off, ncols, row_w, nrows = struct.unpack_from(
            ">HHIIIHHI", blob, 8)
        self._blob, self._str, self._data = blob, 8 + str_off, 8 + data_off
        self.name = _cstr(blob, self._str + name_off)
        self.columns: list[Column] = []
        pos = 0x20
        for _ in range(ncols):
            flags = blob[pos]
            (noff,) = struct.unpack_from(">I", blob, pos + 1)
            pos += 5
            col = Column(_cstr(blob, self._str + noff), flags & 0x0F, flags & 0xF0)
            if col.flags & _FLAG_DEFAULT:
                col.default, size_ = self._value(pos, col.type)
                pos += size_
            self.columns.append(col)
        self.rows: list[dict] = []
        for r in range(nrows):
            pos = 8 + rows_off + r * row_w
            row = {}
            for col in self.columns:
                if col.flags & _FLAG_ROW:
                    row[col.name], size_ = self._value(pos, col.type)
                    pos += size_
                else:
                    row[col.name] = col.default
            self.rows.append(row)

    def _value(self, pos: int, ctype: int):
        fmt, size = _TYPES[ctype]
        if fmt == "string":
            (off,) = struct.unpack_from(">I", self._blob, pos)
            return _cstr(self._blob, self._str + off), size
        if fmt == "data":
            off, length = struct.unpack_from(">II", self._blob, pos)
            start = self._data + off
            return bytes(self._blob[start:start + length]), size
        if fmt == "u128":
            return int.from_bytes(self._blob[pos:pos + 16], "big"), size
        return struct.unpack_from(fmt, self._blob, pos)[0], size


def crilayla_decompress(src: bytes) -> bytes:
    """Descomprime un bloque CRILAYLA (algoritmo de vgmstream/CriPakTools)."""
    if src[:8] != b"CRILAYLA":
        raise ValueError("no es CRILAYLA")
    usize, hdr_off = struct.unpack_from("<II", src, 8)
    out = bytearray(usize + 0x100)
    out[:0x100] = src[hdr_off + 0x10: hdr_off + 0x110]
    inp = len(src) - 0x100 - 1
    out_end = 0x100 + usize - 1
    pool = bits_left = written = 0

    def bits(n: int) -> int:
        nonlocal pool, bits_left, inp
        val = got = 0
        while got < n:
            if bits_left == 0:
                pool, bits_left, inp = src[inp], 8, inp - 1
            take = min(bits_left, n - got)
            val = (val << take) | ((pool >> (bits_left - take)) & ((1 << take) - 1))
            bits_left -= take
            got += take
        return val

    while written < usize:
        if bits(1):
            ref = out_end - written + bits(13) + 3
            length = 3
            for width in (2, 3, 5, 8):
                level = bits(width)
                length += level
                if level != (1 << width) - 1:
                    break
            else:
                while True:
                    level = bits(8)
                    length += level
                    if level != 255:
                        break
            for _ in range(length):
                out[out_end - written] = out[ref]
                ref -= 1
                written += 1
        else:
            out[out_end - written] = bits(8)
            written += 1
    return bytes(out)


@dataclass
class Entry:
    path: str
    offset: int
    size: int
    extract_size: int
    id: int | None


class Cpk:
    def __init__(self, path: str):
        self.path = path
        self.f = open(path, "rb")
        if self.f.read(4) != b"CPK ":
            raise ValueError(f"{path}: no es un CPK")
        self.header = self._table(0x10)
        self.info = self.header.rows[0]
        self.entries: list[Entry] = []
        toc, itoc = self.info.get("TocOffset") or 0, self.info.get("ItocOffset") or 0
        content = self.info.get("ContentOffset") or 0
        if toc:
            base = min(toc, content) if content else toc
            for row in self._table(toc + 0x10, b"TOC ", toc).rows:
                name = row.get("FileName") or ""
                d = row.get("DirName") or ""
                self.entries.append(Entry(f"{d}/{name}" if d else name, base + row["FileOffset"],
                                          row["FileSize"], row.get("ExtractSize") or row["FileSize"],
                                          row.get("ID")))
        elif itoc:
            self._read_itoc(itoc, content)

    def _table(self, off: int, magic: bytes | None = None, magic_off: int = 0) -> UtfTable:
        if magic:
            self.f.seek(magic_off)
            if self.f.read(4) != magic:
                raise ValueError(f"falta {magic!r} en 0x{magic_off:X}")
        self.f.seek(off)
        head = self.f.read(8)
        dec = head if head[:4] == b"@UTF" else _utf_decrypt(head)
        (size,) = struct.unpack_from(">I", dec, 4)
        self.f.seek(off)
        return UtfTable(self.f.read(8 + size))

    def _read_itoc(self, itoc: int, content: int) -> None:
        row = self._table(itoc + 0x10, b"ITOC", itoc).rows[0]
        files = {}
        for key in ("DataL", "DataH"):
            if row.get(key):
                for r in UtfTable(row[key]).rows:
                    files[r["ID"]] = r
        align = self.info.get("Align") or 1
        off = content
        for fid in sorted(files):
            r = files[fid]
            self.entries.append(Entry(f"{fid:05d}.bin", off, r["FileSize"],
                                      r.get("ExtractSize") or r["FileSize"], fid))
            off += r["FileSize"]
            off = (off + align - 1) // align * align

    def read(self, e: Entry) -> bytes:
        self.f.seek(e.offset)
        data = self.f.read(e.size)
        return crilayla_decompress(data) if data[:8] == b"CRILAYLA" else data

    def close(self):
        self.f.close()


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="cpk.py", description="Lector de CPK de CRIWARE")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("info"); p.add_argument("cpk")
    p = sub.add_parser("list"); p.add_argument("cpk"); p.add_argument("--json", action="store_true")
    p = sub.add_parser("extract"); p.add_argument("cpk"); p.add_argument("out")
    p.add_argument("--filter", default=None)
    a = ap.parse_args(argv)
    cpk = Cpk(a.cpk)
    try:
        if a.cmd == "info":
            for k, v in cpk.info.items():
                print(f"{k:24} {('<%d bytes>' % len(v)) if isinstance(v, bytes) else v}")
            print(f"{'(entradas)':24} {len(cpk.entries)}")
        elif a.cmd == "list":
            rows = [e.__dict__ for e in cpk.entries]
            if a.json:
                json.dump(rows, sys.stdout, ensure_ascii=False, indent=1)
            else:
                for e in cpk.entries:
                    z = "*" if e.extract_size > e.size else " "
                    print(f"{e.offset:#012x} {e.size:>10} {e.extract_size:>10}{z} {e.path}")
                print(f"{len(cpk.entries)} entradas (* = comprimido CRILAYLA)")
        else:
            n = 0
            for e in cpk.entries:
                if a.filter and not fnmatch.fnmatch(e.path, a.filter):
                    continue
                dst = os.path.join(a.out, *e.path.split("/"))
                os.makedirs(os.path.dirname(dst) or ".", exist_ok=True)
                with open(dst, "wb") as fh:
                    fh.write(cpk.read(e))
                n += 1
            print(f"{n} archivos extraídos en {a.out}")
    finally:
        cpk.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
