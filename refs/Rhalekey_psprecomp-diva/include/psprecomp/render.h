/* psprecomp -- render backend interface. See docs/RENDERER.md.
 *
 * Display-list *interpretation* has one implementation (src/hle/ge.c);
 * *presentation* is pluggable. The split matters because the software
 * rasterizer is the oracle every other backend is checked against, and it has
 * to keep working on a machine with no GPU.
 *
 * Primitives arrive assembled -- vertex format decoding happens once, in the
 * interpreter, rather than being duplicated (and mis-duplicated) per backend.
 * Texel decoding is shared the same way: psp_tex_fetch() is the one place that
 * knows the texture formats, swizzling and CLUTs.
 */
#ifndef PSPRECOMP_RENDER_H
#define PSPRECOMP_RENDER_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* A vertex after format decoding: screen space, colour resolved, texture
 * coordinates in texels (through mode addresses texels directly). Colours
 * here and below are 0xAABBGGRR, the GE's own byte order. */
typedef struct {
    int      x, y;
    float    z;              /* depth, 0..65535 */
    uint32_t rgba;
    float    u, v;
    int      behind;         /* behind the eye: triangles using it are dropped */
    /* The same position before the division by w, for a backend that clips and
     * interpolates with perspective: x and y are pixels times w, z is depth times
     * w. In through mode w is 1. */
    float    px, py, pz, pw;
} psp_vertex;

/* GE primitive types, from the PRIM argument's type field. */
enum {
    PSP_PRIM_POINTS = 0,
    PSP_PRIM_LINES,
    PSP_PRIM_LINE_STRIP,
    PSP_PRIM_TRIANGLES,
    PSP_PRIM_TRIANGLE_STRIP,
    PSP_PRIM_TRIANGLE_FAN,
    PSP_PRIM_SPRITES
};

/* GE texture / CLUT formats (TPSM, CMODE). 0-3 are also the framebuffer and
 * display formats. */
enum {
    PSP_TPSM_565 = 0, PSP_TPSM_5551, PSP_TPSM_4444, PSP_TPSM_8888,
    PSP_TPSM_T4, PSP_TPSM_T8, PSP_TPSM_T16, PSP_TPSM_T32,
    PSP_TPSM_DXT1, PSP_TPSM_DXT3, PSP_TPSM_DXT5
};

/* Everything about the GE's state that changes what a primitive's pixels
 * become. Filled by the interpreter from the state commands; read by the
 * backend. Field comments name the command each comes from. */
typedef struct {
    int      through;        /* VTYPE bit 23: positions are already screen pixels */
    int      clear;          /* CLEAR bit 0: write vertex colour, nothing else */
    int      clear_color;    /* CLEAR bit 8: ...to RGB */
    int      clear_alpha;    /* CLEAR bit 9: ...to alpha (stencil) */
    int      clear_depth;    /* CLEAR bit 10: ...to depth */
    int      gouraud;        /* SHADE */

    int      tex_enable;     /* TME */
    uint32_t tex_addr;       /* TBP0 + TBW0 high byte */
    int      tex_bw;         /* TBW0: buffer width, texels */
    int      tex_w, tex_h;   /* TSIZE0, as sizes not logs */
    int      tex_fmt;        /* TPSM */
    int      tex_swizzle;    /* TMODE bit 0 */
    int      tex_clamp_u, tex_clamp_v;   /* TWRAP */
    int      tex_func;       /* TFUNC bits 0-2 */
    int      tex_alpha;      /* TFUNC bit 8: texture alpha is used */
    int      tex_double;     /* TFUNC bit 16: colour doubling */
    int      tex_min_linear, tex_mag_linear;   /* TFLT, without mipmaps */
    uint32_t tex_env;        /* TEC, for the blend function */

    const uint8_t *clut;     /* bytes captured at the last CLOAD */
    uint32_t clut_hash;      /* their hash, worked out once per CLOAD rather than per draw */
    int      clut_fmt;       /* CMODE bits 0-1 */
    int      clut_shift;     /* CMODE bits 2-6 */
    int      clut_mask;      /* CMODE bits 8-15 */
    int      clut_start;     /* CMODE bits 16-20, in units of 16 entries */

    int      blend;          /* ABE */
    int      blend_src, blend_dst, blend_op;   /* ALPHA */
    uint32_t blend_sfix, blend_dfix;           /* SFIX, DFIX */

    int      atest;          /* ATE */
    int      atest_func, atest_ref, atest_mask; /* ATST */
    int      ctest_enable;   /* CTE */
    int      ctest;          /* CTST: 0 never, 1 always, 2 equal, 3 not equal */
    uint32_t cref, cmask;    /* CREF, CMSK */

    int      sc_x0, sc_y0, sc_x1, sc_y1;        /* SCISSOR1/2, inclusive */

    int      ztest;          /* ZTE */
    int      zfunc;          /* ZTST: 0 never .. 7 greater-or-equal */
    int      zwrite;         /* !ZMSK */
    uint32_t zaddr;          /* ZBP/ZBW, in VRAM; 16 bits per pixel */
    int      zbw;            /* ZBW: width in pixels */
    int cull;            /* PSP_CULL_*: which triangles a transformed draw discards */
} psp_draw_state;

#define PSP_CULL_NONE 0
#define PSP_CULL_CW   1     /* as seen on screen */
#define PSP_CULL_CCW  2

typedef struct {
    const char *name;

    int  (*init)(int width, int height);
    void (*shutdown)(void);

    /* GE_FBP / GE_FBW: the framebuffer being drawn into. */
    void (*set_target)(uint32_t addr, uint32_t stride, int fmt);

    /* One assembled primitive. `count` vertices, already in screen space,
     * drawn with state `st`. */
    void (*draw)(int prim, const psp_vertex *v, int count, const psp_draw_state *st);

    /* End of a display list -- a natural point to flush batched work. */
    void (*finish)(void);

    /* sceDisplaySetFrameBuf -- show what has accumulated. */
    void (*present)(void);

    /* Optional, for a backend drawing on the GE's own thread. thread_init runs
     * there before anything else; a failure falls back to the software backend.
     * flip shows the buffer at `addr`, in order with the lists around it. A
     * backend whose pixels never reach guest VRAM copies a frame into `out`,
     * 480x272 of 0xAABBGGRR, and returns 0. */
    int  (*thread_init)(void);
    void (*flip)(uint32_t addr, uint32_t stride, int fmt);
    int  (*read_frame)(uint32_t *out);
} psp_render_backend;

/* Select a backend by name ("software", "null", ...). Returns 0 on success,
 * -1 if the name is unknown, leaving the current backend in place. */
int psp_render_select(const char *name);

/* The active backend. Never NULL -- defaults to software. */
const psp_render_backend *psp_render_current(void);

/* A hash of every byte of a texture, for telling whether a game rewrote it. Four
 * independent lanes, so it runs at memory speed; any single changed word changes
 * the result. A sample of the words is not enough: a game redraws a few digits of
 * a large texture (DIVA extend's song panel: BPM and stars) and the sample misses. */
uint32_t psp_render_hash_bytes(const void *data, size_t bytes);

/* Backends provided by the runtime. */
extern const psp_render_backend psp_render_software;
extern const psp_render_backend psp_render_null;
/* OpenGL 3.3, with real threads on Windows. Needs the host window and the GE's
 * thread, so select it before psp_ge_set_async(1). */
extern const psp_render_backend psp_render_gl;
/* How many times the PSP's resolution targets are drawn at. Set it first. */
void psp_render_gl_set_scale(int scale);
/* Before the first frame: draws on a larger canvas, so the image can follow the window's shape. */
void psp_render_gl_set_wide(int on);
/* A message that stays until psp_render_gl_clear_held_message. */
void psp_render_gl_show_held_message(const char *utf8);
void psp_render_gl_clear_held_message(void);
/* At any time: 0 keeps the PSP's screen with bars, 1 enlarges the 3D scene in a taller window, 2 shows more of it. */
void psp_render_gl_set_wide_view(int view);
/* Writes each draw of the next whole frame to stderr. */
void psp_render_gl_trace_frame(void);
/* Smooth the picture when fitting it to the window, or keep hard pixels. */
void psp_render_gl_set_present_filter(int linear);
/* How the picture fills the window: 0 keeps the PSP's shape with bars, 1
 * stretches it to the window, 2 crops it to the window's shape. */
void psp_render_gl_set_aspect(int mode);
/* Since the last call: time spent inside a present (drawing and copying) and how
 * many presents there were. */
void psp_render_gl_flip_stats(uint64_t *us, uint64_t *n);
/* DIVAEX_PRESENT_PROBE: tiempo de GPU (valla) y de intercambio, por separado. */
void psp_render_gl_present_probe_take(uint64_t *gpu_us, uint64_t *swap_us, uint64_t *n);
/* Optional profiling of the GE thread (DIVAEX_GE_PROFILE=1). Times in host us
 * since the last take. */
typedef struct {
    uint64_t draw_us, texture_us, decode_us, upload_us, driver_us, hash_us;
    uint64_t draws, batches, textures, hashes, uploads;
    /* Triángulos enviados y superficie que cubren, para saber si el coste es
     * relleno (sobredibujo) o envío. area_px está en píxeles del lienzo. */
    uint64_t verts, tris, sample_blits;
    double area_px;
    int canvas_w, canvas_h;
    /* Para saber dónde se para el driver: subir los vértices o enviar el dibujo. */
    uint64_t sub_us, send_us;
    uint64_t fbo_switches, texparams;
    /* Dibujos que no volvieron a pedir su estado por ser el mismo que el del anterior. */
    uint64_t repeats;
    uint64_t culled;      /* figuras descartadas por no tocar el recorte */
} psp_render_gl_profile;
void psp_render_gl_profile_take(psp_render_gl_profile *out);
/* Rectángulo visible en coordenadas de pantalla (x0, x1, y0, y1). */
void psp_render_gl_visible_screen(float r[4]);
/* Desglose del relleno por textura del último intervalo (DIVAEX_GE_PROFILE).
 * Vacía la tabla al terminar. */
void psp_render_gl_overdraw_report(FILE *out, unsigned frames);
size_t psp_render_gl_texture_bytes(void);
/* How dark the background of a song is, from 0 to 100, and a song being on for this frame. */
void psp_render_gl_set_background_dim(int percent);
void psp_render_gl_song_frame(void);
/* Where larger versions of whole textures are kept. See render_gl.c. */
void psp_render_gl_set_replacement_dir(const char *dir);
/* Save each texture with no larger version to this folder as a PNG named for its hash. */
void psp_render_gl_set_dump_dir(const char *dir);
/* Show frames per second and the slowest frame in a corner of the window. 0 hides it; a value above
 * 1 is the game's target rate (30, 60) the colour is measured against; 1 means 60. */
void psp_render_gl_set_overlay(int on);
void psp_render_gl_set_vsync(int on);
/* Saltar el dibujo de un fotograma cuando el anterior se pasó de tiempo (el
 * juego sigue avanzando, con menos imágenes). */
void psp_render_gl_set_frameskip(int on);
/* Cierto mientras el fotograma en curso se está saltando: la GE no transforma. */
int psp_render_gl_geometry_skipped(void);   /* present on the monitor refresh; before the GE thread starts */
/* In a wider window, blurred copies of pictures past their sides (on by default). Off, a picture
 * that covers the screen is enlarged behind itself unblurred, and a song's stage pictures are not. */
void psp_render_gl_set_blur(int on);
/* Notes and targets in another style, from this folder, or NULL for the game's own shapes. */
void psp_render_gl_set_note_dir(const char *dir);
/* The width of a line a message window holds, centred, this frame: a narrower window is drawn wider. */
void psp_render_gl_dialog_line(float width);
/* A picture of the screen as the player sees it, at the size it is drawn: rows top first, four
 * bytes a pixel in the order blue, green, red, unused. Called on the drawing thread: copy what
 * is to be kept, and return soon. */
typedef void (*psp_screenshot_fn)(const uint8_t *bgra, int w, int h);
/* Any thread: the next frame shown is handed to `fn`. */
void psp_render_gl_take_screenshot(psp_screenshot_fn fn);
/* A folder of .rgba files, tried before the replacement folder, or NULL for none. Any thread
 * can call this while the game runs; textures already in use change to match. */
void psp_render_gl_set_language_dir(const char *dir);

/* Pictures drawn from vectors, tried before those of the language. NULL for none. */
void psp_render_gl_set_vector_dir(const char *dir);
/* Before the first frame: the flat pieces of the sheet known by these colours (see render_gl.c) belong
 * to the 3D scene they are drawn over, as a title screen's do, and stay where the game puts them in a
 * window of another shape. */
void psp_render_gl_keep_in_place(uint32_t colours);
/* Each frame a screen wants them: the footer's extra hints ("extra" in pieces.txt), bit k for number
 * k, put before the game's own. Any thread. */
void psp_render_gl_footer_extras(unsigned mask);
/* Before the first frame: a folder to keep what the renderer learns between games in (the footer's
 * places). */
void psp_render_gl_set_state_dir(const char *dir);
/* Show a line of UTF-8 text over the picture for a few seconds. Any thread. */
void psp_render_gl_show_message(const char *utf8);
/* Textures decoded so far and the real time that took, in microseconds. */
void psp_render_gl_texture_stats(uint64_t *count, uint64_t *total_us, uint64_t *worst_us);

/* Pixels written by the active backend -- the proof of life during bring-up. */
uint64_t psp_render_pixels(void);
void     psp_render_reset_pixels(void);

/* One pixel in format 0-3 (565, 5551, 4444, 8888) as 0xAABBGGRR. The 16-bit
 * formats replicate their high bits into the low ones. */
uint32_t psp_color_expand(uint32_t px, int fmt);

/* The texel at integer coordinates (x, y), wrapped or clamped, as 0xAABBGGRR.
 * Anything undecodable returns opaque magenta and is counted. */
uint32_t psp_tex_fetch(const psp_draw_state *st, int x, int y);
uint64_t psp_render_unsupported_texels(void);

#endif
