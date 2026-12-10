/* Puente JIT ↔ runtime. Ver jit_glue.h.
 *
 * Este archivo sí conoce psprecomp; el backend no. Se compila solo cuando se
 * integra el JIT (el build del juego no lo incluye todavía).
 */
#include "jit_glue.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/mem.h>
#include <psprecomp/vfpu.h>

#include <string.h>

/* ---- memoria ------------------------------------------------------------ */

/* Caminos lentos: psp_read32() ya resuelve RAM/VRAM/scratch en línea y deja
 * aquí solo lo que no cae en una región (o los espejos con una vigilancia). */
static uint32_t ld8u (uint32_t a) { return psp_read8(a); }
static uint32_t ld8s (uint32_t a) { return (uint32_t)(int32_t)(int8_t)psp_read8(a); }
static uint32_t ld16u(uint32_t a) { return psp_read16(a); }
static uint32_t ld16s(uint32_t a) { return (uint32_t)(int32_t)(int16_t)psp_read16(a); }
static uint32_t ld32 (uint32_t a) { return psp_read32(a); }
static void st8 (uint32_t a, uint32_t v) { psp_write8(a, (uint8_t)v); }
static void st16(uint32_t a, uint32_t v) { psp_write16(a, (uint16_t)v); }
static void st32(uint32_t a, uint32_t v) { psp_write32(a, v); }

/* lwl/lwr/swl/swr: mismas tablas little-endian que recomp_rt.h. */
static uint32_t lwl(uint32_t a, uint32_t old) {
    static const uint32_t M[4] = { 0x00FFFFFFu, 0x0000FFFFu, 0x000000FFu, 0 };
    static const int S[4] = { 24, 16, 8, 0 };
    uint32_t w = psp_read32(a & ~3u);
    return (old & M[a & 3]) | (w << S[a & 3]);
}
static uint32_t lwr(uint32_t a, uint32_t old) {
    static const uint32_t M[4] = { 0, 0xFF000000u, 0xFFFF0000u, 0xFFFFFF00u };
    static const int S[4] = { 0, 8, 16, 24 };
    uint32_t w = psp_read32(a & ~3u);
    return (old & M[a & 3]) | (w >> S[a & 3]);
}
static void swl(uint32_t a, uint32_t v) {
    static const uint32_t M[4] = { 0xFFFFFF00u, 0xFFFF0000u, 0xFF000000u, 0 };
    static const int S[4] = { 24, 16, 8, 0 };
    uint32_t w = psp_read32(a & ~3u);
    w = (w & M[a & 3]) | (v >> S[a & 3]);
    psp_write32(a & ~3u, w);
}
static void swr(uint32_t a, uint32_t v) {
    static const uint32_t M[4] = { 0, 0x000000FFu, 0x0000FFFFu, 0x00FFFFFFu };
    static const int S[4] = { 0, 8, 16, 24 };
    uint32_t w = psp_read32(a & ~3u);
    w = (w & M[a & 3]) | (v << S[a & 3]);
    psp_write32(a & ~3u, w);
}

void jit_glue_set_memory(jit_program *p) {
    jit_mem_ops ops = {
        .ld8u = ld8u, .ld8s = ld8s, .ld16u = ld16u, .ld16s = ld16s, .ld32 = ld32,
        .st8 = st8, .st16 = st16, .st32 = st32,
        .lwl = lwl, .lwr = lwr, .swl = swl, .swr = swr,
        .ram = psp_mem.ram,
        .ram_base = PSP_RAM_BASE,
        .ram_size = PSP_RAM_SIZE,
    };
    jit_program_set_memory(p, &ops);
}

/* ---- VFPU ---------------------------------------------------------------- */

/* El intérprete entrega la palabra; los registros vectoriales, los prefijos y
 * el buque de condiciones viven en psp_cpu, como en el recompilado. Solo hay
 * que llevar los GPR (direcciones de lv/sv y rt de mfv/mtv) de ida y vuelta. */
static int vfpu_is(uint32_t word) { return psp_vfpu_is(word); }

static void vfpu_exec(jit_state *st, uint32_t word) {
    g_jit_vfpu++;
    /* El banco vectorial sigue en psp_cpu; los GPR se pasan tal cual para no
     * copiar 32 registros por cada instrucción VFPU. */
    psp_vfpu_exec(word, st->r);
    st->r[0] = 0;
    st->vfpu_cc = psp_cpu.vfpu_cc;
}

static const jit_vfpu_ops g_vfpu_ops = { vfpu_is, vfpu_exec };

void jit_glue_set_vfpu(jit_program *p) {
    jit_program_set_vfpu(p, &g_vfpu_ops);
}

/* ---- memcpy/memset del invitado -----------------------------------------
 * El motor llama a sus propios memcpy (0x089C761C) y memset (0x089C7920)
 * millones de veces, con longitudes pequeñas y desde cientos de sitios. El
 * bucle byte a byte del invitado, más el coste de bloque del JIT, es uno de
 * los puntos calientes del arranque y del render. Se interceptan como si
 * fueran HLE: la llamada ejecuta el delay slot, hace la copia en el mapa de
 * memoria y deja v0 = destino. */

static int ram_span(uint32_t a, uint32_t n, uint8_t **out) {
    if (!n) { *out = NULL; return 1; }
    const uint32_t x = a & PSP_ADDR_MASK;
    if (n <= PSP_RAM_SIZE && (x - PSP_RAM_BASE) <= PSP_RAM_SIZE - n) {
        *out = psp_mem.ram + (x - PSP_RAM_BASE);
        return 1;
    }
    return 0;
}

void jit_glue_memcpy(jit_state *st, uint32_t addr) {
    (void)addr;
    const uint32_t d = st->r[4], s = st->r[5], n = st->r[6];
    uint8_t *dp, *sp;
    if (n && ram_span(d, n, &dp) && ram_span(s, n, &sp)) {
        memmove(dp, sp, n);                 /* el invitado copia hacia delante */
    } else {
        for (uint32_t i = 0; i < n; i++) psp_write8(d + i, psp_read8(s + i));
    }
    st->r[2] = d;
}

void jit_glue_memset(jit_state *st, uint32_t addr) {
    (void)addr;
    const uint32_t d = st->r[4], v = st->r[5], n = st->r[6];
    uint8_t *dp;
    if (n && ram_span(d, n, &dp)) {
        memset(dp, (uint8_t)v, n);
    } else {
        for (uint32_t i = 0; i < n; i++) psp_write8(d + i, (uint8_t)v);
    }
    st->r[2] = d;
}

/* ---- estado ------------------------------------------------------------- */

void jit_glue_state_from_cpu(jit_state *st) {
    memcpy(st->r, psp_cpu.r, sizeof st->r);
    st->hi = psp_cpu.hi;
    st->lo = psp_cpu.lo;
    memcpy(st->f, psp_cpu.f, sizeof st->f);
    st->fcr31 = psp_cpu.fcr31;
    st->vfpu_cc = psp_cpu.vfpu_cc;
    st->r[0] = 0;
}

void jit_glue_state_to_cpu(const jit_state *st) {
    memcpy(psp_cpu.r, st->r, sizeof psp_cpu.r);
    psp_cpu.hi = st->hi;
    psp_cpu.lo = st->lo;
    memcpy(psp_cpu.f, st->f, sizeof psp_cpu.f);
    psp_cpu.fcr31 = st->fcr31;
    psp_cpu.vfpu_cc = st->vfpu_cc;
    psp_cpu.r[0] = 0;
}

/* ---- stubs de importación ---------------------------------------------- */

int jit_glue_is_registered(uint32_t addr) { return psp_lookup(addr) != NULL; }

void jit_glue_stub(jit_state *st, uint32_t addr) {
    g_jit_hle++;
    jit_glue_state_to_cpu(st);
    psp_cpu.pc = addr;
    psp_dispatch(addr);
    jit_glue_state_from_cpu(st);
}

void jit_glue_add_stub_range(jit_program *p, uint32_t lo, uint32_t hi) {
    for (uint32_t a = lo; a < hi; a += 8)
        jit_program_add_hle(p, a, jit_glue_stub);
}
