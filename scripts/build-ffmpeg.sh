#!/usr/bin/env bash
# Builds a minimal aarch64 FFmpeg for the in-game movies (H.264 + ATRAC3+).
#
#   scripts/build-ffmpeg.sh
#
# Uses the same aarch64 cross compiler as the game (Debian/Ubuntu package
# gcc-aarch64-linux-gnu). If PORTMASTER_SYSROOT is set, that sysroot is used.
# Leaves the libraries in build/ffmpeg/flat/ (libavcodec.so.60, ...), which
# scripts/package-portmaster.sh copies to the port as libs.aarch64/.
# The headers in third_party/ffmpeg/include must match this version (6.1.2).
set -euo pipefail

R=$(cd "$(dirname "$0")/.." && pwd)
VER=6.1.2
WORK="$R/build/ffmpeg-src"
SRC="$WORK/ffmpeg-$VER"
OUT="$R/build/ffmpeg"

if [ ! -d "$SRC" ]; then
    mkdir -p "$WORK"
    curl -fL -o "$WORK/ffmpeg-$VER.tar.xz" "https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz"
    tar -xf "$WORK/ffmpeg-$VER.tar.xz" -C "$WORK"
fi

CFG=(
    --prefix="$OUT"
    --target-os=linux --arch=aarch64 --cpu=cortex-a53
    --cross-prefix=aarch64-linux-gnu-
    --disable-everything --disable-programs --disable-doc --disable-network
    --disable-autodetect --disable-static --enable-shared --enable-pic
    --enable-decoder=h264,atrac3,atrac3al,atrac3p,atrac3pal,mp3,mp3float,aac
    --enable-parser=h264,mpegaudio,aac
    --enable-demuxer=mp3,mov,mpegps
    --enable-protocol=file
    --extra-cflags="-mcpu=cortex-a53 -mtune=cortex-a53"
)

if [ -n "${PORTMASTER_SYSROOT:-}" ]; then
    INC="$PORTMASTER_SYSROOT/usr/include/aarch64-linux-gnu"
    LIB="$PORTMASTER_SYSROOT/usr/lib/aarch64-linux-gnu"
    CFG+=(--sysroot="$PORTMASTER_SYSROOT"
          --extra-cflags="-I$INC -mcpu=cortex-a53 -mtune=cortex-a53"
          --extra-ldflags="-B$LIB -L$LIB -Wl,-rpath-link,$LIB")
fi

cd "$SRC"
./configure "${CFG[@]}"
make -j"$(nproc)"
make install

# Flat copies with the names dlopen() asks for (the SD card has no symlinks).
mkdir -p "$OUT/flat"
for f in libavcodec.so.60 libavutil.so.58 libavformat.so.60 libswresample.so.4; do
    real=$(readlink -f "$OUT/lib/$f")
    [ -f "$real" ] || { echo "ERROR: $f missing" >&2; exit 1; }
    cp "$real" "$OUT/flat/$f"
done

aarch64-linux-gnu-strip "$OUT"/flat/*.so.*
echo "FFmpeg for the port: $OUT/flat"
