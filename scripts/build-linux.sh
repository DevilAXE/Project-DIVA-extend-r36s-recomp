#!/usr/bin/env bash
# Compila las herramientas del anfitrión (psprecomp + allegrexrecomp) y, si se
# pide, el juego para este mismo equipo. En Fedora se ejecuta desde distrobox
# (ver README): hacen falta cmake, ninja, gcc, SDL2-devel y las cabeceras GLES.
#
#   scripts/build-linux.sh            # solo herramientas (para preparar el juego)
#   scripts/build-linux.sh --game     # herramientas + diva_extend nativo
set -euo pipefail

R=$(cd "$(dirname "$0")/.." && pwd)
BUILD="$R/build/host"

cmake -S "$R" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DPSPRECOMP_DIR="$R/refs/Rhalekey_psprecomp-diva" \
    -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON
cmake --build "$BUILD" --target psprecomp allegrexrecomp -j "$(nproc)"

if [ "${1:-}" = "--game" ]; then
    cmake -S "$R" -B "$R/build/game" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DPSPRECOMP_DIR="$R/refs/Rhalekey_psprecomp-diva" \
        -DPSPRECOMP_GUEST_FIBERS=ON
    # El C generado es grande; si /tmp es pequeño, TMPDIR a un disco con sitio.
    TMPDIR="${TMPDIR:-$R/../tmpbuild}" cmake --build "$R/build/game" --target diva_extend -j "$(nproc)"
    echo "Juego nativo: $R/build/game/diva_extend"
fi
