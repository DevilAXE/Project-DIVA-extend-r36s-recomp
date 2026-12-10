#!/usr/bin/env python3
"""Compara los imports (NIDs) del EBOOT con los que ya registra el runtime de psprecomp.

Uso:
    python scripts/nidcov.py <eboot.elf> [--hle refs/Rhalekey_psprecomp-diva/src]
                             [--niddb refs/pspdev_psp-ghidra-scripts/ppsspp_niddb_combined.xml]
                             [--md docs/imports.md]
"""
from __future__ import annotations

import argparse
import os
import re
import sys
import xml.etree.ElementTree as ET

sys.path.insert(0, os.path.dirname(__file__))
from prxinfo import Prx  # noqa: E402

REG = re.compile(r'psp_hle_register\(\s*(0x[0-9A-Fa-f]{8})\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"')


def implemented(root: str) -> dict[int, str]:
    out = {}
    for dp, _dn, fns in os.walk(root):
        for fn in fns:
            if fn.endswith((".c", ".h", ".cpp")):
                text = open(os.path.join(dp, fn), encoding="utf-8", errors="replace").read()
                for nid, _lib, name in REG.findall(text):
                    out[int(nid, 16)] = name
    return out


def niddb(path: str) -> dict[int, str]:
    names = {}
    if not os.path.exists(path):
        return names
    for el in ET.parse(path).iter():
        nid, name = el.findtext("NID"), el.findtext("NAME")
        if nid and name:
            try:
                names.setdefault(int(nid, 16), name)
            except ValueError:
                pass
    return names


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("--hle", default="refs/Rhalekey_psprecomp-diva/src")
    ap.add_argument("--niddb", default="refs/pspdev_psp-ghidra-scripts/ppsspp_niddb_combined.xml")
    ap.add_argument("--md")
    a = ap.parse_args(argv)
    impl, db = implemented(a.hle), niddb(a.niddb)
    libs = Prx(a.elf).imports()
    total = done = 0
    lines = ["# Imports del EBOOT (NPJH50465 v1.01) frente al HLE de psprecomp-diva", "",
             "Generado con `python scripts/nidcov.py`. ✅ = ya implementado en el runtime, ❌ = falta.", ""]
    summary = []
    for lib in libs:
        rows = []
        lib_done = 0
        for n in lib["nids"]:
            nid = int(n, 16)
            ok = nid in impl
            lib_done += ok
            rows.append(f"| `{n}` | {impl.get(nid) or db.get(nid) or '?'} | {'✅' if ok else '❌'} |")
        total += len(rows)
        done += lib_done
        summary.append(f"| {lib['library']} | {lib_done}/{len(rows)} |")
        lines += [f"## {lib['library']} ({lib_done}/{len(rows)})", "", "| NID | Nombre | Estado |", "|---|---|---|", *rows, ""]
    head = [f"**Cobertura total: {done}/{total} ({100 * done / max(total, 1):.0f}%)**", "",
            "| Biblioteca | Implementadas |", "|---|---|", *summary, ""]
    text = "\n".join(lines[:4] + head + lines[4:])
    if a.md:
        with open(a.md, "w", encoding="utf-8") as fh:
            fh.write(text + "\n")
    print("\n".join(head))
    return 0


if __name__ == "__main__":
    sys.exit(main())
