#!/usr/bin/env python3
"""Reubica un PRX de PSP descifrado a una dirección fija y lo deja listo para psprecomp.

psprecomp carga un solo PT_LOAD en su dirección tal cual y no aplica
reubicaciones. Eso basta para un EBOOT de dirección fija (el primer DIVA), pero
no para un PRX reubicable como el de extend (NPJH50465): tiene dos segmentos y
~189 000 reubicaciones, unas 8 000 relativas al segmento de datos. Sin
aplicarlas, el código lee variables en direcciones de .text, y el análisis toma
esas direcciones por punteros a funciones.

Este script:
  1. aplica las reubicaciones de tipo A (SHT 0x700000A0: R_MIPS_32, 26, HI16 y
     LO16) con la base pedida, igual que el cargador de módulos (PPSSPP);
  2. escribe un ELF con UN solo PT_LOAD contiguo: el segmento 1 queda a su
     distancia real del segmento 0, así que offset de archivo y dirección
     coinciden en todo el módulo;
  3. conserva las reubicaciones (con r_offset ya absoluto) para que psprecomp
     siga sacando de ellas las semillas de punteros a funciones.

Uso:
    python scripts/prxreloc.py <entrada.elf> <salida.elf> [--base 0x08804000]
"""
from __future__ import annotations

import argparse
import struct
import sys

R_MIPS_NONE, R_MIPS_32, R_MIPS_26, R_MIPS_HI16, R_MIPS_LO16 = 0, 2, 4, 5, 6
SHT_PRXRELOC = 0x700000A0
IMAGE_OFFSET = 0x100


def relocate(data: bytes, base: int):
    e_type, = struct.unpack_from("<H", data, 16)
    entry, phoff, shoff = struct.unpack_from("<III", data, 24)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from("<HHHHH", data, 42)
    phdrs = [list(struct.unpack_from("<8I", data, phoff + i * phentsize)) for i in range(phnum)]
    loads = [p for p in phdrs if p[0] == 1]
    if not loads:
        raise ValueError("sin segmentos PT_LOAD")

    # Imagen en memoria (relativa a la dirección 0 del módulo), con BSS a cero.
    mem_end = max(p[2] + max(p[4], p[5]) for p in loads)
    image = bytearray(mem_end)
    for p in loads:
        image[p[2]:p[2] + p[4]] = data[p[1]:p[1] + p[4]]
    file_end = max(p[2] + p[4] for p in loads)
    seg_vaddr = [p[2] for p in loads]          # índice de segmento -> dirección relativa

    rels = []
    for i in range(shnum):
        sh = struct.unpack_from("<10I", data, shoff + i * shentsize)
        if sh[1] == SHT_PRXRELOC:
            rels += [struct.unpack_from("<II", data, sh[4] + r) for r in range(0, sh[5], 8)]

    orig = bytes(image)
    rd = lambda a: struct.unpack_from("<I", image, a)[0]
    wr = lambda a, v: struct.pack_into("<I", image, a, v & 0xFFFFFFFF)
    stats = {}
    out_rels = []
    for idx, (r_offset, r_info) in enumerate(rels):
        typ = r_info & 0xFF
        ofs_base, addr_base = (r_info >> 8) & 0xFF, (r_info >> 16) & 0xFF
        at = seg_vaddr[ofs_base] + r_offset
        reloc_to = base + seg_vaddr[addr_base]
        op = rd(at)
        if typ == R_MIPS_32:
            op += reloc_to
        elif typ == R_MIPS_26:
            op = (op & 0xFC000000) | (((op & 0x03FFFFFF) + (reloc_to >> 2)) & 0x03FFFFFF)
        elif typ == R_MIPS_HI16:
            # El valor completo es (hi << 16) + (int16)lo, con el LO16 original
            # de la siguiente reubicación LO16, como hace el cargador.
            lo = 0
            for t in range(idx + 1, len(rels)):
                if rels[t][1] & 0xFF == R_MIPS_LO16:
                    lo_at = seg_vaddr[(rels[t][1] >> 8) & 0xFF] + rels[t][0]
                    lo = struct.unpack_from("<h", orig, lo_at)[0]
                    break
            full = ((op & 0xFFFF) << 16) + lo + reloc_to
            op = (op & 0xFFFF0000) | (((full + 0x8000) >> 16) & 0xFFFF)
        elif typ == R_MIPS_LO16:
            op = (op & 0xFFFF0000) | ((op + reloc_to) & 0xFFFF)
        elif typ != R_MIPS_NONE:
            raise ValueError(f"tipo de reubicación no soportado: {typ} en 0x{at:X}")
        wr(at, op)
        stats[typ] = stats.get(typ, 0) + 1
        out_rels.append((base + at, typ))

    return {
        "e_type": e_type, "entry": base + entry, "image": bytes(image[:file_end]),
        "memsz": mem_end, "modinfo": phdrs[0][3] & 0x7FFFFFFF, "seg0_off": loads[0][1],
        "rels": out_rels, "stats": stats,
    }


def write_elf(r: dict, base: int, path: str) -> None:
    image = r["image"]
    rel_off = IMAGE_OFFSET + len(image)
    rel_off = (rel_off + 3) & ~3
    rel_blob = b"".join(struct.pack("<II", a, t) for a, t in r["rels"])
    sh_off = (rel_off + len(rel_blob) + 3) & ~3
    # Secciones: [0] nula, [1] .shstrtab vacía, [2] reubicaciones.
    shstr = b"\0"
    shstr_off = sh_off + 3 * 40
    modinfo_file = IMAGE_OFFSET + (r["modinfo"] - r["seg0_off"])

    hdr = bytearray(52)
    hdr[0:16] = b"\x7fELF\x01\x01\x01" + bytes(9)
    struct.pack_into("<HHIIIIIHHHHHH", hdr, 16, r["e_type"], 8, 1, r["entry"], 52, sh_off,
                     0x10A23001, 52, 32, 1, 40, 3, 1)
    ph = struct.pack("<8I", 1, IMAGE_OFFSET, base, modinfo_file, len(image), r["memsz"], 7, 0x40)
    sh = bytearray()
    sh += bytes(40)
    sh += struct.pack("<10I", 0, 3, 0, 0, shstr_off, len(shstr), 0, 0, 1, 0)
    sh += struct.pack("<10I", 0, SHT_PRXRELOC, 0, 0, rel_off, len(rel_blob), 0, 0, 4, 8)

    out = bytearray(hdr + ph)
    out += bytes(IMAGE_OFFSET - len(out))
    out += image
    out += bytes(rel_off - len(out))
    out += rel_blob
    out += bytes(sh_off - len(out))
    out += sh + shstr
    with open(path, "wb") as fh:
        fh.write(out)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("entrada")
    ap.add_argument("salida")
    ap.add_argument("--base", type=lambda s: int(s, 0), default=0x08804000)
    a = ap.parse_args(argv)
    data = open(a.entrada, "rb").read()
    r = relocate(data, a.base)
    write_elf(r, a.base, a.salida)
    gp = struct.unpack_from("<I", r["image"], r["modinfo"] - r["seg0_off"] + 32)[0]
    print(f"base 0x{a.base:08X}  entry 0x{r['entry']:08X}  gp 0x{gp:08X}  "
          f"imagen {len(r['image'])} bytes (memoria {r['memsz']})")
    print("reubicaciones aplicadas: " + ", ".join(f"tipo {k}: {v}" for k, v in sorted(r["stats"].items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
