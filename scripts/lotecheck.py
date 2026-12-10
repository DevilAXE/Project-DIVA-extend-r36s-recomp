"""Comprueba un lote traducido (B3.4) antes de unirlo a lang/<código>.txt.

    python scripts/lotecheck.py build/lang_src/lotes/lote_00.tsv build/lang_src/lotes/lote_00.out.tsv

lote_NN.tsv:      id <TAB> bytes_max <TAB> japonés
lote_NN.out.tsv:  id <TAB> español <TAB> inglés     («=» en las dos columnas: se queda en japonés)

Para cada traducción mira que solo use letras que el juego puede mostrar (ASCII, las de
lang/letras.txt y unos símbolos japoneses), que quepa en su hueco y que conserve los %d/%s y los \\n.
"""
import re
import sys

LETRAS = set("áéíóúÁÉÍÓÚñÑüÜ¿¡")
SIMBOLOS = set("　、。・…～ー―‐「」『』【】（）［］〈〉《》“”‘’○●◎△▲▽▼□■◇◆☆★♪♭♯※→←↑↓⇒×÷±≠≦≧∞♂♀°′″℃￥＄％＃＆＊＠§")
FORMATO = re.compile(r"%[-+ 0#]*\d*(?:\.\d+)?[hl]*[dsuxXfcp%]")


def size(s):
    """Bytes en el juego: ASCII y letras nuevas 1, símbolos japoneses 2; None si hay una letra imposible."""
    n = 0
    s = s.replace("\\n", "\n")
    for c in s:
        if c == "\n" or 0x20 <= ord(c) < 0x7F or c in LETRAS:
            n += 1
        elif c in SIMBOLOS:
            n += 2
        else:
            return None, c
    return n, None


def main():
    src = {}
    for line in open(sys.argv[1], encoding="utf-8"):
        if line.startswith("#") or not line.strip():
            continue
        i, cap, jp = line.rstrip("\n").split("\t", 2)
        src[i] = (int(cap), jp)
    seen, bad = set(), 0
    for k, line in enumerate(open(sys.argv[2], encoding="utf-8"), 1):
        if line.startswith("#") or not line.strip():
            continue
        parts = line.rstrip("\n").split("\t")
        if len(parts) != 3 or parts[0] not in src:
            print(f"línea {k}: no es «id<TAB>español<TAB>inglés» con un id del lote")
            bad += 1
            continue
        i, es, en = parts
        seen.add(i)
        cap, jp = src[i]
        for lang, t in (("es", es), ("en", en)):
            if t == "=":
                continue
            n, c = size(t)
            if n is None:
                print(f"{i} [{lang}]: letra que el juego no tiene: {c!r} en {t!r}")
                bad += 1
            elif n > cap:
                print(f"{i} [{lang}]: {n} bytes, caben {cap}: {t!r}")
                bad += 1
            if FORMATO.findall(t) != FORMATO.findall(jp):
                print(f"{i} [{lang}]: los %… no coinciden con el original ({FORMATO.findall(jp)}): {t!r}")
                bad += 1
            if t.count("\\n") != jp.count("\\n"):
                print(f"{i} [{lang}]: {t.count(chr(92) + 'n')} saltos \\n, el original tiene {jp.count(chr(92) + 'n')}")
                bad += 1
    missing = [i for i in src if i not in seen]
    if missing:
        print(f"faltan {len(missing)} ids: {', '.join(missing[:20])}{' …' if len(missing) > 20 else ''}")
        bad += len(missing)
    print("bien" if not bad else f"{bad} problemas")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
