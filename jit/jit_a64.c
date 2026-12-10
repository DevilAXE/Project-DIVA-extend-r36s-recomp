/* JIT experimental — backend aarch64 (el de la R36S).
 *
 * - Caché de hasta 20 GPR en registros del anfitrión.
 * - Operaciones en sitio cuando el destino es un operando cacheado.
 * - Chaînage: una rama atrás al inicio del bloque vuelve al inicio del bloque
 *   compilado, sin pasar por el despachador ni por el prólogo/epílogo.
 *
 * Subconjunto: el que usa el banco (lui/ori/addiu/addiu/add/slti/sll/lw/sw/
 * beq/bne/jr/jal/mult/mflo). El resto se añadirá después, antes de integrar.
 * Se valida con test.c bajo qemu-aarch64-static. No forma parte del build. */
#include "jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <sched.h>

/* ---- emisor aarch64 ----------------------------------------------------- */
typedef struct { uint8_t *p; size_t n, cap; } buf;
static void need(buf *b, size_t k) {
    if (b->n + k <= b->cap) return;
    b->cap = (b->cap ? b->cap * 2 : 4096) + k;
    b->p = realloc(b->p, b->cap);
    if (!b->p) { perror("realloc"); exit(1); }
}
static void u32(buf *b, uint32_t v) {
    need(b, 4);
    b->p[b->n++] = (uint8_t)v; b->p[b->n++] = (uint8_t)(v >> 8);
    b->p[b->n++] = (uint8_t)(v >> 16); b->p[b->n++] = (uint8_t)(v >> 24);
}
static size_t off(buf *b) { return b->n; }

/* Registros: x28 = estado, x27 = memoria. x0/x1/x17 temporales; x16 condición. */
enum { X0 = 0, X1 = 1, X16 = 16, X17 = 17, X27 = 27, X28 = 28, X29 = 29 };

static void mov_w_reg(buf *b, int d, int s) { u32(b, 0x2A0003E0u | ((uint32_t)s << 16) | (uint32_t)d); }
static void mov_w_imm(buf *b, int d, uint32_t v) {
    u32(b, 0x52800000u | ((v & 0xFFFF) << 5) | (uint32_t)d);
    if (v >> 16) u32(b, 0x72A00000u | (((v >> 16) & 0xFFFF) << 5) | (uint32_t)d);
}
static void add_w_reg(buf *b, int d, int n, int m) { u32(b, 0x0B000000u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void sub_w_reg(buf *b, int d, int n, int m) { u32(b, 0x4B000000u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void and_w_reg(buf *b, int d, int n, int m) { u32(b, 0x0A000000u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void orr_w_reg(buf *b, int d, int n, int m) { u32(b, 0x2A000000u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void eor_w_reg(buf *b, int d, int n, int m) { u32(b, 0x4A000000u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void add_w_imm(buf *b, int d, int n, uint32_t imm) { u32(b, 0x11000000u | ((imm & 0xFFF) << 10) | ((uint32_t)n << 5) | (uint32_t)d); }
static void sub_w_imm(buf *b, int d, int n, uint32_t imm) { u32(b, 0x51000000u | ((imm & 0xFFF) << 10) | ((uint32_t)n << 5) | (uint32_t)d); }
static void lsl_imm(buf *b, int d, int n, int sh) { u32(b, 0x53000000u | (((32 - sh) & 31) << 16) | ((31 - sh) << 10) | ((uint32_t)n << 5) | (uint32_t)d); }
static void lsr_imm(buf *b, int d, int n, int sh) { u32(b, 0x53000000u | ((uint32_t)sh << 16) | (31u << 10) | ((uint32_t)n << 5) | (uint32_t)d); }
static void asr_imm(buf *b, int d, int n, int sh) { u32(b, 0x13000000u | ((uint32_t)sh << 16) | (31u << 10) | ((uint32_t)n << 5) | (uint32_t)d); }
static void cmp_w_reg(buf *b, int n, int m) { u32(b, 0x6B00001Fu | ((uint32_t)m << 16) | ((uint32_t)n << 5)); }
static void cmp_w_imm(buf *b, int n, uint32_t imm) { u32(b, 0x7100001Fu | ((imm & 0xFFF) << 10) | ((uint32_t)n << 5)); }
static void tst_w_reg(buf *b, int n, int m) { u32(b, 0x6A00001Fu | ((uint32_t)m << 16) | ((uint32_t)n << 5)); }
static void cset_w(buf *b, int d, int cond) { u32(b, 0x1A9F07E0u | ((uint32_t)cond << 12) | (uint32_t)d); }
static void cbz_w(buf *b, int n, size_t *at) { *at = off(b); u32(b, 0x34000000u | (uint32_t)n); }
static void cbnz_w(buf *b, int n, size_t *at) { *at = off(b); u32(b, 0x35000000u | (uint32_t)n); }
static void b_rel(buf *b, size_t *at) { *at = off(b); u32(b, 0x14000000u); }

static void ldr_w_state(buf *b, int d, uint32_t byteoff) { u32(b, 0xB9400000u | ((byteoff / 4) << 10) | ((uint32_t)X28 << 5) | (uint32_t)d); }
static void str_w_state(buf *b, int s, uint32_t byteoff) { u32(b, 0xB9000000u | ((byteoff / 4) << 10) | ((uint32_t)X28 << 5) | (uint32_t)s); }
static void ldr_w_mem(buf *b, int d, int xbase) { u32(b, 0xB9400000u | ((uint32_t)xbase << 5) | (uint32_t)d); }
static void str_w_mem(buf *b, int s, int xbase) { u32(b, 0xB9000000u | ((uint32_t)xbase << 5) | (uint32_t)s); }
static void ldrb_mem(buf *b, int d, int xb, int sign) { u32(b, (sign ? 0x39C00000u : 0x39400000u) | ((uint32_t)xb << 5) | (uint32_t)d); }
static void ldrh_mem(buf *b, int d, int xb, int sign) { u32(b, (sign ? 0x79C00000u : 0x79400000u) | ((uint32_t)xb << 5) | (uint32_t)d); }
static void strb_mem(buf *b, int s, int xb) { u32(b, 0x39000000u | ((uint32_t)xb << 5) | (uint32_t)s); }
static void strh_mem(buf *b, int s, int xb) { u32(b, 0x79000000u | ((uint32_t)xb << 5) | (uint32_t)s); }

/* COP1: registros s0..s3 del anfitrión y la FPU del invitado en jit_state.f[].
 * El offset de f[] es 144, y fcr31 272 (ver jit.h). */
enum { S0 = 0, S1 = 1, S2 = 2, S3 = 3 };
enum { OFF_F = 144, OFF_FCR31 = 272, OFF_VFPU_CC = 276 };
static void ldr_s_state(buf *b, int d, uint32_t boff) { u32(b, 0xBD400000u | ((boff / 4) << 10) | ((uint32_t)X28 << 5) | (uint32_t)d); }
static void str_s_state(buf *b, int s, uint32_t boff) { u32(b, 0xBD000000u | ((boff / 4) << 10) | ((uint32_t)X28 << 5) | (uint32_t)s); }
static void ldr_s_mem(buf *b, int d, int xb) { u32(b, 0xBD400000u | ((uint32_t)xb << 5) | (uint32_t)d); }
static void str_s_mem(buf *b, int s, int xb) { u32(b, 0xBD000000u | ((uint32_t)xb << 5) | (uint32_t)s); }
static void fadd_s(buf *b, int d, int n, int m) { u32(b, 0x1E202800u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void fsub_s(buf *b, int d, int n, int m) { u32(b, 0x1E203800u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void fmul_s(buf *b, int d, int n, int m) { u32(b, 0x1E200800u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void fdiv_s(buf *b, int d, int n, int m) { u32(b, 0x1E201800u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void fsqrt_s(buf *b, int d, int n) { u32(b, 0x1E21C000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void fabs_s(buf *b, int d, int n) { u32(b, 0x1E20C000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void fneg_s(buf *b, int d, int n) { u32(b, 0x1E214000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void fmov_s(buf *b, int d, int n) { u32(b, 0x1E204000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void fcmp_s(buf *b, int n, int m) { u32(b, 0x1E202000u | ((uint32_t)m << 16) | ((uint32_t)n << 5)); }
static void scvtf_s_w(buf *b, int d, int n) { u32(b, 0x1E220000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void fcvtzs_w_s(buf *b, int d, int n) { u32(b, 0x1E380000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void fmov_w_s(buf *b, int d, int n) { u32(b, 0x1E260000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void fmov_s_w(buf *b, int d, int n) { u32(b, 0x1E270000u | ((uint32_t)n << 5) | (uint32_t)d); }

/* Manipulación de bits (MIPS32r2 / Allegrex). */
static void sxtb_w(buf *b, int d, int n) { u32(b, 0x13001C00u | ((uint32_t)n << 5) | (uint32_t)d); }
static void sxth_w(buf *b, int d, int n) { u32(b, 0x13003C00u | ((uint32_t)n << 5) | (uint32_t)d); }
static void rbit_w(buf *b, int d, int n) { u32(b, 0x5AC00000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void rev16_w(buf *b, int d, int n) { u32(b, 0x5AC00400u | ((uint32_t)n << 5) | (uint32_t)d); }
static void clz_w(buf *b, int d, int n) { u32(b, 0x5AC01000u | ((uint32_t)n << 5) | (uint32_t)d); }
static void ubfx_w(buf *b, int d, int n, int lsb, int width) {  /* UBFM immr=lsb, imms=lsb+width-1 */
    u32(b, 0x53000000u | (((uint32_t)lsb & 31) << 16) | (((uint32_t)(lsb + width - 1) & 31) << 10) | ((uint32_t)n << 5) | (uint32_t)d);
}
static void bfi_w(buf *b, int d, int n, int lsb, int width) {   /* BFM immr=-lsb, imms=width-1 */
    u32(b, 0x33000000u | ((((uint32_t)-lsb) & 31) << 16) | (((uint32_t)(width - 1) & 31) << 10) | ((uint32_t)n << 5) | (uint32_t)d);
}
static void csel_w(buf *b, int d, int n, int m, int cond) {
    u32(b, 0x1A800000u | ((uint32_t)m << 16) | ((uint32_t)cond << 12) | ((uint32_t)n << 5) | (uint32_t)d);
}
static void add_x(buf *b, int d, int n, int m) { u32(b, 0x8B000000u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void smull_x(buf *b, int d, int n, int m) { u32(b, 0x9B207C00u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void umull_x(buf *b, int d, int n, int m) { u32(b, 0x9BA07C00u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void lsr_x32(buf *b, int d, int n) { u32(b, 0xD360FC00u | ((uint32_t)n << 5) | (uint32_t)d); }
static void sdiv_w(buf *b, int d, int n, int m) { u32(b, 0x1AC00C00u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void udiv_w(buf *b, int d, int n, int m) { u32(b, 0x1AC00800u | ((uint32_t)m << 16) | ((uint32_t)n << 5) | (uint32_t)d); }
static void msub_w(buf *b, int d, int n, int m, int a) { u32(b, 0x1B008000u | ((uint32_t)m << 16) | ((uint32_t)a << 10) | ((uint32_t)n << 5) | (uint32_t)d); }

static void ret_(buf *b) { u32(b, 0xD65F03C0u); }
static void mov_x_reg(buf *b, int d, int sr) { u32(b, 0xAA0003E0u | (((uint32_t)sr & 31) << 16) | (uint32_t)d); }
static void mov_x_imm64(buf *b, int d, uint64_t v) {
    u32(b, 0xD2800000u | ((uint32_t)(v & 0xFFFF) << 5) | (uint32_t)d);
    u32(b, 0xF2800000u | (1u << 21) | ((uint32_t)((v >> 16) & 0xFFFF) << 5) | (uint32_t)d);
    u32(b, 0xF2800000u | (2u << 21) | ((uint32_t)((v >> 32) & 0xFFFF) << 5) | (uint32_t)d);
    u32(b, 0xF2800000u | (3u << 21) | ((uint32_t)((v >> 48) & 0xFFFF) << 5) | (uint32_t)d);
}
static void blr_x(buf *b, int x) { u32(b, 0xD63F0000u | ((uint32_t)x << 5)); }

/* ---- decodificación ----------------------------------------------------- */
/* fs/ft/fd son los mismos campos que rd/rt/sa, con el nombre de COP1. */
typedef struct { uint32_t op, rs, rt, rd, sa, imm, target, funct, fs, ft, fd; } ins;
static ins dec(uint32_t w) {
    ins i;
    i.op = w >> 26; i.rs = (w >> 21) & 31; i.rt = (w >> 16) & 31; i.rd = (w >> 11) & 31;
    i.sa = (w >> 6) & 31; i.imm = w & 0xFFFF; i.target = w & 0x3FFFFFF; i.funct = w & 0x3F;
    i.fs = i.rd; i.ft = i.rt; i.fd = i.sa;
    return i;
}
static int32_t simm(uint32_t v) { return (int32_t)(int16_t)(v & 0xFFFF); }
enum { F_ADDU = 0x21, F_BNE = 0, F_JR = 0x08, F_MULT = 0x18, F_MULTU = 0x19, F_MFLO = 0x12, F_MFHI = 0x10,
       F_SLL = 0x00, F_SRL = 0x02, F_SRA = 0x03 };
static int is_control(ins d) {
    if (d.op == 0x02 || d.op == 0x03) return 1;
    if (d.op >= 0x04 && d.op <= 0x07) return 1;
    if (d.op >= 0x14 && d.op <= 0x17) return 1;          /* ...l (likely) */
    if (d.op == 0x01 && (d.rt <= 3 || (d.rt >= 16 && d.rt <= 19))) return 1;
    if (d.op == 0 && (d.funct == F_JR || d.funct == 0x09)) return 1;
    if (d.op == 0x11 && d.rs == 0x08) return 1;          /* bc1f/bc1t */
    if (d.op == 0x12 && d.rs == 0x08) return 1;          /* bvf/bvt (COP2) */
    return 0;
}

/* ---- caché de registros ------------------------------------------------- */
static const int POOL[20] = { 19,20,21,22,23,24,25, 9,10,11,12,13,14,15, 2,3,4,5,6,7 };
/* Con memoria del runtime, x24 y x25 quedan reservados para la base y el
 * tamaño de la RAM del invitado: no entran en el caché. */
static const int RT_POOL[18] = { 19,20,21,22,23, 9,10,11,12,13,14,15, 2,3,4,5,6,7 };
enum { X24 = 24, X25 = 25 };
static int host_of[32];
static int pool_used[20];
static jit_mem_ops g_mem;
static int g_runtime_mem;
static volatile int g_compile_busy;
static int g_block_vfpu;
/* Contadores de diagnóstico (se imprimen cada 30 s desde el host). */
uint64_t g_jit_dispatch, g_jit_native, g_jit_fallback, g_jit_vfpu, g_jit_hle;
static const jit_vfpu_ops *g_exec_vfpu, *g_emit_vfpu;

static void ld_gpr_to(buf *b, int dst, int m) {
    if (m == 0) { mov_w_imm(b, dst, 0); return; }
    if (host_of[m] >= 0) mov_w_reg(b, dst, host_of[m]);
    else ldr_w_state(b, dst, (uint32_t)m * 4);
}
static void wr_gpr(buf *b, int m, int src) {
    if (m == 0) return;
    if (host_of[m] >= 0) mov_w_reg(b, host_of[m], src);
    else str_w_state(b, src, (uint32_t)m * 4);
}
static void emit_addsub(buf *b, int sub, int d, int n, int m) {
    if (host_of[d] >= 0 && d == n && host_of[m] >= 0) { if (sub) sub_w_reg(b, host_of[d], host_of[d], host_of[m]); else add_w_reg(b, host_of[d], host_of[d], host_of[m]); return; }
    ld_gpr_to(b, X0, n); ld_gpr_to(b, X1, m);
    if (sub) sub_w_reg(b, X0, X0, X1); else add_w_reg(b, X0, X0, X1);
    wr_gpr(b, d, X0);
}
static void emit_addi(buf *b, int d, int n, uint32_t v) {
    if (host_of[d] >= 0 && d == n) { if (v <= 4095) add_w_imm(b, host_of[d], host_of[d], v); else { mov_w_imm(b, X1, v); add_w_reg(b, host_of[d], host_of[d], X1); } return; }
    ld_gpr_to(b, X0, n);
    if (v <= 4095) add_w_imm(b, X0, X0, v); else { mov_w_imm(b, X1, v); add_w_reg(b, X0, X0, X1); }
    wr_gpr(b, d, X0);
}
static void emit_subi(buf *b, int d, int n, uint32_t v) {   /* v > 0 */
    if (host_of[d] >= 0 && d == n) { if (v <= 4095) sub_w_imm(b, host_of[d], host_of[d], v); else { mov_w_imm(b, X1, v); sub_w_reg(b, host_of[d], host_of[d], X1); } return; }
    ld_gpr_to(b, X0, n);
    if (v <= 4095) sub_w_imm(b, X0, X0, v); else { mov_w_imm(b, X1, v); sub_w_reg(b, X0, X0, X1); }
    wr_gpr(b, d, X0);
}

/* ---- ramas locales ------------------------------------------------------ */
static void b_here(buf *b, size_t *at) { *at = off(b); u32(b, 0x14000000u); }
static void bc_here(buf *b, size_t *at, uint32_t cond) { *at = off(b); u32(b, 0x54000000u | cond); }
static void fix_b(buf *b, size_t at, size_t target) {
    uint32_t imm = (uint32_t)((target - at) / 4) & 0x3FFFFFFu;
    uint32_t v = 0x14000000u | imm;
    memcpy(b->p + at, &v, 4);
}
static void fix_bc(buf *b, size_t at, size_t target) {
    uint32_t imm = (uint32_t)((target - at) / 4) & 0x7FFFFu;
    uint32_t cond = b->p[at] & 0xFu;
    uint32_t v = 0x54000000u | (imm << 5) | cond;
    memcpy(b->p + at, &v, 4);
}
static void fix_cbz_w(buf *b, size_t at, size_t target, int n) {
    uint32_t imm = (uint32_t)((target - at) / 4) & 0x7FFFFu;
    uint32_t v = 0x34000000u | (imm << 5) | ((uint32_t)n & 31);
    memcpy(b->p + at, &v, 4);
}

static int reg_volatile(int r) { return r >= 2 && r <= 15; }
/* Al llamar a una función del puente, los registros del caché que la ABI dice
 * que el que llama debe preservar hay que salvarlos; los callee-saved no. */
static void spill_volatile(buf *b) {
    for (int m = 1; m < 32; m++)
        if (host_of[m] >= 0 && reg_volatile(host_of[m])) str_w_state(b, host_of[m], (uint32_t)m * 4);
}
static void reload_volatile(buf *b) {
    for (int m = 1; m < 32; m++)
        if (host_of[m] >= 0 && reg_volatile(host_of[m])) ldr_w_state(b, host_of[m], (uint32_t)m * 4);
}

/* Resolución de memoria del runtime: x0 = dirección del invitado. La RAM se
 * resuelve en línea; VRAM, scratchpad y espejos van al puente. */
static void rt_call(buf *b, void *fn) {
    mov_x_reg(b, 26, 30);
    spill_volatile(b);
    mov_x_imm64(b, X17, (uint64_t)(uintptr_t)fn);
    blr_x(b, X17);
    mov_x_reg(b, 30, 26);
    reload_volatile(b);
}

/* Una instrucción VFPU dentro de un bloque: en vez de interpretar el bloque
 * entero, se llama al mismo psp_v* que usa el recompilado. El bloque con VFPU
 * cachea solo callee-saved, así que no hay que salvar volátiles; únicamente se
 * vuelca el GPR que el ayudante lee (base de lv/sv o rt de mtv) y se recarga el
 * que escribe (rt de mfv). */
static void emit_vfpu_call(buf *b, uint32_t w) {
    const unsigned op = w >> 26;
    int rd = -1, wr = -1;
    if (op == 0x12) {
        const unsigned rs = (w >> 21) & 31;
        if (rs == 3) wr = (int)((w >> 16) & 31);        /* mfv: rt sale */
        else if (rs == 7) rd = (int)((w >> 16) & 31);   /* mtv: rt entra */
    } else if (op == 0x32 || op == 0x35 || op == 0x36 || op == 0x37 ||
               op == 0x3A || op == 0x3B || op == 0x3D || op == 0x3E) {
        rd = (int)((w >> 21) & 31);                     /* lv/sv: base */
    }
    if (rd > 0 && host_of[rd] >= 0) str_w_state(b, host_of[rd], (uint32_t)rd * 4);
    mov_x_reg(b, 26, 30);                                /* LR del bloque */
    mov_x_reg(b, X0, X28);
    mov_w_imm(b, X1, w);
    mov_x_imm64(b, X17, (uint64_t)(uintptr_t)g_emit_vfpu->exec);
    blr_x(b, X17);
    mov_x_reg(b, 30, 26);
    if (wr > 0 && host_of[wr] >= 0) ldr_w_state(b, host_of[wr], (uint32_t)wr * 4);
}
static void rt_load(buf *b, int rt, int size, int sign) {
    mov_w_reg(b, X1, X0);
    sub_w_reg(b, X1, X1, X24);
    cmp_w_reg(b, X1, X25);
    size_t slow; bc_here(b, &slow, 0x8);            /* b.hi slow (fuera de RAM) */
    add_x(b, X0, X27, X1);
    if (size == 4) ldr_w_mem(b, X0, X0);
    else if (size == 1) ldrb_mem(b, X0, X0, sign);
    else ldrh_mem(b, X0, X0, sign);
    size_t done; b_here(b, &done);
    fix_bc(b, slow, off(b));
    rt_call(b, size == 4 ? (void *)g_mem.ld32
                : size == 1 ? (void *)(sign ? g_mem.ld8s : g_mem.ld8u)
                            : (void *)(sign ? g_mem.ld16s : g_mem.ld16u));
    fix_b(b, done, off(b));
    wr_gpr(b, rt, X0);
}
/* x0 = dirección, x1 = valor. */
static void rt_store_val(buf *b, int size) {
    mov_w_reg(b, X16, X0);
    sub_w_reg(b, X16, X16, X24);
    cmp_w_reg(b, X16, X25);
    size_t slow; bc_here(b, &slow, 0x8);
    add_x(b, X16, X27, X16);
    if (size == 4) str_w_mem(b, X1, X16);
    else if (size == 1) strb_mem(b, X1, X16);
    else strh_mem(b, X1, X16);
    size_t done; b_here(b, &done);
    fix_bc(b, slow, off(b));
    rt_call(b, size == 4 ? (void *)g_mem.st32 : size == 1 ? (void *)g_mem.st8 : (void *)g_mem.st16);
    fix_b(b, done, off(b));
}
static void rt_store(buf *b, int rt, int size) {
    ld_gpr_to(b, X1, rt);
    rt_store_val(b, size);
}

static void load_addr(buf *b, int rs, int32_t off) {
    ld_gpr_to(b, X0, rs);
    /* add/sub inmediato solo codifica 12 bits: un offset como 0x732C hay que
     * materializarlo. Truncarlo leía otra dirección de RAM, en silencio. */
    if (off > 0) {
        if (off <= 4095) add_w_imm(b, X0, X0, (uint32_t)off);
        else { mov_w_imm(b, X1, (uint32_t)off); add_w_reg(b, X0, X0, X1); }
    } else if (off < 0) {
        const uint32_t v = (uint32_t)(-off);
        if (v <= 4095) sub_w_imm(b, X0, X0, v);
        else { mov_w_imm(b, X1, v); sub_w_reg(b, X0, X0, X1); }
    }
    if (!g_runtime_mem) add_x(b, X0, X27, X0);      /* banco: plano */
}

static int g_unsupported;

static void emit_special3(buf *b, ins d) {
    if (d.funct == 0x20) { /* BSHFL */
        int src = (int)d.rt, dst = (int)d.rd;
        ld_gpr_to(b, X0, src);
        switch (d.sa) {
        case 0x02: rev16_w(b, X1, X0); break;       /* wsbh */
        case 0x10: sxtb_w (b, X1, X0); break;       /* seb */
        case 0x14: rbit_w (b, X1, X0); break;       /* bitrev */
        case 0x18: sxth_w (b, X1, X0); break;       /* seh */
        default: g_unsupported = 1; return;
        }
        wr_gpr(b, dst, X1); return;
    }
    if (d.funct == 0x00) { /* ext rt, rs, pos, size */
        int pos = (int)d.sa, size = (int)(d.rd & 31) + 1;
        ld_gpr_to(b, X0, (int)d.rs);
        if (size >= 32) { wr_gpr(b, (int)d.rt, X0); return; }
        if (size <= 0) mov_w_imm(b, X0, 0);
        else ubfx_w(b, X0, X0, pos, size);
        wr_gpr(b, (int)d.rt, X0); return;
    }
    if (d.funct == 0x04) { /* ins rt, rs, pos, size */
        int pos = (int)d.sa, size = (int)(d.rd & 31) - pos + 1;
        ld_gpr_to(b, X0, (int)d.rt); ld_gpr_to(b, X1, (int)d.rs);
        if (size <= 0) { wr_gpr(b, (int)d.rt, X0); return; }
        if (size >= 32) { wr_gpr(b, (int)d.rt, X1); return; }
        bfi_w(b, X0, X1, pos, size);
        wr_gpr(b, (int)d.rt, X0); return;
    }
    g_unsupported = 1;
}

/* COP1 de precisión simple. Las conversiones W/S y cvt.s.w trabajan sobre los
 * bits crudos de f[], igual que el recompilado estático. */
static void emit_cop1(buf *b, ins d) {
    switch (d.rs) {
    case 0x00: /* mfc1 rt <- bits(f[fs]) */
        ldr_w_state(b, X0, OFF_F + (uint32_t)d.fs * 4); wr_gpr(b, (int)d.rt, X0); return;
    case 0x02: /* cfc1 */
        ldr_w_state(b, X0, OFF_FCR31); wr_gpr(b, (int)d.rt, X0); return;
    case 0x04: /* mtc1 f[fs] <- bits(rt) */
        ld_gpr_to(b, X0, (int)d.rt); str_w_state(b, X0, OFF_F + (uint32_t)d.fs * 4); return;
    case 0x06: /* ctc1 */
        ld_gpr_to(b, X0, (int)d.rt); str_w_state(b, X0, OFF_FCR31); return;
    case 0x10: { /* formato .s */
        uint32_t fs = OFF_F + (uint32_t)d.fs * 4, ft = OFF_F + (uint32_t)d.ft * 4;
        uint32_t fd = OFF_F + (uint32_t)d.fd * 4;
        switch (d.funct) {
        case 0x00: case 0x01: case 0x02: case 0x03:
            ldr_s_state(b, S0, fs); ldr_s_state(b, S1, ft);
            if (d.funct == 0x00) fadd_s(b, S2, S0, S1);
            else if (d.funct == 0x01) fsub_s(b, S2, S0, S1);
            else if (d.funct == 0x02) fmul_s(b, S2, S0, S1);
            else fdiv_s(b, S2, S0, S1);
            str_s_state(b, S2, fd); return;
        case 0x04: ldr_s_state(b, S0, fs); fsqrt_s(b, S1, S0); str_s_state(b, S1, fd); return;
        case 0x05: ldr_s_state(b, S0, fs); fabs_s (b, S1, S0); str_s_state(b, S1, fd); return;
        case 0x06: ldr_s_state(b, S0, fs); fmov_s (b, S1, S0); str_s_state(b, S1, fd); return;
        case 0x07: ldr_s_state(b, S0, fs); fneg_s (b, S1, S0); str_s_state(b, S1, fd); return;
        case 0x0D: case 0x24: /* trunc.w.s / cvt.w.s: bits enteros en f[fd] */
            ldr_s_state(b, S0, fs); fcvtzs_w_s(b, X0, S0);
            str_w_state(b, X0, fd); return;
        case 0x30: case 0x31: case 0x32: case 0x33:
        case 0x34: case 0x35: case 0x36: case 0x37:
        case 0x38: case 0x39: case 0x3A: case 0x3B:
        case 0x3C: case 0x3D: case 0x3E: case 0x3F: { /* c.cond.s */
            int cond;
            switch (d.funct & 7) {
            case 0: cond = 0x0; break;
            case 1: cond = 0; break;
            case 2: cond = 0x1; break;
            case 3: cond = 0; break;
            case 4: cond = 0xA; break;
            case 5: cond = 0; break;
            case 6: cond = 0xC; break;
            default: cond = 0; break;
            }
            if (d.funct == 0x30 || d.funct == 0x38) {
                ldr_w_state(b, X0, OFF_FCR31);
                mov_w_imm(b, X1, 0xFF7FFFFFu);
                and_w_reg(b, X0, X0, X1);
                str_w_state(b, X0, OFF_FCR31);
                return;
            }
            if (!cond) { g_unsupported = 1; return; }
            ldr_s_state(b, S0, fs); ldr_s_state(b, S1, ft);
            fcmp_s(b, S0, S1);
            cset_w(b, X16, cond);
            ldr_w_state(b, X0, OFF_FCR31);
            mov_w_imm(b, X1, 0xFF7FFFFFu);
            and_w_reg(b, X0, X0, X1);
            mov_w_imm(b, X1, 0x00800000u);
            cmp_w_imm(b, X16, 0);
            size_t skip; cbz_w(b, X16, &skip);
            orr_w_reg(b, X0, X0, X1);
            uint32_t imm = (uint32_t)((off(b) - skip) / 4) & 0x7FFFF;
            memcpy(b->p + skip, &(uint32_t){ 0x34000000u | (imm << 5) | (uint32_t)X16 }, 4);
            str_w_state(b, X0, OFF_FCR31);
            return;
        }
        default: break;
        }
        break;
    }
    case 0x14: /* .w: cvt.s.w */
        ldr_w_state(b, X0, OFF_F + (uint32_t)d.fs * 4);
        scvtf_s_w(b, S0, X0);
        str_s_state(b, S0, OFF_F + (uint32_t)d.fd * 4);
        return;
    default: break;
    }
    g_unsupported = 1;
}

static void emit_insn(buf *b, uint32_t w) {
    ins d = dec(w);
    if (w == 0) return;
    if (g_emit_vfpu && g_emit_vfpu->is(w)) {
        if (g_block_vfpu) { emit_vfpu_call(b, w); return; }
        g_unsupported = 1; return;
    }
    /* Todavía sin emisión nativa: que el bloque entero lo haga el intérprete
     * (que ya conoce estas formas), en vez de omitirlas. */
    if (d.op == 0 && (d.funct == 0x1D || d.funct == 0x2E || d.funct == 0x2F)) {
        g_unsupported = 1; return;
    }
    if (d.op == 0 && ((d.funct == 0x02 && d.rs == 1) || (d.funct == 0x06 && d.sa == 1))) {
        g_unsupported = 1; return;          /* rotr / rotrv */
    }
    switch (d.op) {
    case 0x1F: emit_special3(b, d); return;
    case 0x11: emit_cop1(b, d); return;
    case 0x31: /* lwc1 */
        load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) { rt_load(b, 0, 4, 0); fmov_s_w(b, S0, X0); }
        else ldr_s_mem(b, S0, X0);
        str_s_state(b, S0, OFF_F + (uint32_t)d.rt * 4);
        return;
    case 0x39: /* swc1 */
        ldr_s_state(b, S0, OFF_F + (uint32_t)d.rt * 4);
        load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) { fmov_w_s(b, X1, S0); rt_store_val(b, 4); }
        else str_s_mem(b, S0, X0);
        return;
    /* El recompilado estático no ejecuta estas (trap/no-op): mismo efecto. */
    case 0x2F: case 0x32: case 0x33: case 0x36: case 0x3A: case 0x3E: return; /* cache / VFPU mem */
    case 0x10: case 0x18: case 0x19: case 0x1A: case 0x1B: return;      /* COP0 */
    case 0x30: case 0x34: case 0x37: case 0x38: case 0x3C: return;      /* LL/LLD/LD/SC/SCD */
    /* COP2: mtv/mfv y la aritmética VFPU no se ejecutan (el recompilado los
     * manda a trap); no tirar el bloque entero al intérprete por esto. */
    case 0x12: return;
    case 0x0F: /* lui */
        if (host_of[d.rt] >= 0) mov_w_imm(b, host_of[d.rt], d.imm << 16);
        else { mov_w_imm(b, X0, d.imm << 16); wr_gpr(b, (int)d.rt, X0); }
        return;
    case 0x0D: { /* ori */
        mov_w_imm(b, X17, d.imm);
        if (host_of[d.rt] >= 0 && d.rt == d.rs) { orr_w_reg(b, host_of[d.rt], host_of[d.rt], X17); return; }
        ld_gpr_to(b, X0, (int)d.rs); orr_w_reg(b, X0, X0, X17); wr_gpr(b, (int)d.rt, X0); return;
    }
    case 0x0C: { /* andi */
        mov_w_imm(b, X17, d.imm);
        if (host_of[d.rt] >= 0 && d.rt == d.rs) { and_w_reg(b, host_of[d.rt], host_of[d.rt], X17); return; }
        ld_gpr_to(b, X0, (int)d.rs); and_w_reg(b, X0, X0, X17); wr_gpr(b, (int)d.rt, X0); return;
    }
    case 0x0E: { /* xori */
        mov_w_imm(b, X17, d.imm);
        if (host_of[d.rt] >= 0 && d.rt == d.rs) { eor_w_reg(b, host_of[d.rt], host_of[d.rt], X17); return; }
        ld_gpr_to(b, X0, (int)d.rs); eor_w_reg(b, X0, X0, X17); wr_gpr(b, (int)d.rt, X0); return;
    }
    case 0x09: { /* addiu */
        int32_t v = simm(d.imm);
        if (v >= 0) emit_addi(b, (int)d.rt, (int)d.rs, (uint32_t)v);
        else emit_subi(b, (int)d.rt, (int)d.rs, (uint32_t)(-v));
        return;
    }
    case 0x0B: { /* sltiu */
        ld_gpr_to(b, X0, (int)d.rs);
        const int32_t v = simm(d.imm);
        if (v >= 0 && v <= 4095) cmp_w_imm(b, X0, (uint32_t)v);
        else { mov_w_imm(b, X1, (uint32_t)v); cmp_w_reg(b, X0, X1); }
        cset_w(b, X16, 0x2);   /* lo (unsigned <) */
        wr_gpr(b, (int)d.rt, X16); return;
    }
    case 0x0A: { /* slti: cmp inm solo codifica 12 bits */
        ld_gpr_to(b, X0, (int)d.rs);
        const int32_t v = simm(d.imm);
        if (v >= 0 && v <= 4095) cmp_w_imm(b, X0, (uint32_t)v);
        else { mov_w_imm(b, X1, (uint32_t)v); cmp_w_reg(b, X0, X1); }
        cset_w(b, X16, 0xA);   /* lt: csinc con la inversa (ge) */
        wr_gpr(b, (int)d.rt, X16); return;
    }
    case 0x23: load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) rt_load(b, (int)d.rt, 4, 0);
        else { ldr_w_mem(b, X1, X0); wr_gpr(b, (int)d.rt, X1); }
        return;
    case 0x2B: load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) rt_store(b, (int)d.rt, 4);
        else { ld_gpr_to(b, X1, (int)d.rt); str_w_mem(b, X1, X0); }
        return;
    case 0x20: load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) rt_load(b, (int)d.rt, 1, 1);
        else { ldrb_mem(b, X1, X0, 1); wr_gpr(b, (int)d.rt, X1); }
        return;
    case 0x24: load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) rt_load(b, (int)d.rt, 1, 0);
        else { ldrb_mem(b, X1, X0, 0); wr_gpr(b, (int)d.rt, X1); }
        return;
    case 0x21: load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) rt_load(b, (int)d.rt, 2, 1);
        else { ldrh_mem(b, X1, X0, 1); wr_gpr(b, (int)d.rt, X1); }
        return;
    case 0x25: load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) rt_load(b, (int)d.rt, 2, 0);
        else { ldrh_mem(b, X1, X0, 0); wr_gpr(b, (int)d.rt, X1); }
        return;
    case 0x22: /* lwl */
        load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) { ld_gpr_to(b, X1, (int)d.rt); rt_call(b, (void *)g_mem.lwl); wr_gpr(b, (int)d.rt, X0); }
        else g_unsupported = 1;
        return;
    case 0x26: /* lwr */
        load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) { ld_gpr_to(b, X1, (int)d.rt); rt_call(b, (void *)g_mem.lwr); wr_gpr(b, (int)d.rt, X0); }
        else g_unsupported = 1;
        return;
    case 0x2A: /* swl */
        load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) { ld_gpr_to(b, X1, (int)d.rt); rt_call(b, (void *)g_mem.swl); }
        else g_unsupported = 1;
        return;
    case 0x2E: /* swr */
        load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) { ld_gpr_to(b, X1, (int)d.rt); rt_call(b, (void *)g_mem.swr); }
        else g_unsupported = 1;
        return;
    case 0x28: load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) rt_store(b, (int)d.rt, 1);
        else { ld_gpr_to(b, X1, (int)d.rt); strb_mem(b, X1, X0); }
        return;
    case 0x29: load_addr(b, (int)d.rs, simm(d.imm));
        if (g_runtime_mem) rt_store(b, (int)d.rt, 2);
        else { ld_gpr_to(b, X1, (int)d.rt); strh_mem(b, X1, X0); }
        return;
    case 0x00: break;
    default: break;
    }
    if (d.op == 0) {
        switch (d.funct) {
        case 0x21: case 0x20: emit_addsub(b, 0, (int)d.rd, (int)d.rs, (int)d.rt); return;
        case 0x23: case 0x22: emit_addsub(b, 1, (int)d.rd, (int)d.rs, (int)d.rt); return;
        case 0x24: case 0x25: case 0x26: case 0x27: { /* and/or/xor/nor */
            int op = d.funct == 0x24 ? 0 : d.funct == 0x25 ? 1 : d.funct == 0x26 ? 2 : 3;
            ld_gpr_to(b, X0, (int)d.rs); ld_gpr_to(b, X1, (int)d.rt);
            if (op == 0) and_w_reg(b, X0, X0, X1);
            else if (op == 1) orr_w_reg(b, X0, X0, X1);
            else if (op == 2) eor_w_reg(b, X0, X0, X1);
            else { orr_w_reg(b, X0, X0, X1); mov_w_imm(b, X1, 0xFFFFFFFFu); eor_w_reg(b, X0, X0, X1); }
            wr_gpr(b, (int)d.rd, X0); return;
        }
        case 0x2A: case 0x2B: { /* slt/sltu */
            ld_gpr_to(b, X0, (int)d.rs); ld_gpr_to(b, X1, (int)d.rt);
            cmp_w_reg(b, X0, X1);
            cset_w(b, X16, d.funct == 0x2A ? 0xA : 0x2);   /* lt / lo */
            wr_gpr(b, (int)d.rd, X16); return;
        }
        case 0x04: case 0x06: case 0x07: { /* sllv/srlv/srav */
            ld_gpr_to(b, X0, (int)d.rt); ld_gpr_to(b, X1, (int)d.rs);
            if (d.funct == 0x04) u32(b, 0x1AC02000u | ((uint32_t)X1 << 16) | ((uint32_t)X0 << 5) | (uint32_t)X0);
            else if (d.funct == 0x06) u32(b, 0x1AC02400u | ((uint32_t)X1 << 16) | ((uint32_t)X0 << 5) | (uint32_t)X0);
            else u32(b, 0x1AC02800u | ((uint32_t)X1 << 16) | ((uint32_t)X0 << 5) | (uint32_t)X0);
            wr_gpr(b, (int)d.rd, X0); return;
        }
        case 0x00: case 0x02: case 0x03: { /* sll/srl/sra */
            ld_gpr_to(b, X0, (int)d.rt);
            if (d.funct == 0x00) lsl_imm(b, X0, X0, (int)d.sa);
            else if (d.funct == 0x02) lsr_imm(b, X0, X0, (int)d.sa);
            else asr_imm(b, X0, X0, (int)d.sa);
            wr_gpr(b, (int)d.rd, X0); return;
        }
        case 0x18: case 0x19: { /* mult/multu */
            ld_gpr_to(b, X0, (int)d.rs); ld_gpr_to(b, X1, (int)d.rt);
            if (d.funct == 0x18) smull_x(b, X17, X0, X1); else umull_x(b, X17, X0, X1);
            str_w_state(b, X17, 140);            /* lo = w17 */
            lsr_x32(b, X0, X17);
            str_w_state(b, X0, 136);             /* hi */
            return;
        }
        case 0x1A: case 0x1B: { /* div/divu: dividir por cero deja HI/LO */
            ld_gpr_to(b, X0, (int)d.rs); ld_gpr_to(b, X1, (int)d.rt);
            cmp_w_imm(b, X1, 0);
            size_t skip; cbz_w(b, X1, &skip);
            if (d.funct == 0x1A) sdiv_w(b, X17, X0, X1); else udiv_w(b, X17, X0, X1);
            msub_w(b, X0, X17, X1, X0);
            str_w_state(b, X17, 140);
            str_w_state(b, X0, 136);
            uint32_t imm = (uint32_t)((off(b) - skip) / 4) & 0x7FFFF;
            memcpy(b->p + skip, &(uint32_t){ 0x34000000u | (imm << 5) | (uint32_t)X1 }, 4);
            return;
        }
        case 0x0A: case 0x0B: { /* movz/movn */
            ld_gpr_to(b, X0, (int)d.rs); ld_gpr_to(b, X1, (int)d.rt); ld_gpr_to(b, X16, (int)d.rd);
            cmp_w_imm(b, X1, 0);
            csel_w(b, X0, X0, X16, d.funct == 0x0A ? 0x0 : 0x1);
            wr_gpr(b, (int)d.rd, X0); return;
        }
        case 0x0D: case 0x0F: return;   /* break / sync: sin efecto */
        case 0x17: { /* clo */
            ld_gpr_to(b, X0, (int)d.rs); mov_w_imm(b, X1, 0xFFFFFFFFu);
            eor_w_reg(b, X0, X0, X1); clz_w(b, X1, X0); wr_gpr(b, (int)d.rd, X1); return;
        }
        case 0x16: /* clz */
            ld_gpr_to(b, X0, (int)d.rs); clz_w(b, X1, X0); wr_gpr(b, (int)d.rd, X1); return;
        case 0x2C: case 0x2D: { /* max/min (Allegrex) */
            ld_gpr_to(b, X0, (int)d.rs); ld_gpr_to(b, X1, (int)d.rt);
            cmp_w_reg(b, X0, X1);
            csel_w(b, X16, X0, X1, d.funct == 0x2C ? 0xC : 0xB);
            wr_gpr(b, (int)d.rd, X16); return;
        }
        case 0x10: /* mfhi */
            ldr_w_state(b, X0, 136); wr_gpr(b, (int)d.rd, X0); return;
        case 0x12: /* mflo */
            ldr_w_state(b, X0, 140); wr_gpr(b, (int)d.rd, X0); return;
        case 0x11: /* mthi */
            ld_gpr_to(b, X0, (int)d.rs); str_w_state(b, X0, 136); return;
        case 0x13: /* mtlo */
            ld_gpr_to(b, X0, (int)d.rs); str_w_state(b, X0, 140); return;
        }
    }
    g_unsupported = 1;
}

/* ---- programa y bloques ------------------------------------------------- */
typedef struct block { uint32_t pc; size_t len; uint8_t *code; struct block *next; int fallback; uint64_t hits; } block;
typedef struct { uint32_t addr; jit_hle_fn fn; } jit_hle;
struct jit_program { uint32_t *code; int nwords; uint32_t base; block *cache;
                     jit_hle hle[512]; int nhle; jit_hle_fn leaf_fn; int (*leaf_ok)(uint32_t);
                     block **map;
                     uint8_t *arena; size_t arena_cap, arena_used;
                     int owns_code, runtime_mem; jit_mem_ops mem;
                     const jit_vfpu_ops *vfpu; };

static void count_regs(jit_program *p, int start, uint32_t *count) {
    memset(count, 0, 32 * sizeof *count);
    for (int i = start; i < p->nwords; i++) {
        ins d = dec(p->code[i]);
        if (d.rs && d.rs < 32) count[d.rs]++;
        if (d.rt && d.rt < 32) count[d.rt]++;
        if (d.rd && d.rd < 32) count[d.rd]++;
        if (is_control(d)) return;
    }
}
static void choose_regs(uint32_t *count) {
    /* Bloque con VFPU: el ayudante psp_vfpu_exec lee y escribe st->r, y la ABI
     * solo garantiza los callee-saved. Se cachean únicamente x19..x23 (runtime)
     * o x19..x25 (banco), y los operandos GPR del VFPU se vuelcan/recargan
     * alrededor de la llamada. */
    int n = g_block_vfpu ? (g_runtime_mem ? 5 : 7) : (g_runtime_mem ? 18 : 20);
    for (int i = 0; i < 32; i++) host_of[i] = -1;
    for (int k = 0; k < 20; k++) pool_used[k] = 0;
    for (int k = 0; k < n; k++) {
        int best = -1; uint32_t bv = 0;
        for (int m = 1; m < 32; m++) {
            if (host_of[m] >= 0) continue;
            if (count[m] > bv) { bv = count[m]; best = m; }
        }
        if (best < 0 || bv == 0) break;
        host_of[best] = g_runtime_mem ? RT_POOL[k] : POOL[k];
        pool_used[k] = 1;
    }
}
/* Salvaguarda/restauración de x19..x28 con un marco fijo de 96 bytes. */
static void prologue(buf *b) {
    u32(b, 0xD1000000u | (96u << 10) | (31u << 5) | 31u);   /* sub sp, sp, #96 */
    u32(b, 0xA9000000u | (0u << 15) | (20u << 10) | (31u << 5) | 19u);  /* stp x19,x20,[sp] */
    u32(b, 0xA9000000u | (2u << 15) | (22u << 10) | (31u << 5) | 21u);  /* stp x21,x22,[sp,#16] */
    u32(b, 0xA9000000u | (4u << 15) | (24u << 10) | (31u << 5) | 23u);  /* stp x23,x24,[sp,#32] */
    u32(b, 0xF9000000u | (6u << 10) | (31u << 5) | 25u);                /* str x25,[sp,#48] */
    u32(b, 0xA9000000u | (7u << 15) | (27u << 10) | (31u << 5) | 26u);  /* stp x26,x27,[sp,#56] */
    u32(b, 0xF9000000u | (9u << 10) | (31u << 5) | 28u);                /* str x28,[sp,#72] */
    u32(b, 0xF9000000u | (10u << 10) | (31u << 5) | 29u);               /* str x29,[sp,#80] */
    u32(b, 0xAA0003FCu);                                                /* mov x28, x0 */
    u32(b, 0xF9400000u | (16u << 10) | (0u << 5) | 27u);                /* ldr x27, [x0,#128] */
    if (g_runtime_mem) {
        /* x27 = RAM del invitado; x24 = su base; x25 = último desplazamiento
         * seguro para 4 bytes (así toda carga de 1/2/4 bytes cabe). */
        mov_x_imm64(b, X27, (uint64_t)(uintptr_t)g_mem.ram);
        mov_w_imm(b, X24, g_mem.ram_base);
        mov_w_imm(b, X25, g_mem.ram_size - 4);
    }
}
static void epilogue(buf *b) {
    u32(b, 0xA9400000u | (0u << 15) | (20u << 10) | (31u << 5) | 19u);  /* ldp x19,x20,[sp] */
    u32(b, 0xA9400000u | (2u << 15) | (22u << 10) | (31u << 5) | 21u);
    u32(b, 0xA9400000u | (4u << 15) | (24u << 10) | (31u << 5) | 23u);
    u32(b, 0xF9400000u | (6u << 10) | (31u << 5) | 25u);                /* ldr x25,[sp,#48] */
    u32(b, 0xA9400000u | (7u << 15) | (27u << 10) | (31u << 5) | 26u);  /* ldp x26,x27,[sp,#56] */
    u32(b, 0xF9400000u | (9u << 10) | (31u << 5) | 28u);                /* ldr x28,[sp,#72] */
    u32(b, 0xF9400000u | (10u << 10) | (31u << 5) | 29u);               /* ldr x29,[sp,#80] */
    u32(b, 0x91000000u | (96u << 10) | (31u << 5) | 31u);               /* add sp, sp, #96 */
    ret_(b);
}

static size_t g_start_off;

static jit_hle_fn hle_find(jit_program *p, uint32_t addr) {
    for (int k = 0; k < p->nhle; k++) if (p->hle[k].addr == addr) return p->hle[k].fn;
    if (p->leaf_fn && p->leaf_ok && addr >= p->base) {
        uint32_t i = (addr - p->base) / 4;
        if ((addr - p->base) % 4 == 0 && i + 1 < (uint32_t)p->nwords &&
            p->code[i] == 0x03E00008u && p->code[i + 1] == 0 &&
            p->leaf_ok(addr))
            return p->leaf_fn;
    }
    return NULL;
}
void jit_program_set_leaf_hle(jit_program *p, jit_hle_fn fn) { p->leaf_fn = fn; }
void jit_program_set_leaf_predicate(jit_program *p, int (*is_fn)(uint32_t)) { p->leaf_ok = is_fn; }
void jit_program_add_hle(jit_program *p, uint32_t addr, jit_hle_fn fn) {
    if (p->nhle < 512) { p->hle[p->nhle].addr = addr; p->hle[p->nhle].fn = fn; p->nhle++; }
}

/* `jal` a una llamada del sistema: delay slot, volcar el caché al estado,
 * llamar al anfitrión y recargar; sigue en pc+8 dentro del mismo bloque. */
static void emit_hle(buf *b, jit_program *p, int i, jit_hle_fn fn) {
    uint32_t br = p->base + (uint32_t)i * 4;
    uint32_t fall = br + 8;
    uint32_t target = dec(p->code[i]).target << 2;
    uint32_t slot = (i + 1 < p->nwords) ? p->code[i + 1] : 0;
    mov_w_imm(b, X0, fall); wr_gpr(b, 31, X0);
    emit_insn(b, slot);
    for (int m = 1; m < 32; m++) if (host_of[m] >= 0) str_w_state(b, host_of[m], (uint32_t)m * 4);
    mov_x_reg(b, X0, X28);
    mov_w_imm(b, X1, target);
    mov_x_reg(b, 26, 30);
    mov_x_imm64(b, X17, (uint64_t)(uintptr_t)fn);
    blr_x(b, X17);
    mov_x_reg(b, 30, 26);
    for (int m = 1; m < 32; m++) if (host_of[m] >= 0) ldr_w_state(b, host_of[m], (uint32_t)m * 4);
}

static void emit_transfer(buf *b, jit_program *p, int i, int start) {
    uint32_t w = p->code[i];
    ins d = dec(w);
    uint32_t br = p->base + (uint32_t)i * 4;
    uint32_t fall = br + 8;
    uint32_t target = br + 4 + (uint32_t)(simm(w) * 4);
    uint32_t slot = (i + 1 < p->nwords) ? p->code[i + 1] : 0;
    int chained = (target == p->base + (uint32_t)start * 4);
    if (d.op == 0x02 || d.op == 0x03) target = d.target << 2;

    if (d.op == 0 && (d.funct == F_JR || d.funct == 0x09)) {
        ld_gpr_to(b, X29, (int)d.rs);
        if (d.funct == 0x09) { mov_w_imm(b, X0, fall); wr_gpr(b, (int)d.rd, X0); }
        emit_insn(b, slot);
        mov_w_reg(b, X0, X29);
        return;
    }
    if (d.op == 0x02) { /* j */
        emit_insn(b, slot);
        if (target == p->base + (uint32_t)start * 4) {
            size_t at; b_rel(b, &at);
            uint32_t imm = (uint32_t)((g_start_off - at) / 4) & 0x3FFFFFF;
            memcpy(b->p + at, &(uint32_t){ 0x14000000u | imm }, 4);
        } else mov_w_imm(b, X0, target);
        return;
    }
    if (d.op == 0x03) { /* jal */
        mov_w_imm(b, X0, fall); wr_gpr(b, 31, X0);
        emit_insn(b, slot);
        mov_w_imm(b, X0, target);
        return;
    }
    /* condicional, incluidas las variantes "likely" (0x14..0x17 y las ...l de
     * REGIMM): si no se toma, el delay slot NO se ejecuta. */
    const int likely = (d.op >= 0x14 && d.op <= 0x17) ||
                       (d.op == 0x01 && (d.rt == 2 || d.rt == 3 || d.rt == 18 || d.rt == 19)) ||
                       (d.op == 0x11 && d.rs == 0x08 && (d.rt & 2)) ||   /* bc1fl/bc1tl */
                       (d.op == 0x12 && d.rs == 0x08 && (d.rt & 2));     /* bvfl/bvtl */
    const int link = (d.op == 0x01 && d.rt >= 16);
    if (d.op == 0x11 && d.rs == 0x08) {          /* bc1f/bc1t */
        ldr_w_state(b, X0, OFF_FCR31);
        mov_w_imm(b, X1, 1u << 23);
        tst_w_reg(b, X0, X1);
        cset_w(b, X29, (d.rt & 1) ? 0x0 : 0x1);
    } else if (d.op == 0x12 && d.rs == 0x08) {   /* bvf/bvt: rama según vfpu_cc */
        ldr_w_state(b, X0, OFF_VFPU_CC);
        cmp_w_imm(b, X0, 0);
        cset_w(b, X29, (d.rt & 1) ? 0x0 : 0x1);  /* bvt: ne; bvf: eq */
    } else if (d.op == 0x01) {                   /* bltz/bgez y ...l/...al */
        ld_gpr_to(b, X0, (int)d.rs);
        cmp_w_imm(b, X0, 0);
        if ((d.rt & 1) == 0) cset_w(b, X29, 0xA);   /* bltz: lt */
        else cset_w(b, X29, 0xB);                   /* bgez: ge */
    } else if ((d.op & 3) <= 1) {                /* beq/bne */
        ld_gpr_to(b, X0, (int)d.rs); ld_gpr_to(b, X1, (int)d.rt);
        cmp_w_reg(b, X0, X1);
        cset_w(b, X29, (d.op & 1) == 0 ? 1 : 0);    /* beq: eq; bne: ne */
    } else {                                     /* blez/bgtz */
        ld_gpr_to(b, X0, (int)d.rs);
        cmp_w_imm(b, X0, 0);
        if ((d.op & 3) == 2) cset_w(b, X29, 0xC);   /* le: inversa gt */
        else cset_w(b, X29, 0xD);                   /* gt: inversa le */
    }
    /* Las formas *AL escriben $ra aunque no se tomen, antes del delay slot. */
    if (link) { mov_w_imm(b, X0, fall); wr_gpr(b, 31, X0); }
    if (likely) {
        size_t nt; cbz_w(b, X29, &nt);           /* no tomada: salta el slot */
        emit_insn(b, slot);
        if (chained) {
            size_t at; b_here(b, &at);
            uint32_t imm = (uint32_t)((g_start_off - at) / 4) & 0x3FFFFFF;
            memcpy(b->p + at, &(uint32_t){ 0x14000000u | imm }, 4);
            fix_cbz_w(b, nt, off(b), X29);
            mov_w_imm(b, X0, br + 8);            /* no tomada: sale */
        } else {
            mov_w_imm(b, X0, target);
            size_t over; b_here(b, &over);
            fix_cbz_w(b, nt, off(b), X29);
            mov_w_imm(b, X0, br + 8);
            fix_b(b, over, off(b));
        }
        return;
    }
    emit_insn(b, slot);
    if (chained) {
        size_t at; cbnz_w(b, X29, &at);
        uint32_t imm = (uint32_t)((g_start_off - at) / 4) & 0x7FFFF;
        uint32_t insn = 0x35000000u | (imm << 5) | (uint32_t)X29;
        memcpy(b->p + at, &insn, 4);
        mov_w_imm(b, X0, fall);                 /* no tomada: sale */
        return;
    }
    mov_w_imm(b, X0, fall);
    size_t at; cbz_w(b, X29, &at);
    mov_w_imm(b, X0, target);
    uint32_t imm = (uint32_t)((off(b) - at) / 4) & 0x7FFFF;
    uint32_t insn = 0x34000000u | (imm << 5) | (uint32_t)X29;
    memcpy(b->p + at, &insn, 4);
}

/* Hoja minúscula: función que solo hace unas pocas instrucciones y termina en
 * `jr $ra`, sin pila, sin llamadas y sin tocar $ra/$sp. El motor tiene getters
 * así llamados millones de veces; en línea se ahorra el despacho, el prólogo y
 * el epílogo de la llamada. Devuelve el cuerpo [lo,hi] y el delay slot del jr,
 * que hay que emitir; el `jr` mismo se omite. */
static int tiny_leaf(jit_program *p, uint32_t target, int *lo, int *hi, int *slot) {
    if (target < p->base) return 0;
    const uint32_t off = target - p->base;
    if (off % 4) return 0;
    const int k = (int)(off / 4);
    if (k < 0 || k >= p->nwords) return 0;
    int jr = -1;
    for (int i = k; i < k + 16 && i < p->nwords; i++) {
        ins d = dec(p->code[i]);
        if (d.op == 0 && d.funct == F_JR && d.rs == 31) { jr = i; break; }
        if (is_control(d)) return 0;
        if (d.op == 0x03 || d.op == 0x02) return 0;   /* jal/j dentro de la hoja */
        if (d.rs == 31 || d.rt == 31 || d.rd == 31) return 0;   /* $ra */
        if (d.rs == 29 || d.rt == 29 || d.rd == 29) return 0;   /* $sp */
    }
    if (jr < 0 || jr + 1 >= p->nwords) return 0;
    ins ds = dec(p->code[jr + 1]);
    if (is_control(ds)) return 0;
    if (ds.rs == 31 || ds.rt == 31 || ds.rd == 31) return 0;
    if (ds.rs == 29 || ds.rt == 29 || ds.rd == 29) return 0;
    *lo = k; *hi = jr - 1; *slot = jr + 1;
    return 1;
}

static block *compile_block_nolock(jit_program *p, uint32_t pc) {
    uint32_t count[32];
    int start = (int)((pc - p->base) / 4);
    g_runtime_mem = p->runtime_mem;
    g_mem = p->mem;
    g_emit_vfpu = p->vfpu;
    g_block_vfpu = 0;
    if (g_emit_vfpu) {
        for (int i = start; i >= 0 && i < p->nwords; i++) {
            if (g_emit_vfpu->is(p->code[i])) { g_block_vfpu = 1; break; }
            if (is_control(dec(p->code[i]))) break;
        }
    }
    count_regs(p, start, count);
    choose_regs(count);
    g_unsupported = 0;

    buf b = {0};
    prologue(&b);
    for (int m = 1; m < 32; m++) if (host_of[m] >= 0) ldr_w_state(&b, host_of[m], (uint32_t)m * 4);
    g_start_off = off(&b);                       /* aquí vuelve una rama encadenada */

    for (int i = start; ; ) {
        if (i < 0 || i >= p->nwords) { mov_w_imm(&b, X0, 0); break; }
        ins d = dec(p->code[i]);
        if (d.op == 0x03) {
            jit_hle_fn fn = hle_find(p, d.target << 2);
            if (fn) { emit_hle(&b, p, i, fn); i += 2; continue; }
            int lo, hi, slot;
            if (tiny_leaf(p, d.target << 2, &lo, &hi, &slot)) {
                /* Igual que un jal normal: $ra = retorno antes del delay slot. */
                mov_w_imm(&b, X0, p->base + (uint32_t)(i + 2) * 4);
                wr_gpr(&b, 31, X0);
                emit_insn(&b, p->code[i + 1]);       /* delay slot del jal */
                for (int k = lo; k <= hi; k++) emit_insn(&b, p->code[k]);
                emit_insn(&b, p->code[slot]);        /* delay slot del jr */
                i += 2;
                continue;
            }
        }
        if (is_control(d)) { emit_transfer(&b, p, i, start); break; }
        emit_insn(&b, p->code[i]);
        i++;
    }
    for (int m = 1; m < 32; m++) if (host_of[m] >= 0) str_w_state(&b, host_of[m], (uint32_t)m * 4);
    epilogue(&b);
    if (getenv("JIT_INTERP")) g_unsupported = 1;   /* depuración: todo interpretado */

    block *blk = calloc(1, sizeof *blk);
    if (!blk) exit(1);
    blk->pc = pc; blk->len = b.n;
    if (g_unsupported) {
        /* El bloque no se puede compilar: se interpretará entero y el JIT sigue
         * en el siguiente. */
        blk->fallback = 1;
        blk->len = 0;
        blk->code = NULL;
        free(b.p);
        blk->next = p->cache; p->cache = blk;
        { uint32_t ix = (pc - p->base) / 4; if (ix < (uint32_t)p->nwords) p->map[ix] = blk; }
        return blk;
    }
    /* Arena única de código: un mmap por bloque es un syscall por bloque y en
     * el arranque se compilan miles; en la consola eso se nota. */
    if (!p->arena) {
        p->arena_cap = 64u << 20;
        p->arena = mmap(NULL, p->arena_cap, PROT_READ | PROT_WRITE | PROT_EXEC,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p->arena == MAP_FAILED) { p->arena = NULL; p->arena_cap = 0; }
    }
    const size_t need = (b.n + 15u) & ~(size_t)15u;
    if (!p->arena || p->arena_used + need > p->arena_cap) {
        /* Sin sitio: este bloque se interpreta (correcto, solo más lento). */
        blk->fallback = 1; blk->len = 0; blk->code = NULL; free(b.p);
        blk->next = p->cache; p->cache = blk;
        { uint32_t ix = (pc - p->base) / 4; if (ix < (uint32_t)p->nwords) p->map[ix] = blk; }
        return blk;
    }
    blk->code = p->arena + p->arena_used;
    p->arena_used += need;
    memcpy(blk->code, b.p, b.n);
    if (getenv("JIT_DUMP")) {
        static int ndump;
        char path[96];
        snprintf(path, sizeof path, "/tmp/opencode/jit_%02d_%08X.bin", ndump++, pc);
        FILE *df = fopen(path, "wb");
        if (df) { fwrite(blk->code, 1, b.n, df); fclose(df); }
    }
    __builtin___clear_cache((char *)blk->code, (char *)blk->code + b.n);
    free(b.p);
    blk->next = p->cache; p->cache = blk;
    { uint32_t ix = (pc - p->base) / 4; if (ix < (uint32_t)p->nwords) p->map[ix] = blk; }
    return blk;
}

/* El hilo de la GE entrega callbacks al invitado y puede necesitar compilar un
 * bloque mientras el hilo del invitado compila otro: los globales del emisor
 * (host_of, g_mem, g_start_off) no son reentrantes. */
static block *compile_block(jit_program *p, uint32_t pc) {
    while (__atomic_test_and_set(&g_compile_busy, __ATOMIC_ACQUIRE)) sched_yield();
    block *b = compile_block_nolock(p, pc);
    __atomic_clear(&g_compile_busy, __ATOMIC_RELEASE);
    return b;
}

jit_program *jit_program_new(const uint32_t *code, int nwords, uint32_t base) {
    jit_program *p = calloc(1, sizeof *p);
    p->code = malloc((size_t)nwords * 4);
    memcpy(p->code, code, (size_t)nwords * 4);
    p->nwords = nwords; p->base = base; p->owns_code = 1;
    p->map = calloc((size_t)nwords, sizeof *p->map);
    return p;
}
jit_program *jit_program_new_ref(const uint32_t *code, int nwords, uint32_t base) {
    jit_program *p = calloc(1, sizeof *p);
    p->code = (uint32_t *)(uintptr_t)code;
    p->nwords = nwords; p->base = base; p->owns_code = 0;
    p->map = calloc((size_t)nwords, sizeof *p->map);
    return p;
}
void jit_program_set_memory(jit_program *p, const jit_mem_ops *ops) {
    if (ops) { p->mem = *ops; p->runtime_mem = 1; }
    else p->runtime_mem = 0;
}
void jit_program_set_vfpu(jit_program *p, const jit_vfpu_ops *ops) {
    p->vfpu = ops;
}

/* Diagnóstico: bloques más ejecutados. El PC señala la función caliente; la
 * marca "(interp)" dice si ese bloque se está interpretando. */
void jit_program_hot(jit_program *p, FILE *out, int n) {
    if (!p || !out) return;
    if (n > 16) n = 16;
    struct { uint32_t pc; uint64_t hits; int fb; } top[16];
    int nt = 0;
    for (block *b = p->cache; b; b = b->next) {
        if (!b->hits) continue;
        int k;
        if (nt < n) k = nt++;
        else {
            int m = 0;
            for (int i = 1; i < nt; i++) if (top[i].hits < top[m].hits) m = i;
            if (b->hits <= top[m].hits) continue;
            k = m;
        }
        top[k].pc = b->pc; top[k].hits = b->hits; top[k].fb = b->fallback;
    }
    for (int i = 0; i < nt; i++)
        for (int j = i + 1; j < nt; j++)
            if (top[j].hits > top[i].hits) {
                typeof(top[0]) t = top[i]; top[i] = top[j]; top[j] = t;
            }
    fprintf(out, "[jit] disp %llu nat %llu fb %llu vfpu %llu hle %llu\n",
            (unsigned long long)g_jit_dispatch, (unsigned long long)g_jit_native,
            (unsigned long long)g_jit_fallback, (unsigned long long)g_jit_vfpu,
            (unsigned long long)g_jit_hle);
    for (int i = 0; i < nt; i++)
        fprintf(out, "  %08X %llu%s\n", top[i].pc, (unsigned long long)top[i].hits,
                top[i].fb ? " (interp)" : "");
}
void jit_program_free(jit_program *p) {
    if (!p) return;
    long pg = sysconf(_SC_PAGESIZE);
    for (block *b = p->cache; b; ) {
        block *n = b->next;
        free(b);
        b = n;
    }
    if (p->owns_code) free(p->code);
    free(p->map);
    if (p->arena) munmap(p->arena, p->arena_cap);
    free(p);
}
static void exec1(jit_state *st, uint32_t w);
static jit_mem_ops g_exec_mem;
static int g_exec_runtime;

/* Acceso a memoria del intérprete: plano en el banco, o las mismas funciones
 * del puente en el runtime, para que el repli sea idéntico al JIT. */
static uint32_t x_load(jit_state *st, uint32_t a, int size, int sign) {
    if (g_exec_runtime) {
        if (size == 4) return g_exec_mem.ld32(a);
        if (size == 1) return sign ? g_exec_mem.ld8s(a) : g_exec_mem.ld8u(a);
        return sign ? g_exec_mem.ld16s(a) : g_exec_mem.ld16u(a);
    }
    if (size == 4) { uint32_t v; memcpy(&v, st->mem + a, 4); return v; }
    if (size == 1) return sign ? (uint32_t)(int32_t)(int8_t)st->mem[a] : st->mem[a];
    uint16_t v; memcpy(&v, st->mem + a, 2);
    return sign ? (uint32_t)(int32_t)(int16_t)v : v;
}
static void x_store(jit_state *st, uint32_t a, int size, uint32_t v) {
    if (g_exec_runtime) {
        if (size == 4) g_exec_mem.st32(a, v);
        else if (size == 1) g_exec_mem.st8(a, v);
        else g_exec_mem.st16(a, v);
        return;
    }
    if (size == 4) memcpy(st->mem + a, &v, 4);
    else if (size == 1) st->mem[a] = (uint8_t)v;
    else { uint16_t h = (uint16_t)v; memcpy(st->mem + a, &h, 2); }
}

/* COP1 del intérprete: mismas definiciones que recomp_rt.h (bits crudos,
 * sqrt por Newton y comparaciones con NaN explícito). */
static float f_bits(uint32_t b) { union { uint32_t u; float f; } c; c.u = b; return c.f; }
static uint32_t f_raw(float f) { union { uint32_t u; float f; } c; c.f = f; return c.u; }
static float f_abs(float v) { return v < 0.0f ? -v : v; }
static float f_sqrt(float v) {
    if (v <= 0.0f) return 0.0f;
    float g = v;
    for (int i = 0; i < 24; i++) g = 0.5f * (g + v / g);
    return g;
}
static uint32_t clz32(uint32_t v) { uint32_t n = 0; if (!v) return 32; while (!(v & 0x80000000u)) { v <<= 1; n++; } return n; }
static uint32_t bitrev32(uint32_t v) {
    v = ((v & 0x55555555u) << 1) | ((v >> 1) & 0x55555555u);
    v = ((v & 0x33333333u) << 2) | ((v >> 2) & 0x33333333u);
    v = ((v & 0x0F0F0F0Fu) << 4) | ((v >> 4) & 0x0F0F0F0Fu);
    v = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
    return (v << 16) | (v >> 16);
}
static uint32_t ext32(uint32_t v, uint32_t pos, uint32_t size) {
    if (size == 0 || size > 32) return 0;
    if (size == 32) return v >> pos;
    return (v >> pos) & ((1u << size) - 1);
}
static uint32_t ins32(uint32_t dst, uint32_t src, uint32_t pos, uint32_t size) {
    if (size == 0 || size > 32) return dst;
    uint32_t mask = (size == 32) ? 0xFFFFFFFFu : (((1u << size) - 1) << pos);
    return (dst & ~mask) | ((src << pos) & mask);
}
static int f_cmp(unsigned cond, float a, float b) {
    const int unordered = (a != a) || (b != b);
    switch (cond & 0xF) {
    case 0x0: case 0x8: return 0;
    case 0x1: case 0x9: return unordered;
    case 0x2: case 0xA: return !unordered && a == b;
    case 0x3: case 0xB: return unordered || a == b;
    case 0x4: case 0xC: return !unordered && a <  b;
    case 0x5: case 0xD: return unordered || a <  b;
    case 0x6: case 0xE: return !unordered && a <= b;
    default:            return unordered || a <= b;
    }
}


static uint32_t interpret_block(jit_program *p, jit_state *st, uint32_t pc) {
    g_exec_runtime = p->runtime_mem;
    g_exec_mem = p->mem;
    g_exec_vfpu = p->vfpu;
    while (pc) {
        if (pc < p->base || pc >= p->base + (uint32_t)p->nwords * 4) return 0;
        int i = (int)((pc - p->base) / 4);
        uint32_t w = p->code[i];
        ins d = dec(w);
        if (!is_control(d)) { exec1(st, w); pc += 4; continue; }
        uint32_t fall = pc + 8;
        uint32_t target = pc + 4 + (uint32_t)(simm(w) * 4);
        if (d.op == 0x02 || d.op == 0x03) target = d.target << 2;
        uint32_t slot = (i + 1 < p->nwords) ? p->code[i + 1] : 0;
        jit_hle_fn hf = (d.op == 0x03) ? hle_find(p, d.target << 2) : NULL;
        if (hf) { st->r[31] = fall; exec1(st, slot); hf(st, d.target << 2); return fall; }
        const int likely = (d.op >= 0x14 && d.op <= 0x17) ||
                           (d.op == 0x01 && (d.rt == 2 || d.rt == 3 || d.rt == 18 || d.rt == 19)) ||
                           (d.op == 0x11 && d.rs == 0x08 && (d.rt & 2)) ||   /* bc1fl/bc1tl */
                           (d.op == 0x12 && d.rs == 0x08 && (d.rt & 2));     /* bvfl/bvtl */
        const int link = (d.op == 0x01 && d.rt >= 16);
        int taken = 0;
        if (d.op == 0x04 || d.op == 0x14) taken = st->r[d.rs] == st->r[d.rt];
        else if (d.op == 0x05 || d.op == 0x15) taken = st->r[d.rs] != st->r[d.rt];
        else if (d.op == 0x06 || d.op == 0x16) taken = (int32_t)st->r[d.rs] <= 0;
        else if (d.op == 0x07 || d.op == 0x17) taken = (int32_t)st->r[d.rs] > 0;
        else if (d.op == 0x01) taken = ((d.rt & 1) == 0) ? ((int32_t)st->r[d.rs] < 0) : ((int32_t)st->r[d.rs] >= 0);
        else if (d.op == 0x11 && d.rs == 0x08) {
            const int c = (st->fcr31 >> 23) & 1;
            taken = (d.rt & 1) ? c : !c;
        }
        else if (d.op == 0x12 && d.rs == 0x08) {
            const int c = st->vfpu_cc != 0;
            taken = (d.rt & 1) ? c : !c;
        }
        uint32_t jt = (d.op == 0 && (d.funct == F_JR || d.funct == 0x09)) ? st->r[d.rs] : 0;
        if (d.op == 0x03 || link) st->r[31] = fall;
        if (d.op == 0 && d.funct == 0x09 && d.rd) st->r[d.rd] = fall;
        if (likely && !taken) return pc + 8;
        exec1(st, slot);
        if (d.op == 0x03 || d.op == 0x02) return target;
        if (d.op == 0 && (d.funct == F_JR || d.funct == 0x09)) return jt;
        return taken ? target : fall;
    }
    return 0;
}

uint32_t jit_run(jit_program *p, jit_state *st, uint32_t pc) {
    while (pc) {
        if (pc < p->base || pc >= p->base + (uint32_t)p->nwords * 4) return 0;
        /* Un salto indirecto a un stub de importación no pasó por `jal`: se
         * trata como la hoja que es y se vuelve a $ra. */
        jit_hle_fn hf = hle_find(p, pc);
        if (hf) {
            uint32_t ra = st->r[31];
            hf(st, pc);
            pc = st->r[31] ? st->r[31] : ra;
            continue;
        }
        const uint32_t bix = (pc - p->base) / 4;
        block *b = bix < (uint32_t)p->nwords ? p->map[bix] : NULL;
        if (!b) b = compile_block(p, pc);
        g_jit_dispatch++;
        b->hits++;
        if (b->fallback) { g_jit_fallback++; pc = interpret_block(p, st, pc); continue; }
        g_jit_native++;
        uint32_t (*fn)(jit_state *) = (uint32_t (*)(jit_state *))(void *)b->code;
        pc = fn(st);
    }
    return 0;
}

/* ---- intérprete de referencia ------------------------------------------- */
static void exec1_raw(jit_state *st, uint32_t w) {
    if (w == 0) return;
    if (g_exec_vfpu && g_exec_vfpu->is(w)) { g_exec_vfpu->exec(st, w); return; }
    ins d = dec(w);
    switch (d.op) {
    case 0x1F: { /* SPECIAL3 */
        if (d.funct == 0x20) { /* BSHFL */
            switch (d.sa) {
            case 0x02: st->r[d.rd] = ((st->r[d.rt] & 0x00FF00FFu) << 8) | ((st->r[d.rt] & 0xFF00FF00u) >> 8); return;
            case 0x10: st->r[d.rd] = (uint32_t)(int32_t)(int8_t)st->r[d.rt]; return;
            case 0x14: st->r[d.rd] = bitrev32(st->r[d.rt]); return;
            case 0x18: st->r[d.rd] = (uint32_t)(int32_t)(int16_t)st->r[d.rt]; return;
            }
            return;
        }
        if (d.funct == 0x00) { st->r[d.rt] = ext32(st->r[d.rs], d.sa, (d.rd & 31) + 1); return; }
        if (d.funct == 0x04) { st->r[d.rt] = ins32(st->r[d.rt], st->r[d.rs], d.sa, (d.rd & 31) - d.sa + 1); return; }
        return;
    }
    case 0x11: /* COP1 */
        switch (d.rs) {
        case 0x00: st->r[d.rt] = f_raw(st->f[d.fs]); return;
        case 0x02: st->r[d.rt] = st->fcr31; return;
        case 0x04: st->f[d.fs] = f_bits(st->r[d.rt]); return;
        case 0x06: st->fcr31 = st->r[d.rt]; return;
        case 0x10:
            switch (d.funct) {
            case 0x00: st->f[d.fd] = st->f[d.fs] + st->f[d.ft]; return;
            case 0x01: st->f[d.fd] = st->f[d.fs] - st->f[d.ft]; return;
            case 0x02: st->f[d.fd] = st->f[d.fs] * st->f[d.ft]; return;
            case 0x03: st->f[d.fd] = st->f[d.fs] / st->f[d.ft]; return;
            case 0x04: st->f[d.fd] = f_sqrt(st->f[d.fs]); return;
            case 0x05: st->f[d.fd] = f_abs(st->f[d.fs]); return;
            case 0x06: st->f[d.fd] = st->f[d.fs]; return;
            case 0x07: st->f[d.fd] = -st->f[d.fs]; return;
            case 0x0C: case 0x0D: case 0x0E: case 0x0F: case 0x24:
                st->f[d.fd] = f_bits((uint32_t)(int32_t)st->f[d.fs]); return;
            default:
                if ((d.funct & 0x30) == 0x30) {
                    uint32_t c = (uint32_t)f_cmp(d.funct & 0xF, st->f[d.fs], st->f[d.ft]);
                    st->fcr31 = (st->fcr31 & ~(1u << 23)) | (c << 23);
                }
                return;
            }
        case 0x14:
            if (d.funct == 0x20) st->f[d.fd] = (float)(int32_t)f_raw(st->f[d.fs]);
            return;
        }
        return;
    case 0x31: st->f[d.rt] = f_bits(x_load(st, st->r[d.rs] + (uint32_t)simm(d.imm), 4, 0)); return;
    case 0x39: x_store(st, st->r[d.rs] + (uint32_t)simm(d.imm), 4, f_raw(st->f[d.rt])); return;
    case 0x0F: st->r[d.rt] = d.imm << 16; return;
    case 0x0D: st->r[d.rt] = st->r[d.rs] | d.imm; return;
    case 0x0C: st->r[d.rt] = st->r[d.rs] & d.imm; return;
    case 0x0E: st->r[d.rt] = st->r[d.rs] ^ d.imm; return;
    case 0x09: case 0x08: st->r[d.rt] = st->r[d.rs] + (uint32_t)simm(d.imm); return;
    case 0x0A: st->r[d.rt] = (int32_t)st->r[d.rs] < simm(d.imm) ? 1 : 0; return;
    case 0x0B: st->r[d.rt] = st->r[d.rs] < (uint32_t)simm(d.imm) ? 1 : 0; return;
    case 0x23: st->r[d.rt] = x_load(st, st->r[d.rs] + (uint32_t)simm(d.imm), 4, 0); return;
    case 0x2B: x_store(st, st->r[d.rs] + (uint32_t)simm(d.imm), 4, st->r[d.rt]); return;
    case 0x20: st->r[d.rt] = x_load(st, st->r[d.rs] + (uint32_t)simm(d.imm), 1, 1); return;
    case 0x24: st->r[d.rt] = x_load(st, st->r[d.rs] + (uint32_t)simm(d.imm), 1, 0); return;
    case 0x21: st->r[d.rt] = x_load(st, st->r[d.rs] + (uint32_t)simm(d.imm), 2, 1); return;
    case 0x25: st->r[d.rt] = x_load(st, st->r[d.rs] + (uint32_t)simm(d.imm), 2, 0); return;
    case 0x22: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm), base = a & ~3u, w = x_load(st, base, 4, 0);
        static const uint32_t M[4] = {0x00FFFFFFu,0x0000FFFFu,0x000000FFu,0}; static const int SH[4] = {24,16,8,0};
        st->r[d.rt] = (st->r[d.rt] & M[a & 3]) | (w << SH[a & 3]); return; }
    case 0x26: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm), base = a & ~3u, w = x_load(st, base, 4, 0);
        static const uint32_t M[4] = {0,0xFF000000u,0xFFFF0000u,0xFFFFFF00u}; static const int SH[4] = {0,8,16,24};
        st->r[d.rt] = (st->r[d.rt] & M[a & 3]) | (w >> SH[a & 3]); return; }
    case 0x2A: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm), base = a & ~3u, w = x_load(st, base, 4, 0);
        static const uint32_t M[4] = {0xFFFFFF00u,0xFFFF0000u,0xFF000000u,0}; static const int SH[4] = {24,16,8,0};
        w = (w & M[a & 3]) | (st->r[d.rt] >> SH[a & 3]); x_store(st, base, 4, w); return; }
    case 0x2E: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm), base = a & ~3u, w = x_load(st, base, 4, 0);
        static const uint32_t M[4] = {0,0x000000FFu,0x0000FFFFu,0x00FFFFFFu}; static const int SH[4] = {0,8,16,24};
        w = (w & M[a & 3]) | (st->r[d.rt] << SH[a & 3]); x_store(st, base, 4, w); return; }
    case 0x28: x_store(st, st->r[d.rs] + (uint32_t)simm(d.imm), 1, st->r[d.rt]); return;
    case 0x29: x_store(st, st->r[d.rs] + (uint32_t)simm(d.imm), 2, st->r[d.rt]); return;
    case 0x00:
        switch (d.funct) {
        case 0x20: case 0x21: st->r[d.rd] = st->r[d.rs] + st->r[d.rt]; return;
        case 0x22: case 0x23: st->r[d.rd] = st->r[d.rs] - st->r[d.rt]; return;
        case 0x24: st->r[d.rd] = st->r[d.rs] & st->r[d.rt]; return;
        case 0x25: st->r[d.rd] = st->r[d.rs] | st->r[d.rt]; return;
        case 0x26: st->r[d.rd] = st->r[d.rs] ^ st->r[d.rt]; return;
        case 0x27: st->r[d.rd] = ~(st->r[d.rs] | st->r[d.rt]); return;
        case 0x2A: st->r[d.rd] = (int32_t)st->r[d.rs] < (int32_t)st->r[d.rt] ? 1 : 0; return;
        case 0x2B: st->r[d.rd] = st->r[d.rs] < st->r[d.rt] ? 1 : 0; return;
        case 0x00: st->r[d.rd] = st->r[d.rt] << d.sa; return;
        case 0x02:
            if (d.rs == 1) {    /* rotr: rs=1 distingue la rotación del srl */
                if (!d.sa) st->r[d.rd] = st->r[d.rt];
                else st->r[d.rd] = (st->r[d.rt] >> d.sa) | (st->r[d.rt] << (32 - d.sa));
            } else st->r[d.rd] = st->r[d.rt] >> d.sa;
            return;
        case 0x03: st->r[d.rd] = (uint32_t)((int32_t)st->r[d.rt] >> d.sa); return;
        case 0x04: case 0x06: case 0x07: { /* sllv/srlv/srav */
            const uint32_t sh = st->r[d.rs] & 31;
            if (d.funct == 0x04) st->r[d.rd] = st->r[d.rt] << sh;
            else if (d.funct == 0x06) {
                if (d.sa == 1)      /* rotrv: sa=1 distingue la rotación */
                    st->r[d.rd] = sh ? (st->r[d.rt] >> sh) | (st->r[d.rt] << (32 - sh))
                                     : st->r[d.rt];
                else st->r[d.rd] = st->r[d.rt] >> sh;
            }
            else st->r[d.rd] = (uint32_t)((int32_t)st->r[d.rt] >> sh);
            return;
        }
        case 0x18: { int64_t v = (int64_t)(int32_t)st->r[d.rs] * (int32_t)st->r[d.rt]; st->lo = (uint32_t)v; st->hi = (uint32_t)((uint64_t)v >> 32); return; }
        case 0x19: { uint64_t v = (uint64_t)st->r[d.rs] * st->r[d.rt]; st->lo = (uint32_t)v; st->hi = (uint32_t)(v >> 32); return; }
        case 0x1A: if (st->r[d.rt]) { st->lo = (uint32_t)((int32_t)st->r[d.rs] / (int32_t)st->r[d.rt]); st->hi = (uint32_t)((int32_t)st->r[d.rs] % (int32_t)st->r[d.rt]); } return;
        case 0x1B: if (st->r[d.rt]) { st->lo = st->r[d.rs] / st->r[d.rt]; st->hi = st->r[d.rs] % st->r[d.rt]; } return;
        case 0x0A: if (st->r[d.rt] == 0) st->r[d.rd] = st->r[d.rs]; return;
        case 0x0B: if (st->r[d.rt] != 0) st->r[d.rd] = st->r[d.rs]; return;
        case 0x16: st->r[d.rd] = clz32(st->r[d.rs]); return;
        case 0x17: st->r[d.rd] = clz32(~st->r[d.rs]); return;
        case 0x1C: { int64_t a = (int64_t)(((uint64_t)st->hi << 32) | st->lo); a += (int64_t)(int32_t)st->r[d.rs] * (int64_t)(int32_t)st->r[d.rt]; st->lo = (uint32_t)a; st->hi = (uint32_t)((uint64_t)a >> 32); return; }
        case 0x1D: { uint64_t a = ((uint64_t)st->hi << 32) | st->lo; a += (uint64_t)st->r[d.rs] * (uint64_t)st->r[d.rt]; st->lo = (uint32_t)a; st->hi = (uint32_t)(a >> 32); return; }
        case 0x2E: { int64_t a = (int64_t)(((uint64_t)st->hi << 32) | st->lo); a -= (int64_t)(int32_t)st->r[d.rs] * (int64_t)(int32_t)st->r[d.rt]; st->lo = (uint32_t)a; st->hi = (uint32_t)((uint64_t)a >> 32); return; }
        case 0x2F: { uint64_t a = ((uint64_t)st->hi << 32) | st->lo; a -= (uint64_t)st->r[d.rs] * (uint64_t)st->r[d.rt]; st->lo = (uint32_t)a; st->hi = (uint32_t)(a >> 32); return; }
        case 0x2C: st->r[d.rd] = (int32_t)st->r[d.rs] > (int32_t)st->r[d.rt] ? st->r[d.rs] : st->r[d.rt]; return;
        case 0x2D: st->r[d.rd] = (int32_t)st->r[d.rs] < (int32_t)st->r[d.rt] ? st->r[d.rs] : st->r[d.rt]; return;
        case 0x10: st->r[d.rd] = st->hi; return;
        case 0x12: st->r[d.rd] = st->lo; return;
        case 0x11: st->hi = st->r[d.rs]; return;
        case 0x13: st->lo = st->r[d.rs]; return;
        }
    }
}

/* $zero es duro: el intérprete escribe r[0] en muchas instrucciones, así que
 * se restaura tras cada una. */
static void exec1(jit_state *st, uint32_t w) { exec1_raw(st, w); st->r[0] = 0; }

uint32_t jit_interpret(jit_program *p, jit_state *st, uint32_t pc) {
    g_exec_runtime = p->runtime_mem;
    g_exec_mem = p->mem;
    g_exec_vfpu = p->vfpu;
    while (pc) {
        if (pc < p->base || pc >= p->base + (uint32_t)p->nwords * 4) return 0;
        int i = (int)((pc - p->base) / 4);
        uint32_t w = p->code[i];
        ins d = dec(w);
        if (!is_control(d)) { exec1(st, w); pc += 4; continue; }
        uint32_t fall = pc + 8;
        uint32_t target = pc + 4 + (uint32_t)(simm(w) * 4);
        if (d.op == 0x02 || d.op == 0x03) target = d.target << 2;
        uint32_t slot = (i + 1 < p->nwords) ? p->code[i + 1] : 0;
        jit_hle_fn hf = (d.op == 0x03) ? hle_find(p, d.target << 2) : NULL;
        if (hf) { st->r[31] = fall; exec1(st, slot); hf(st, d.target << 2); pc = fall; continue; }
        const int likely = (d.op >= 0x14 && d.op <= 0x17) ||
                           (d.op == 0x01 && (d.rt == 2 || d.rt == 3 || d.rt == 18 || d.rt == 19)) ||
                           (d.op == 0x11 && d.rs == 0x08 && (d.rt & 2)) ||   /* bc1fl/bc1tl */
                           (d.op == 0x12 && d.rs == 0x08 && (d.rt & 2));     /* bvfl/bvtl */
        const int link = (d.op == 0x01 && d.rt >= 16);
        int taken = 0;
        if (d.op == 0x04 || d.op == 0x14) taken = st->r[d.rs] == st->r[d.rt];
        else if (d.op == 0x05 || d.op == 0x15) taken = st->r[d.rs] != st->r[d.rt];
        else if (d.op == 0x06 || d.op == 0x16) taken = (int32_t)st->r[d.rs] <= 0;
        else if (d.op == 0x07 || d.op == 0x17) taken = (int32_t)st->r[d.rs] > 0;
        else if (d.op == 0x01) taken = ((d.rt & 1) == 0) ? ((int32_t)st->r[d.rs] < 0) : ((int32_t)st->r[d.rs] >= 0);
        else if (d.op == 0x11 && d.rs == 0x08) {
            const int c = (st->fcr31 >> 23) & 1;
            taken = (d.rt & 1) ? c : !c;
        }
        else if (d.op == 0x12 && d.rs == 0x08) {
            const int c = st->vfpu_cc != 0;
            taken = (d.rt & 1) ? c : !c;
        }
        uint32_t jt = (d.op == 0 && (d.funct == F_JR || d.funct == 0x09)) ? st->r[d.rs] : 0;
        if (d.op == 0x03 || link) st->r[31] = fall;
        if (d.op == 0 && d.funct == 0x09 && d.rd) st->r[d.rd] = fall;
        if (likely && !taken) { pc += 8; continue; }
        exec1(st, slot);
        if (d.op == 0x03 || d.op == 0x02) pc = target;
        else if (d.op == 0 && (d.funct == F_JR || d.funct == 0x09)) pc = jt;
        else pc = taken ? target : fall;
    }
    return 0;
}
