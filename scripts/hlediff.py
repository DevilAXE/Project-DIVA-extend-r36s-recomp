#!/usr/bin/env python3
"""Compara la secuencia de llamadas HLE de un hilo entre el port y PPSSPP.

Uso:
    python scripts/hlediff.py <run.txt del port> <ppsspplog.txt> [--thread user_main] [--context 6]

run.txt sale de PSPRECOMP_TRACE_HLE_MS (líneas "[hle] hilo función(args) = ret").
ppsspplog.txt sale de PPSSPP con --log y -d. Se comparan solo los nombres de función,
quitando las llamadas que el port no traza (ver hle.c) y las que PPSSPP no registra.
"""
import argparse
import difflib
import re

QUIET = {
    "sceKernelCpuSuspendIntr", "sceKernelCpuResumeIntr", "sceKernelGetSystemTimeWide",
    "sceKernelGetSystemTimeLow", "sceKernelLockLwMutex", "sceKernelUnlockLwMutex",
    "sceKernelLockLwMutexCB", "sceKernelDcacheWritebackAll", "sceKernelDcacheWritebackInvalidateAll",
    "sceKernelDcacheWritebackRange", "sceKernelDcacheWritebackInvalidateRange", "sceRtcGetAccumulativeTime",
}


def port_calls(path, thread):
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"\[hle\] (?:[\d.]+ )?(.{20}) (\w+)\((.*)\) = (\w+)", line)  # con o sin marca de tiempo
        if m and m.group(1).strip() == thread and m.group(2) not in QUIET:
            out.append((m.group(2), f"{m.group(2)}({m.group(3)}) = {m.group(4)}"))
    return out


def ppsspp_calls(path, thread):
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"\d\d:\d\d:\d\d\d (.{12}) [DIWNE]\[\w+\]: \S+ (?:[\w-]+=)?(sce\w+|_sce\w+)\((.*?)\)", line)
        if not m or not thread.startswith(m.group(1).strip()):
            continue
        name = m.group(2)
        if name in QUIET or "Context switch" in line:
            continue
        out.append((name, line.strip()[:160]))
    return out


LOCKS = {"sceKernelWaitSemaCB", "sceKernelSignalSema", "sceKernelWaitSema"}


def collapse(calls):
    """Junta cada racha de esperas y señales de semáforo en una sola entrada:
    son cerrojos del motor, se repiten miles de veces y no dicen nada al comparar."""
    out = []
    for name, text in calls:
        if name in LOCKS and out and out[-1][0] == "(cerrojos)":
            continue
        out.append(("(cerrojos)", "(cerrojos)") if name in LOCKS else (name, text))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("ppsspp")
    ap.add_argument("--thread", default="user_main")
    ap.add_argument("--context", type=int, default=6)
    a = ap.parse_args()
    p = collapse(port_calls(a.port, a.thread))
    q = collapse(ppsspp_calls(a.ppsspp, a.thread))
    print(f"{a.thread}: port {len(p)} llamadas, PPSSPP {len(q)}")
    sm = difflib.SequenceMatcher(a=[x[0] for x in p], b=[x[0] for x in q], autojunk=False)
    shown = 0
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag == "equal":
            continue
        print(f"\n--- {tag} en port[{i1}:{i2}] / ppsspp[{j1}:{j2}]")
        for k in range(max(0, i1 - a.context), min(len(p), i2 + 2)):
            print(f"  port {k:5}: {p[k][1][:150]}")
        for k in range(max(0, j1 - 2), min(len(q), j2 + 2)):
            print(f"  ppsp {k:5}: {q[k][1][:150]}")
        shown += 1
        if shown >= 6:
            break


if __name__ == "__main__":
    main()
