#!/usr/bin/env bash
# Cross-compiles the port for aarch64 Linux handhelds (R36S and friends).
#
#   scripts/build-r36s.sh
#
# It uses the distribution's aarch64 cross compiler and the aarch64 SDL2/OpenGL
# ES libraries installed with multiarch (see the README). No custom toolchain.
#
# If you have a sysroot with an older glibc and want to use it instead (the
# official packages are built that way so they run on old firmware), set:
#
#   PORTMASTER_SYSROOT=/path/to/sysroot scripts/build-r36s.sh
set -euo pipefail

R=$(cd "$(dirname "$0")/.." && pwd)
BUILD="$R/build/r36s"

[ -f "$R/build/generated/divaex_register.c" ] || {
    echo "ERROR: the game's C code is missing; run scripts/prepare-linux.sh with your ISO first." >&2
    exit 1
}

CMAKE_ARGS=(
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_TOOLCHAIN_FILE="$R/cmake/toolchain-aarch64-portmaster.cmake"
    -DPSPRECOMP_DIR="$R/refs/Rhalekey_psprecomp-diva"
    -DPSPRECOMP_FFMPEG_INCLUDE="$R/third_party/ffmpeg/include"
    -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON
    -DPSPRECOMP_GUEST_FIBERS=ON
)

if [ -n "${PORTMASTER_SYSROOT:-}" ]; then
    [ -d "$PORTMASTER_SYSROOT/usr/include" ] || {
        echo "ERROR: sysroot not found in $PORTMASTER_SYSROOT (no usr/include)." >&2
        exit 1
    }
    CMAKE_ARGS+=("-DPORTMASTER_SYSROOT=$PORTMASTER_SYSROOT")
    echo "Cross build against sysroot: $PORTMASTER_SYSROOT"
else
    echo "Cross build with the system aarch64-linux-gnu-gcc (SDL2/GLES from multiarch)"
fi

cmake -S "$R" -B "$BUILD" -G Ninja "${CMAKE_ARGS[@]}"

# The temporary .s files of the generated sources are huge; TMPDIR on a disk
# with room avoids a full /tmp (tmpfs) failing halfway.
TMPDIR="${TMPDIR:-$R/../tmpbuild}" cmake --build "$BUILD" --target diva_extend -j "$(nproc)"

aarch64-linux-gnu-strip "$BUILD/diva_extend"
echo "Done: $BUILD/diva_extend"
file "$BUILD/diva_extend"
