"""Une los lotes traducidos (B3.4) en lang/es-MX.txt y lang/en.txt.

    python scripts/langmerge.py

Lee build/lang_src/lotes/indice.tsv (id -> direcciones) y lote_NN.out.tsv (id, español, inglés).
Cada frase se escribe en todas las direcciones donde aparece; «=» la deja en japonés. Las tablas
resultantes solo llevan dirección y traducción, sin texto del juego.
"""
import glob
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOTES = os.path.join(ROOT, "build", "lang_src", "lotes")
HEAD = {
    "es-MX": ("Español (México)", "Español de México"),
    "en": ("English", "Inglés de EE. UU."),
}


def main():
    where = {}
    for line in open(os.path.join(LOTES, "indice.tsv"), encoding="utf-8"):
        i, addrs = line.rstrip("\n").split("\t")
        where[i] = addrs.split(",")
    out = {"es-MX": {}, "en": {}}
    for path in sorted(glob.glob(os.path.join(LOTES, "lote_*.out.tsv"))):
        for line in open(path, encoding="utf-8"):
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[0] not in where:
                continue
            for code, text in (("es-MX", parts[1]), ("en", parts[2])):
                if text != "=":
                    for a in where[parts[0]]:
                        out[code][a] = text
    for code, table in out.items():
        name, desc = HEAD[code]
        path = os.path.join(ROOT, "lang", f"{code}.txt")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(f"# {desc} para Hatsune Miku: Project DIVA extend. UTF-8.\n"
                    "# dirección = texto. La dirección es la de la frase japonesa en el EBOOT (NPJH50465 v1.01),\n"
                    "# así que aquí no hay texto del juego. «\\n» es un salto de línea. Ver src/lang/lang.h.\n"
                    "# Generado con scripts/langmerge.py; glosario en docs/glosario.md.\n"
                    f"nombre = {name}\n\n")
            for a in sorted(table, key=lambda x: int(x, 16)):
                f.write(f"{a} = {table[a]}\n")
        print(f"{code}: {len(table)} frases -> {path}")


if __name__ == "__main__":
    main()
