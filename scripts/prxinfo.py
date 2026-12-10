#!/usr/bin/env python3
"""Inspecciona un PRX descifrado de PSP: secciones, module_info, exports e imports (NIDs).

Uso:
    python scripts/prxinfo.py <eboot.elf> [--imports] [--json salida.json]
"""
from __future__ import annotations

import argparse
import json
import struct
import sys


def cstr(b: bytes, off: int) -> str:
    end = b.find(b"\0", off)
    return b[off:end].decode("ascii", "replace")


class Prx:
    def __init__(self, path: str):
        self.b = open(path, "rb").read()
        b = self.b
        if b[:4] != b"\x7fELF":
            raise ValueError("no es un ELF")
        (self.e_type, _m, _v, self.entry, self.phoff, self.shoff, _f, _eh, self.phentsize,
         self.phnum, self.shentsize, self.shnum, self.shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", b, 16)
        self.phdrs = [struct.unpack_from("<8I", b, self.phoff + i * self.phentsize) for i in range(self.phnum)]
        self.sections = []
        if self.shoff and self.shnum:
            raw = [struct.unpack_from("<10I", b, self.shoff + i * self.shentsize) for i in range(self.shnum)]
            strtab = raw[self.shstrndx][4] if self.shstrndx < len(raw) else 0
            for s in raw:
                self.sections.append({"name": cstr(b, strtab + s[0]) if strtab else "", "type": s[1],
                                      "addr": s[3], "offset": s[4], "size": s[5]})
        # En un PRX, p_paddr del primer segmento apunta (como offset) al module_info.
        self.seg0_off = self.phdrs[0][1]
        self.seg0_vaddr = self.phdrs[0][2]
        mi = self.phdrs[0][3] & 0x7FFFFFFF if self.e_type == 0xFFA0 else None
        sec = self.section(".rodata.sceModuleInfo")
        if sec:
            mi = sec["offset"]
        self.modinfo_off = mi
        (self.mod_attr, self.mod_ver) = struct.unpack_from("<HH", b, mi)
        self.mod_name = cstr(b, mi + 4)
        (self.gp, self.ent_top, self.ent_end, self.stub_top, self.stub_end) = struct.unpack_from("<5I", b, mi + 32)

    def section(self, name: str):
        return next((s for s in self.sections if s["name"] == name), None)

    def v2o(self, vaddr: int) -> int:
        """Dirección virtual (base 0) -> offset en el archivo."""
        for p in self.phdrs:
            _t, off, va, _pa, filesz, _ms, _fl, _al = p
            if va <= vaddr < va + filesz:
                return off + vaddr - va
        raise ValueError(f"dirección 0x{vaddr:X} fuera de los segmentos")

    def imports(self):
        out, pos = [], self.stub_top
        while pos < self.stub_end:
            o = self.v2o(pos)
            name_p, ver, flags, ent_size, var_cnt, func_cnt, nids_p, funcs_p = struct.unpack_from("<IHHBBHII", self.b, o)
            size = ent_size * 4 or 20
            lib = cstr(self.b, self.v2o(name_p)) if name_p else "?"
            nids = [struct.unpack_from("<I", self.b, self.v2o(nids_p) + 4 * i)[0] for i in range(func_cnt)]
            stubs = [funcs_p + 8 * i for i in range(func_cnt)]
            out.append({"library": lib, "version": ver, "flags": flags, "functions": func_cnt,
                        "variables": var_cnt, "nids": [f"0x{n:08X}" for n in nids],
                        "stubs": [f"0x{s:08X}" for s in stubs]})
            pos += size
        return out

    def exports(self):
        out, pos = [], self.ent_top
        while pos < self.ent_end:
            o = self.v2o(pos)
            name_p, ver, attr, ent_len, var_cnt, func_cnt = struct.unpack_from("<IHHBBH", self.b, o)
            out.append({"library": cstr(self.b, self.v2o(name_p)) if name_p else "(sistema)",
                        "functions": func_cnt, "variables": var_cnt})
            pos += max(ent_len, 4) * 4
        return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("--imports", action="store_true", help="lista cada NID")
    ap.add_argument("--json")
    a = ap.parse_args(argv)
    p = Prx(a.elf)
    print(f"tipo 0x{p.e_type:04X}  entry 0x{p.entry:08X}  módulo {p.mod_name!r} v{p.mod_ver >> 8}.{p.mod_ver & 0xFF}  gp 0x{p.gp:08X}")
    for s in p.sections:
        if s["size"]:
            print(f"  {s['name']:28} addr 0x{s['addr']:08X} size {s['size']:>9}")
    imps = p.imports()
    print(f"\nexports: {[e['library'] for e in p.exports()]}")
    print(f"imports: {len(imps)} bibliotecas, {sum(i['functions'] for i in imps)} funciones")
    for i in imps:
        print(f"  {i['library']:28} {i['functions']:>4} funcs  {i['variables']} vars  flags 0x{i['flags']:04X}")
        if a.imports:
            for n, s in zip(i["nids"], i["stubs"]):
                print(f"      {n}  stub {s}")
    if a.json:
        with open(a.json, "w", encoding="utf-8") as fh:
            json.dump({"module": p.mod_name, "entry": p.entry, "sections": p.sections, "imports": imps}, fh, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
