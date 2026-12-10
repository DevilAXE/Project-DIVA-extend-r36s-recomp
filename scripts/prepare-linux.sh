#!/usr/bin/env bash
# Prepara el juego en Linux desde tu propia ISO, sin nada de Windows:
#
#   scripts/prepare-linux.sh "/ruta/Hatsune Miku - Project Diva Extend ... .iso"
#
# Comprueba el SHA1, extrae la ISO en game/jp, descifra el EBOOT con pspdecrypt,
# lo reubica con scripts/prxreloc.py y genera el C del juego en build/generated.
# Necesita antes scripts/build-linux.sh (allegrexrecomp) y, la primera vez,
# git + zlib-devel + openssl-devel para compilar pspdecrypt.
#
# Los archivos extraídos son datos del juego: quedan fuera de git (game/ y
# build/ están ignorados) y no se comparten.
set -euo pipefail

R=$(cd "$(dirname "$0")/.." && pwd)
ISO=${1:?uso: scripts/prepare-linux.sh <iso>}
EXPECTED=1549099b9c2254088b87853b8554afa840949d9f

JP="$R/game/jp"
SYSDIR="$JP/PSP_GAME/SYSDIR"
EBOOT="$SYSDIR/EBOOT.BIN"
DEC="$SYSDIR/NPJH50465_EBOOT.BIN"
RELOC="$SYSDIR/NPJH50465_EBOOT.reloc.elf"
GEN="$R/build/generated"
EMIT="$R/build/host/psprecomp/tools/allegrexrecomp/allegrexrecomp"

paso() { printf '\n== %s ==\n' "$*"; }

paso "1/5  Verificando la ISO"
[ -f "$ISO" ] || { echo "ERROR: no existe $ISO" >&2; exit 1; }
SHA=$(sha1sum "$ISO" | cut -d' ' -f1)
if [ "$SHA" != "$EXPECTED" ]; then
    echo "ERROR: esta ISO no es NPJH50465 v1.01 (SHA1 $SHA)." >&2
    exit 1
fi
echo "ISO correcta (NPJH50465 v1.01)."

paso "2/5  Extrayendo la ISO en game/jp"
if [ -f "$EBOOT" ]; then
    echo "Ya estaba extraída."
else
    mkdir -p "$JP"
    python3 "$R/scripts/isoget.py" "$ISO" --extract "$JP"
fi

paso "3/5  Descifrando el EBOOT"
if [ -f "$DEC" ] && [ "$DEC" -nt "$EBOOT" ]; then
    echo "Ya estaba descifrado."
else
    SRC="$R/build/prxdec/src"
    TOOL="$SRC/pspdecrypt"
    if [ ! -x "$TOOL" ]; then
        if [ ! -d "$SRC" ]; then
            mkdir -p "$R/build/prxdec"
            git clone --depth 1 https://github.com/John-K/pspdecrypt "$SRC"
        fi
        make -C "$SRC" CC=gcc CXX=g++ -j "$(nproc)"
    fi
    "$TOOL" "$EBOOT" -o "$DEC"
fi
SHA=$(sha1sum "$DEC" | cut -d' ' -f1)
if [ "$SHA" != "c140ecd714bfc5575aec515c8146adc75ad54f87" ]; then
    echo "ERROR: el EBOOT descifrado no es el esperado (SHA1 $SHA)." >&2
    exit 1
fi
echo "EBOOT descifrado correcto."

paso "4/5  Reubicando el EBOOT en 0x08804000"
if [ -f "$RELOC" ] && [ "$RELOC" -nt "$DEC" ]; then
    echo "Ya estaba reubicado."
else
    python3 "$R/scripts/prxreloc.py" "$DEC" "$RELOC"
fi

paso "5/5  Generando el C del juego"
[ -x "$EMIT" ] || { echo "ERROR: falta allegrexrecomp; ejecuta scripts/build-linux.sh" >&2; exit 1; }
mkdir -p "$GEN"
HOOKS=()
while read -r addr _; do
    [ -n "${addr:-}" ] && case "$addr" in \#*) ;; *) HOOKS+=(--hook "$addr") ;; esac
done < "$R/src/host/hooks.txt"
"$EMIT" emit "$RELOC" "$GEN" divaex "${HOOKS[@]}"

echo
echo "Listo. Ahora: scripts/build-r36s.sh (o scripts/build-linux.sh --game para probar aquí)."
