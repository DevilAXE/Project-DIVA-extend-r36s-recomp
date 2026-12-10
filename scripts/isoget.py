"""Saca archivos sueltos de una ISO (ISO9660) sin extraerla entera, o los lista con su MD5.

    python scripts/isoget.py <iso> <carpeta destino> PSP_GAME/USRDIR/media/afs/Diva2ExData.cpk ...
    python scripts/isoget.py <iso> --list
    python scripts/isoget.py <iso> --extract <carpeta destino>
"""
import hashlib
import os
import struct
import sys

iso_path, out_dir, wanted = sys.argv[1], sys.argv[2], sys.argv[3:]
f = open(iso_path, "rb")


def walk(lba, size, prefix):
    """Cada archivo de la ISO: (ruta, lba, tamaño)."""
    d = read(lba, size)
    pos = 0
    while pos < size:
        n = d[pos]
        if not n:
            pos = (pos // 2048 + 1) * 2048
            continue
        elba, esize = struct.unpack_from("<I", d, pos + 2)[0], struct.unpack_from("<I", d, pos + 10)[0]
        flags, nlen = d[pos + 25], d[pos + 32]
        name = d[pos + 33:pos + 33 + nlen].split(b";")[0].decode("ascii", "replace")
        if name not in ("\x00", "\x01"):
            if flags & 2:
                yield from walk(elba, esize, prefix + name + "/")
            else:
                yield prefix + name, elba, esize
        pos += n


def read(lba, size):
    f.seek(lba * 2048)
    return f.read(size)


def find(lba, size, parts):
    d = read(lba, size)
    pos = 0
    while pos < size:
        n = d[pos]
        if not n:
            pos = (pos // 2048 + 1) * 2048
            continue
        elba, esize = struct.unpack_from("<I", d, pos + 2)[0], struct.unpack_from("<I", d, pos + 10)[0]
        flags, nlen = d[pos + 25], d[pos + 32]
        name = d[pos + 33:pos + 33 + nlen].split(b";")[0].decode("ascii", "replace")
        if name.upper() == parts[0].upper():
            if len(parts) == 1:
                return elba, esize
            if flags & 2:
                return find(elba, esize, parts[1:])
        pos += n
    raise SystemExit(f"no está: {'/'.join(parts)}")


pvd = read(16, 2048)
assert pvd[1:6] == b"CD001", "no es una ISO9660"
root_lba, root_size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
if out_dir == "--list":
    for path, lba, size in walk(root_lba, root_size, ""):
        h = hashlib.md5()
        f.seek(lba * 2048)
        left = size
        while left:
            chunk = f.read(min(left, 1 << 22))
            h.update(chunk)
            left -= len(chunk)
        print(f"{h.hexdigest()} {size:11d} {path}")
    sys.exit(0)
if out_dir == "--extract":
    if len(wanted) != 1:
        raise SystemExit("uso: python scripts/isoget.py <iso> --extract <carpeta destino>")
    dest_root = wanted[0]
    n = total = 0
    for path, lba, size in walk(root_lba, root_size, ""):
        dst = os.path.join(dest_root, *path.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        f.seek(lba * 2048)
        with open(dst, "wb") as o:
            left = size
            while left:
                chunk = f.read(min(left, 1 << 22))
                if not chunk:
                    break
                o.write(chunk)
                left -= len(chunk)
        n += 1
        total += size
        if n % 16 == 0:
            print(f"  {n} archivos, {total / (1 << 20):.1f} MiB", flush=True)
    print(f"{n} archivos, {total / (1 << 20):.1f} MiB extraídos en {dest_root}")
    sys.exit(0)
for w in wanted:
    lba, size = find(root_lba, root_size, w.split("/"))
    dst = os.path.join(out_dir, *w.split("/"))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    f.seek(lba * 2048)
    with open(dst, "wb") as o:
        left = size
        while left:
            chunk = f.read(min(left, 1 << 22))
            o.write(chunk)
            left -= len(chunk)
    print(f"{w}: {size} bytes")
