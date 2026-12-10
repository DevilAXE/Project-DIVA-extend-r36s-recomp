#!/bin/bash
# PortMaster: Hatsune Miku: Project DIVA extend (recompilación estática del EBOOT de PSP).
#
# Los datos (game/jp y game/data) se preparan en un PC con scripts/prepare-linux.sh
# y se copian dentro de divaextend/, junto al ejecutable. Este lanzador solo arranca
# el ejecutable y deja el registro en log.txt.

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"

get_controls

GAMEDIR="/$directory/ports/divaextend"
cd "$GAMEDIR" || exit 1

exec > "$GAMEDIR/log.txt" 2>&1

mkdir -p "$GAMEDIR/data"

export LD_LIBRARY_PATH="$GAMEDIR/libs.aarch64:$LD_LIBRARY_PATH"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
# Estadísticas en el registro (fotogramas, vblank, duración del intercambio):
# una línea cada 5 s, sin capturas, para poder diagnosticar sin SSH.
export DIVAEX_STATS=1
# El desenfoque de fondo se pierde a cambio de fps (decisión aceptada para 30 fps).
export DIVAEX_NO_BLUR=1
# JIT experimental: se activa creando el fichero data/jit (vacío). Sin él se
# usa el recompilado estático de siempre.
# El JIT es opcional: si existe data/jit y el binario .jit, se usa ese;
# por defecto corre el recompilado estático, que es el más rápido.
BIN="./diva_extend"
# JIT híbrido: lista de funciones a ejecutar con el JIT (el resto sigue estático).
[ -f "$GAMEDIR/data/jit_funcs" ] && export DIVAEX_JIT_FUNCS="$(cat "$GAMEDIR/data/jit_funcs")"
if [ -f "$GAMEDIR/data/jit" ] && [ -x "$GAMEDIR/diva_extend.jit" ]; then
    export DIVAEX_JIT=1
    BIN="./diva_extend.jit"
fi
# Diagnóstico del hilo GE (descomentar solo para medir; cuesta CPU por dibujo y
# falsea los fps hacia abajo: en la consola, ~1 ms por cada dos relojes de los
# que toma por dibujo). Apagado para jugar.
# export DIVAEX_GE_PROFILE=1
# Una captura de la ventana cada 5 s en data/, para ver la pantalla de la consola:
# # export DIVAEX_SHOTS=1
# Diagnóstico de los cuadrados negros (temporal): deja en data/texdump una PNG
# por textura decodificada, con el nombre del hash de su contenido. Con L2+R2 (o
# L1+R1) mantenidos un segundo, el fotograma siguiente se escribe en el registro
# (cada dibujo, su caja y el estado real de GL) y su imagen en data/traza_N.ppm.
# (temporal, ya recogido) export DIVAEX_TEXDUMP="$GAMEDIR/data/texdump"

# Que la CPU y la GPU no bajen de frecuencia mientras se juega. Si el sistema no
# deja escribirlo, no pasa nada: se queda el gobernador que hubiera.
for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
    [ -w "$g" ] && echo performance > "$g" 2>/dev/null
done
for g in /sys/class/devfreq/*/governor; do
    [ -w "$g" ] && echo performance > "$g" 2>/dev/null
done

# Frecuencias, gobernadores y temperatura reales tras fijarlos: si la consola
# ignora el gobernador o se calienta, se ve aquí y explica un GE lento.
{
    echo "-- cpu --"
    for c in /sys/devices/system/cpu/cpu0 /sys/devices/system/cpu/cpu4; do
        [ -d "$c/cpufreq" ] || continue
        echo "$c: gov $(cat "$c/cpufreq/scaling_governor" 2>/dev/null) cur $(cat "$c/cpufreq/scaling_cur_freq" 2>/dev/null) min $(cat "$c/cpufreq/cpuinfo_min_freq" 2>/dev/null) max $(cat "$c/cpufreq/cpuinfo_max_freq" 2>/dev/null)"
    done
    echo "online: $(cat /sys/devices/system/cpu/online 2>/dev/null)"
    echo "-- gpu --"
    for d in /sys/class/devfreq/*; do
        [ -d "$d" ] && echo "$(basename "$d"): gov $(cat "$d/governor" 2>/dev/null) cur $(cat "$d/cur_freq" 2>/dev/null) max $(cat "$d/max_freq" 2>/dev/null) load $(cat "$d/load" 2>/dev/null)"
    done
    for d in /sys/devices/platform/*/devfreq/*; do
        [ -d "$d" ] && echo "$d: gov $(cat "$d/governor" 2>/dev/null) cur $(cat "$d/cur_freq" 2>/dev/null)"
    done
    echo "-- temp --"
    for t in /sys/class/thermal/thermal_zone*/temp; do
        [ -r "$t" ] && echo "$(basename "$(dirname "$t")"): $(cat "$t" 2>/dev/null)"
    done
    echo "-- mem --"
    head -3 /proc/meminfo
} >> "$GAMEDIR/log.txt" 2>&1

# Si el lanzador venía limitado a un núcleo, abrir el juego a los cuatro: sus
# hilos (juego, gráfica, audio) se reparten, y en un solo núcleo no llegan.
command -v taskset >/dev/null && taskset -pc 0-3 $$ >/dev/null 2>&1

EBOOT="$GAMEDIR/game/jp/PSP_GAME/SYSDIR/NPJH50465_EBOOT.reloc.elf"
if [ ! -x "$GAMEDIR/diva_extend" ]; then
    printf '\033c' > /dev/tty0
    echo "Falta diva_extend en $GAMEDIR." > /dev/tty0
    sleep 6
    pm_finish
    exit 1
fi
if [ ! -f "$EBOOT" ]; then
    printf '\033c' > /dev/tty0
    echo "Faltan los datos del juego." > /dev/tty0
    echo "Prepara tu ISO en un PC (scripts/prepare-linux.sh) y copia game/ aquí." > /dev/tty0
    sleep 6
    pm_finish
    exit 1
fi

printf '\033c' > /dev/tty0
echo "Cargando Project DIVA extend..." > /dev/tty0

pm_platform_helper "$GAMEDIR/diva_extend" > /dev/null
$BIN "$EBOOT" "$GAMEDIR/game/jp" "$GAMEDIR/data"

pm_finish
printf '\033c' > /dev/tty0
