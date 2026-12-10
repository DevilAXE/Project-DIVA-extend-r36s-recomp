"""Inventario de los textos del EBOOT: busca cadenas Shift-JIS terminadas en cero en la imagen
reubicada, mide el hueco que tiene cada una (sus bytes más el relleno de ceros que la sigue) y,
si se da el EBOOT de una traducción, marca las que esa traducción cambió.

    python scripts/textinv.py <eboot.reloc.elf> [traducido.reloc.elf] [--tsv salida.tsv]

Solo imprime estadísticas. Con --tsv escribe la tabla completa (dirección, hueco, texto): es
texto del juego, así que va a build/lang_src/, que no está en git.
"""
import struct
import sys

BASE = 0x08804000


def load(path):
    d = open(path, "rb").read()
    phoff, phnum = struct.unpack_from("<I", d, 28)[0], struct.unpack_from("<H", d, 44)[0]
    for i in range(phnum):
        t, off, va, pa, fs = struct.unpack_from("<IIIII", d, phoff + i * 32)
        if t == 1:
            return d[off:off + fs]
    raise SystemExit("sin PT_LOAD")


def sjis_text(b):
    """El texto si `b` es Shift-JIS legible con al menos un carácter de doble byte, o None."""
    try:
        s = b.decode("shift_jis")
    except UnicodeDecodeError:
        return None
    if any(ord(c) < 0x20 and c not in "\n\t" for c in s):
        return None
    if not any(ord(c) > 0x7F for c in s):
        return None
    return s


def strings(img, start):
    """(dirección, bytes, hueco, texto) de cada cadena desde `start`, alineadas a 1 byte."""
    out, i, n = [], start, len(img)
    while i < n:
        if img[i] == 0:
            i += 1
            continue
        j = img.find(b"\0", i)
        if j < 0:
            break
        while i < j and img[i] < 0x20:   # bytes de control de otro dato pegados delante (01 チュートリアル)
            i += 1
        s = sjis_text(img[i:j])
        k = j
        while k < n and img[k] == 0:
            k += 1
        if s is not None:
            out.append((BASE + i, j - i, k - i - 1, s))
        i = k
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    tsv = sys.argv[sys.argv.index("--tsv") + 1] if "--tsv" in sys.argv else None
    if tsv in args:
        args.remove(tsv)
    jp = load(args[0])
    tr = load(args[1]) if len(args) > 1 else None
    found = strings(jp, 0x08BE8DD0 - BASE)
    total = sum(n for _, n, _, _ in found)
    chars = sum(len(s) for *_, s in found)
    print(f"cadenas Shift-JIS desde 0x08BE8DD0: {len(found)}, {total} bytes, {chars} caracteres")
    for lim in (8, 16, 32, 64):
        print(f"  hueco < {lim:2d} bytes: {sum(1 for _, _, h, _ in found if h < lim)}")
    if tr is not None:
        changed = [f for f in found if tr[f[0] - BASE:f[0] - BASE + f[2]] != jp[f[0] - BASE:f[0] - BASE + f[2]]]
        print(f"cambiadas por la traducción: {len(changed)}")
        over = sum(1 for a, n, h, _ in changed if tr[a - BASE:a - BASE + h + 1].find(b"\0") < 0)
        print(f"  que ocupan todo su hueco: {over}")
    if tsv:
        with open(tsv, "w", encoding="utf-8") as f:
            for a, n, h, s in found:
                f.write(f"{a:08X}\t{h}\t{s.replace(chr(10), '\\n')}\n")
        print(f"tabla: {tsv}")


if __name__ == "__main__":
    main()
