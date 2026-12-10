# Hatsune Miku: Project DIVA extend

Static recompilation of the PSP rhythm game **Hatsune Miku: Project DIVA extend**
(NPJH50465 v1.01) for aarch64 PortMaster handhelds. The original game code is
translated ahead of time into C and compiled natively; nothing is emulated.

The renderer uses OpenGL ES 3, which the Mali-G31 and most PortMaster devices
provide, and falls back to the software renderer if a context cannot be created.
Songs, menus, saves, the shop, DIVA Room and Edit mode work; audio is mixed by
the game itself and played through SDL2.

## Installation

This port ships **no game data**. You need your own legally obtained copy of the
PSP game.

1. On a Debian or Ubuntu PC, install the build dependencies (the exact
   `apt-get` lines are in the main repository's README), then build the host
   tools and prepare your ISO:

   ```bash
   scripts/build-linux.sh
   scripts/prepare-linux.sh "/path/to/Hatsune Miku - Project DIVA Extend.iso"
   ```

   The script checks the ISO, extracts it into `game/jp`, decrypts the EBOOT,
   relocates it and generates the C code.

2. Cross-compile the port for the console and assemble it:

   ```bash
   scripts/build-r36s.sh
   scripts/build-ffmpeg.sh
   scripts/package-portmaster.sh --with-data
   ```

   The cross build uses the distribution's `aarch64-linux-gnu-gcc` and the
   aarch64 SDL2/OpenGL ES packages (`libsdl2-dev:arm64`,
   `libgles2-mesa-dev:arm64`), so no custom toolchain is needed. Build on
   Debian 11 / Ubuntu 20.04 (glibc 2.31) if the console has old firmware; the
   binary needs a glibc at least as old as the one it was built against.

3. Copy `build/portmaster/sd-card/ports/` to `/roms/ports/` on the console, so
   that you end up with:

   ```
   /roms/ports/DivaExtend.sh
   /roms/ports/divaextend/diva_extend
   /roms/ports/divaextend/game/jp/...
   /roms/ports/divaextend/data/settings.ini
   ```

4. Launch the port from the PortMaster menu.

Saves and settings live in `divaextend/data/`, and `divaextend/log.txt` keeps the
output of the last run.

## Controls

| Button | Action |
|--|--|
| D-pad / left stick | Move, choose |
| Cross | Confirm |
| Circle | Back |
| Square / Triangle | In-game actions |
| L / R | In-game actions |
| Start | Pause |
| Select | Secondary action |

The mapping comes from SDL2's game controller database, filled in by
PortMaster's `get_controls`. On a Linux desktop the keyboard works the same way
as in the Windows build.

## Options

Edit `divaextend/data/settings.ini`:

```ini
renderizador = gl      # gl (OpenGL ES 3) or software
escala = 1             # internal resolution, 1 to 8 (1 is fastest on Mali-G31)
ventana = completa     # windowed, borderless or fullscreen
aspecto = estirar      # mantener (16:9 bars), estirar (fill 640x480), recortar (crop)
suavizado = 1          # smooth scaling
mostrar_fps = 0        # FPS counter
volumen = 100
vsync = 0              # off: the game paces itself with the PSP's vblanks
60fps = 0              # experimental
idioma =               # empty for the original Japanese
```

Raise `escala` to 2 for a sharper picture if the GPU has headroom.

To profile the graphics thread, uncomment `export DIVAEX_GE_PROFILE=1` in
`DivaExtend.sh`, play, and read the `[ge]` line in `log.txt` (`dibujo`,
`texturas`, `decod`, `driver`, `subida`, and counts). Comment it again when
done: it is off by default.

The aarch64 build runs the emulated threads as cooperative fibers on one host thread: the PSP's single-CPU semantics are kept, while a thread switch stays in user space instead of going through the host scheduler.

If the game runs slowly, `divaextend/log.txt` gets a line every 5 seconds:

```
[host] 15s  vblanks 900  flips 292  ge cmds 35311  swap 0.4 ms de 33.4
```

`flips` is the real frame rate (about 30 a second). `swap` is the time spent
presenting a frame and, after `de`, how much time passes between presents. A
large `swap` means the driver blocks on the present; a large interval with a
small `swap` means the game itself is the limit. VSync off avoids the first.
`dibujo` is the time inside the renderer for the whole frame (drawing plus
present); `relevos` is expired/total CPU handovers between guest threads and
should stay near zero. With those four numbers a slow scene can be pinned on
the GPU, the renderer or the recompiled CPU instead of guessed at.

## Compile

The port is built from [DivaExtendRecomp](https://github.com/abdiCobos/DivaExtendRecomp)
and the [psprecomp](https://github.com/Rhalekey/psprecomp) fork. The Linux and
PortMaster changes are in `patches/0022-Linux-ventana-SDL2-audio-SDL2-y-renderizador-OpenGL-ES-3.patch`.
Build steps are described in the main repository's README; the short version is
above.

## Thanks

Thanks to abdiCobos for DivaExtendRecomp and to Rhalekey and sp00nznet for
psprecomp, the recompiler this port is built on.
