"""Junta en una línea de tiempo la traza HLE (hle_trace.txt), la de la GE
(ge_time.txt) y la de vblank del host (vbtrace.txt), que comparten reloj
(QueryPerformanceCounter, en ms).

    python scripts/timeline.py build/game [--threads user_main,boot] [--all] [-n 80]

Sin --all oculta llamadas de relleno (Signal, Peek, CheckCallback...).
"""
import argparse
import os

NOISE = ("SignalSema", "PeekBuffer", "UmdGetDriveStat", "CheckCallback", "GetSystemTime",
         "CpuSuspendIntr", "CpuResumeIntr", "LwMutex", "Dcache", "Accumulative", "GetThreadId")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--threads", default="user_main,boot")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("-n", type=int, default=80)
    a = ap.parse_args()
    threads = set(a.threads.split(","))

    ev = []
    with open(os.path.join(a.dir, "hle_trace.txt"), encoding="utf-8", errors="replace") as f:
        for line in f:
            p = line.split(None, 3)
            if len(p) < 4 or p[2] not in threads:
                continue
            if not a.all and any(n in p[3] for n in NOISE):
                continue
            ev.append((float(p[1]), "H " + p[2] + " " + p[3].rstrip()))
    if not ev:
        print("traza HLE vacía")
        return
    t0, t1 = ev[0][0], ev[-1][0]
    for name, tag in (("ge_time.txt", "GE"), ("vbtrace.txt", "##")):
        path = os.path.join(a.dir, name)
        if not os.path.exists(path):
            continue
        with open(path, encoding="utf-8") as f:
            for line in f:
                p = line.split(None, 1)
                t = float(p[0])
                if t0 <= t <= t1 and (a.all or "deliver" not in p[1]):
                    ev.append((t, tag + " " + p[1].rstrip()))
    ev.sort()
    prev = None
    for t, text in ev[: a.n]:
        d = "" if prev is None else "%+7.2f" % (t - prev)
        prev = t
        print("%7s  %s" % (d, text[:110]))


if __name__ == "__main__":
    main()
