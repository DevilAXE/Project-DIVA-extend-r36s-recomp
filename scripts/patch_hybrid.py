#!/usr/bin/env python3
"""Marca funciones del C generado para que intenten el JIT híbrido.

Uso: scripts/patch_hybrid.py 08994908 08B609A0 ...
El binario debe enlazar jit_host.c (psp_jit_try) y activarse en ejecución con
DIVAEX_JIT_FUNCS=<las mismas direcciones>. Solo se parchean los wrappers
psp_func_*, no los cuerpos, para que el resto del C recompilado no cambie.
"""
import glob
import re
import sys

addrs = [a.upper().replace("0X", "") for a in sys.argv[1:]]
if not addrs:
    sys.exit("uso: patch_hybrid.py <dirección hex> [...]")

for a in addrs:
    done = 0
    for p in glob.glob("build/generated/divaex_funcs_*.c"):
        s = open(p, encoding="utf-8", errors="ignore").read()
        old = "void psp_func_%s(void) { psp_body_%s(0x%su); }" % (a, a, a)
        new = ("void psp_func_%s(void) { if (psp_jit_try(0x%su)) return; "
               "psp_body_%s(0x%su); }" % (a, a, a, a))
        if old in s:
            open(p, "w", encoding="utf-8").write(s.replace(old, new, 1))
            print("parcheado %s en %s" % (a, p))
            done += 1
            break
    if not done:
        print("no encontrado psp_func_%s" % a)
