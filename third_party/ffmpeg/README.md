# FFmpeg headers (LGPL v2.1 or later)

`include/` holds the public headers of **FFmpeg 6.1.2** (AVCodec 60, AVUtil 58,
AVFormat 60, SWResample 4). They are only used to compile the `sceMpeg`
emulation (`refs/.../src/hle/mpeg.c`); at run time the libraries are opened
with `dlopen()` from `libs.aarch64/`, so nothing is linked at build time.

The libraries themselves are **not** in git (they are build artifacts).
`scripts/build-ffmpeg.sh` builds a minimal aarch64 set with the PortMaster
sysroot and drops it in `build/ffmpeg/flat/`:

- decoders: H.264 (movie video), ATRAC3 / ATRAC3+ (movie audio), MP3, AAC
- parsers: H.264, MPEG audio, AAC
- demuxers: MPEG-PS, MOV, MP3
- protocols: file
- `libavcodec.so.60`, `libavutil.so.58`, `libavformat.so.60`,
  `libswresample.so.4`

FFmpeg is licensed under the LGPL v2.1 or later; see `COPYING.LGPLv2.1`. The
build above enables only LGPL-compatible components (no GPL encoder, no
`--enable-gpl`, no non-free parts).
