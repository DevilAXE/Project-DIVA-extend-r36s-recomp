#!/usr/bin/env bash
# Arma el paquete de PortMaster para la R36S.
#
#   scripts/package-portmaster.sh               # puerto sin datos del juego
#   scripts/package-portmaster.sh --with-data   # además una tarjeta lista para copiar
#
# Deja dos cosas:
#   build/portmaster/ports/divaextend/   la carpeta del puerto, como en el repositorio
#                                        de PortMaster (port.json, README, gameinfo...)
#   build/portmaster/divaextend.zip      lo que se publica: DivaExtend.sh en la raíz y
#                                        los metadatos dentro de divaextend/, que es
#                                        como PortMaster instala el puerto
#
# El zip NO lleva datos del juego: cada usuario prepara su propia ISO. Con
# --with-data se llena además build/portmaster/sd-card/ports/, que es tu propia
# copia y no se comparte.
set -euo pipefail

R=$(cd "$(dirname "$0")/.." && pwd)
OUT="$R/build/portmaster"
PORT="$OUT/ports/divaextend"
STAGE="$OUT/install"
SDCARD="$OUT/sd-card/ports"
BIN="$R/build/r36s/diva_extend"
SRC="$R/scripts/portmaster"

[ -x "$BIN" ] || { echo "ERROR: falta $BIN; ejecuta scripts/build-r36s.sh" >&2; exit 1; }

rm -rf "$PORT" "$STAGE" "$SDCARD"
mkdir -p "$PORT/divaextend/data" "$PORT/divaextend/licenses"

# La carpeta del puerto, tal y como la espera el repositorio de PortMaster.
install -m 0755 "$SRC/DivaExtend.sh" "$PORT/DivaExtend.sh"
install -m 0644 "$SRC/port.json" "$SRC/README.md" "$SRC/gameinfo.xml" "$SRC/screenshot.png" "$PORT/"
install -m 0755 "$BIN" "$PORT/divaextend/diva_extend"
# FFmpeg for the in-game movies (H.264 + ATRAC3+), built by scripts/build-ffmpeg.sh.
if [ -d "$R/build/ffmpeg/flat" ]; then
    mkdir -p "$PORT/divaextend/libs.aarch64"
    cp -a "$R/build/ffmpeg/flat/." "$PORT/divaextend/libs.aarch64/"
    [ -f "$R/third_party/ffmpeg/COPYING.LGPLv2.1" ] && \
        install -m 0644 "$R/third_party/ffmpeg/COPYING.LGPLv2.1" "$PORT/divaextend/licenses/FFmpeg-LGPLv2.1.txt"
fi
install -m 0644 "$SRC/divaextend/data/settings.ini" "$PORT/divaextend/data/settings.ini"
cp -a "$SRC/divaextend/licenses/." "$PORT/divaextend/licenses/"

# Con --with-data, los datos van dentro de la carpeta del puerto (game/jp).
if [ "${1:-}" = "--with-data" ]; then
    echo "Copiando datos del juego (puede tardar)..."
    mkdir -p "$PORT/divaextend/game"
    cp -a "$R/game/jp" "$PORT/divaextend/game/jp"
fi

# El zip se publica con la disposición de instalación: el .sh en la raíz y los
# metadatos dentro de divaextend/. Nunca lleva datos del juego, aunque se haya
# pedido --with-data: esos solo van a la tarjeta privada.
mkdir -p "$STAGE"
install -m 0755 "$SRC/DivaExtend.sh" "$STAGE/DivaExtend.sh"
cp -al "$PORT/divaextend" "$STAGE/divaextend"
rm -rf "$STAGE/divaextend/game"
install -m 0644 "$SRC/port.json" "$STAGE/divaextend/port.json"
install -m 0644 "$SRC/gameinfo.xml" "$STAGE/divaextend/gameinfo.xml"
install -m 0644 "$SRC/screenshot.png" "$STAGE/divaextend/screenshot.png"
install -m 0644 "$SRC/README.md" "$STAGE/divaextend/divaextend.md"

cd "$STAGE"
rm -f "$OUT/divaextend.zip"
zip -qr "$OUT/divaextend.zip" DivaExtend.sh divaextend
printf 'Puerto: %s\ntamaño: %s\n' "$PORT" "$(du -sh "$PORT" | cut -f1)"
printf 'Zip:    %s (%s, sin datos del juego)\n' "$OUT/divaextend.zip" "$(du -h "$OUT/divaextend.zip" | cut -f1)"

if [ "${1:-}" = "--with-data" ]; then
    # La tarjeta sí lleva los datos, con enlaces duros a la carpeta del puerto
    # para no duplicar los bloques en el disco.
    cp -al "$PORT/divaextend/game" "$STAGE/divaextend/game"
    mkdir -p "$SDCARD"
    cp -al "$STAGE/." "$SDCARD/"
    echo "Tarjeta lista: $OUT/sd-card/ports"
    echo "Copia su contenido a /roms/ports/ en la R36S."
fi
