#!/usr/bin/env python3
"""Arregla los enlaces simbólicos absolutos de un sysroot extraído de un contenedor.

`podman export` conserva los enlaces como rutas absolutas del contenedor
(p. ej. libpthread.so -> /lib/aarch64-linux-gnu/libpthread.so.0). Fuera de ese
contenedor esas rutas apuntan al anfitrión, así que el enlazador no encuentra la
biblioteca compartida y usa la estática. Este script los reescribe relativos
dentro del propio sysroot.

    python scripts/fix-sysroot-links.py <raíz del sysroot>
"""
from __future__ import annotations

import os
import sys

root = sys.argv[1] if len(sys.argv) > 1 else "."


def inside(absolute: str) -> str:
    """Ruta del destino dentro del sysroot, siguiendo los enlaces /lib -> usr/lib."""
    if absolute.startswith("/lib/"):
        return "usr" + absolute
    if absolute.startswith("/usr/"):
        return absolute.lstrip("/")
    return ""


fixed = skipped = 0
for dirpath, dirnames, filenames in os.walk(root):
    for name in dirnames + filenames:
        path = os.path.join(dirpath, name)
        if not os.path.islink(path):
            continue
        target = os.readlink(path)
        if not target.startswith("/"):
            continue
        rel_inside = inside(target)
        if not rel_inside:
            skipped += 1
            continue
        new_target = os.path.relpath(os.path.join(root, rel_inside), os.path.dirname(path))
        if not os.path.exists(os.path.join(os.path.dirname(path), new_target)):
            # El destino no está en el sysroot (p. ej. un enlace a /etc de fuera): se deja.
            skipped += 1
            continue
        os.unlink(path)
        os.symlink(new_target, path)
        fixed += 1

print(f"enlaces reescritos: {fixed}, sin tocar: {skipped}")
