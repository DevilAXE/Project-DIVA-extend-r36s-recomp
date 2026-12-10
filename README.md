# Hatsune Miku: Project DIVA extend — R36S

![Project DIVA extend running on an R36S](docs/r36s.jpg)

*Gameplay on the R36S (internal 480×272, stretched to 640×480):*

![Gameplay](docs/gameplay.png)

Static recompilation of the PSP rhythm game **Hatsune Miku: Project DIVA extend**
(NPJH50465 v1.01) for the **R36S** and other aarch64 Linux handhelds.

This is a **fork of [abdiCobos/DivaExtendRecomp](https://github.com/abdiCobos/DivaExtendRecomp)**,
tuned for the R36S (RK3326, Mali-G31, KMSDRM) and packaged as a PortMaster-style
port. The game's MIPS (Allegrex) code is translated ahead of time into C and
compiled natively: nothing is emulated at run time. Rendering goes through
**OpenGL ES 3**, audio through SDL2.

This fork: <https://github.com/DevilAXE/Project-DIVA-extend-r36s-recomp>

**No game data is included.** You need your own legally obtained copy of the
game; the build extracts everything from your ISO.

---

## What this fork changes

- **PortMaster launcher** (`DivaExtend.sh`) for KMSDRM/GLES and the handheld's
  controller, with a packaging script.
- **Native 480×272 (×1)** internal resolution, stretched to the 640×480 screen.
- **OpenGL ES 3 renderer** (`libGLESv2`, ES 3.2 entry points) with a second
  fragment shader variant without `discard` for opaque geometry, so hidden
  fragments are rejected before shading (early-Z).
- **Frameskip on by default**: at most one frame in six is skipped when the
  previous one was late; the game keeps its own pace. It can be disabled in
  `data/settings.ini` (`frameskip = 0`).
- **In-game movies work** (opening, song previews) **with sound**: a minimal
  aarch64 FFmpeg 6.1.2 (H.264 + ATRAC3+) is loaded at run time from
  `libs.aarch64/`.
- Performance work on the GE interpreter and the GL backend (batching, state
  caches, present path).

---

## Requirements

- A **Debian or Ubuntu** Linux PC (x86_64) to build. No virtual machine,
  container or downloaded toolchain: everything comes from `apt`.
- Your own **NPJH50465 v1.01** ISO of the game (SHA-1
  `1549099b9c2254088b87853b8554afa840949d9f`).
- About 4 GB of free disk space (`build/generated` is large) and a few minutes
  of CPU time.

## Install the build dependencies (apt only)

```bash
sudo apt-get update
sudo apt-get install -y build-essential g++ cmake ninja-build git python3 \
    zlib1g-dev libssl-dev curl file

# SDL2 headers for the host tools (the recompiler itself does not need a window)
sudo apt-get install -y libsdl2-dev

# aarch64 cross compiler
sudo apt-get install -y gcc-aarch64-linux-gnu g++-aarch64-linux-gnu

# aarch64 SDL2 and OpenGL ES 3 headers/libraries (multiarch)
sudo dpkg --add-architecture arm64
sudo apt-get update
sudo apt-get install -y libsdl2-dev:arm64 libgles2-mesa-dev:arm64 libegl1-mesa-dev:arm64
```

These commands work as-is on **Debian**. On **Ubuntu**, arm64 packages are in
the ports archive, not in the default one; if `apt-get update` complains about
the `arm64` architecture, add it once:

```bash
. /etc/os-release
sudo sed -i 's/^deb /deb [arch=amd64] /' /etc/apt/sources.list
for repo in "$UBUNTU_CODENAME" "$UBUNTU_CODENAME-updates" "$UBUNTU_CODENAME-security"; do
    echo "deb [arch=arm64] http://ports.ubuntu.com/ubuntu-ports $repo main universe"
done | sudo tee /etc/apt/sources.list.d/arm64-ports.list
sudo apt-get update
```

OpenGL ES 3 is provided by `libgles2-mesa-dev:arm64`: the renderer includes
`<GLES3/gl3.h>` and links `libGLESv2`, which is how ES 3 is exported on Linux.

---

## Build from your ISO

> **Firmware and glibc.** A Linux binary needs a glibc at least as old as the
> one it was linked against. ArkOS and dArkOS on the R36S use **glibc 2.30**, so
> build on **Debian 11** or **Ubuntu 20.04** (glibc 2.31) if that is your
> console. On Debian 12 / Ubuntu 22.04 or newer the same commands work, but the
> binary needs the newer glibc and only starts on recent firmware (ROCKNIX,
> muOS…).

From the repository root, in this order:

```bash
# 1. Build the host tools: the recompiler and the runtime.
scripts/build-linux.sh

# 2. Extract, decrypt and recompile the game from your own ISO.
scripts/prepare-linux.sh "/path/to/Hatsune Miku - Project DIVA Extend (Japan) (v1.01) (PSP) (PSN).iso"

# 3. Cross-compile for aarch64 (uses the apt cross compiler and multiarch SDL2/GLES).
scripts/build-r36s.sh

# 4. Build the minimal aarch64 FFmpeg for the in-game movies.
scripts/build-ffmpeg.sh

# 5. Assemble the port and a ready-to-copy SD-card folder.
scripts/package-portmaster.sh --with-data
```

What each step leaves behind:

| Step | Result |
|---|---|
| 1 | `build/host/` — `allegrexrecomp` and `psprecomp` |
| 2 | `game/jp/` — the extracted game; `build/generated/` — the translated C |
| 3 | `build/r36s/diva_extend` — the aarch64 binary |
| 4 | `build/ffmpeg/flat/` — `libavcodec.so.60`, `libavutil.so.58`, `libavformat.so.60`, `libswresample.so.4` |
| 5 | `build/portmaster/divaextend.zip` (no game data) and `build/portmaster/sd-card/ports/` (with your data) |

`game/`, `build/` and the ISO are never committed: see `.gitignore`.

Without step 4 the game still runs, but the movies are skipped.

## Install on the console

Copy the contents of `build/portmaster/sd-card/ports/` to `/roms/ports/`, so that
you end up with:

```
/roms/ports/DivaExtend.sh
/roms/ports/divaextend/diva_extend
/roms/ports/divaextend/libs.aarch64/libavcodec.so.60
/roms/ports/divaextend/game/jp/...
/roms/ports/divaextend/data/settings.ini
```

Then launch it from PortMaster or EmulationStation.

### Compatibility note (glibc)

A Linux binary needs, at most, the glibc it was linked against. This is why the
official packages are built against glibc 2.31:

- built on **Debian 11** or **Ubuntu 20.04** (glibc 2.31) → runs on ArkOS,
  dArkOS and other old firmware;
- built on **Debian 12+** or **Ubuntu 22.04+** (glibc 2.34+) → the binary needs
  that newer glibc and only starts on recent firmware (ROCKNIX, muOS, …).

If the console's firmware is old, build on Debian 11 or Ubuntu 20.04.

---

## Settings

`divaextend/data/settings.ini` (keys are in Spanish, as in the original project):

```ini
renderizador = gl      # gl (OpenGL ES 3) or software
escala = 1             # internal resolution, 1..8 (1 is fastest on Mali-G31)
ventana = completa     # ventana / sin_bordes / completa
aspecto = estirar      # mantener (bars) / estirar (fill 640x480) / recortar
suavizado = 1          # smooth the final scaling
mostrar_fps = 0        # FPS counter
volumen = 100
vsync = 0              # off: the game paces itself with the PSP's vblanks
60fps = 0              # experimental
frameskip = 1          # skip at most 1 frame in 6 when the previous one was late
idioma =               # empty = original Japanese
```

`log.txt` gets a line every 5 seconds (`vblanks`, `flips`, `swap`, `dibujo`,
`gpu`, `cpu`, `ge`). `flips` is the real frame rate and `dibujo` the cost of the
present. To profile the graphics thread, uncomment `export DIVAEX_GE_PROFILE=1`
in `DivaExtend.sh` (it costs CPU and lowers the measured frame rate).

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

The mapping comes from SDL2's controller database via PortMaster's
`get_controls`; it can be remapped in `settings.ini` (`mando_*` keys).

---

## How it works

The game's Allegrex code is recompiled ahead of time into C by
[psprecomp](https://github.com/Rhalekey/psprecomp) (vendored, patched, in
`refs/`). The runtime reimplements the PSP firmware (HLE) and its GPU, and a
small host layer provides the window, GL context, audio and input.

| Folder | Content |
|---|---|
| `src/host/` | Host: window, audio, settings, JIT hook |
| `refs/Rhalekey_psprecomp-diva/` | Recompiler runtime and tools (patched) |
| `jit/` | Optional selective JIT for guest code (see `jit/README.md`) |
| `scripts/` | Prepare from ISO, cross build, FFmpeg, packaging, PortMaster files |
| `third_party/ffmpeg/include/` | FFmpeg headers (LGPL) for `sceMpeg` |
| `cmake/` | aarch64 toolchain file |

---

## Credits and licences

- [abdiCobos/DivaExtendRecomp](https://github.com/abdiCobos/DivaExtendRecomp) —
  the original static recompilation project this fork is based on (MIT).
- [Rhalekey/psprecomp](https://github.com/Rhalekey/psprecomp) and
  [sp00nznet/psprecomp](https://github.com/sp00nznet/psprecomp) — the recompiler
  and runtime.
- [FFmpeg](https://ffmpeg.org/) — movie decoding (LGPL v2.1 or later; see
  `third_party/ffmpeg/COPYING.LGPLv2.1`).
- SDL2 and OpenGL ES (the console's own libraries).

This project is MIT licensed (see `LICENSE`). It ships **no game code, art,
audio or data**: everything is generated from the user's own ISO. *Hatsune
Miku: Project DIVA extend* is © SEGA / Crypton Future Media; this is a
non-commercial fan preservation project.
