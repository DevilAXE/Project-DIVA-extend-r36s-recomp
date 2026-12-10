/* JIT experimental — bloques MIPS32 -> x86-64 con caché de registros.
 * Los GPR más usados del bloque viven en registros del anfitrión; el resto en
 * memoria. No forma parte del build del juego. */
#include "jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

enum { RAX = 0, RCX = 1, RDX = 2, RBX = 3, RBP = 5, RSI = 6, RDI = 7, R8 = 8, R9 = 9, R10 = 10, R11 = 11,
       R12 = 12, R13 = 13, R14 = 14, R15 = 15 };

/* ---- emisor x86-64 ------------------------------------------------------ */
typedef struct { uint8_t *p; size_t n, cap; } buf;
static void need(buf *b, size_t k) {
    if (b->n + k <= b->cap) return;
    b->cap = (b->cap ? b->cap * 2 : 4096) + k;
    b->p = realloc(b->p, b->cap);
    if (!b->p) { perror("realloc"); exit(1); }
}
static void e8(buf *b, uint8_t v) { need(b, 1); b->p[b->n++] = v; }
static void e32(buf *b, uint32_t v) { e8(b, (uint8_t)v); e8(b, (uint8_t)(v >> 8)); e8(b, (uint8_t)(v >> 16)); e8(b, (uint8_t)(v >> 24)); }

static void mov_reg(buf *b, int dst, int src) {
    uint8_t rex = (uint8_t)(0x40 | (src >= 8 ? 4 : 0) | (dst >= 8 ? 1 : 0));
    if (rex != 0x40) e8(b, rex);
    e8(b, 0x89); e8(b, (uint8_t)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}
static void mov_imm(buf *b, int host, uint32_t v) {
    if (host >= 8) e8(b, 0x41);
    e8(b, (uint8_t)(0xB8 + (host & 7))); e32(b, v);
}
static void alu_reg(buf *b, uint8_t op, int dst, int src) {
    uint8_t rex = (uint8_t)(0x40 | (dst >= 8 ? 4 : 0) | (src >= 8 ? 1 : 0));
    if (rex != 0x40) e8(b, rex);
    e8(b, op); e8(b, (uint8_t)(0xC0 | ((dst & 7) << 3) | (src & 7)));
}
static void alu_imm(buf *b, int ext, int host, uint32_t v) {
    if (host >= 8) e8(b, 0x41);
    e8(b, 0x81); e8(b, (uint8_t)(0xC0 | ((ext & 7) << 3) | (host & 7))); e32(b, v);
}
static void shift_imm(buf *b, int ext, int host, int sa) {
    if (host >= 8) e8(b, 0x41);
    e8(b, 0xC1); e8(b, (uint8_t)(0xC0 | ((ext & 7) << 3) | (host & 7))); e8(b, (uint8_t)sa);
}
static void shift_cl(buf *b, int ext, int host) {
    if (host >= 8) e8(b, 0x41);
    e8(b, 0xD3); e8(b, (uint8_t)(0xC0 | ((ext & 7) << 3) | (host & 7)));
}
static void test_host(buf *b, int host) {
    uint8_t rex = (uint8_t)(0x40 | (host >= 8 ? 4 : 0) | (host >= 8 ? 1 : 0));
    if (rex != 0x40) e8(b, rex);
    e8(b, 0x85); e8(b, (uint8_t)(0xC0 | ((host & 7) << 3) | (host & 7)));
}
static void setcc_r11(buf *b, int setop) { e8(b, 0x41); e8(b, 0x0F); e8(b, (uint8_t)(0x90 + setop)); e8(b, 0xC3); }
static void test_r11b(buf *b) { e8(b, 0x45); e8(b, 0x84); e8(b, 0xDB); }
static void mov_eax_r11(buf *b) { e8(b, 0x44); e8(b, 0x89); e8(b, 0xD8); }
static void movzx_eax_r11b(buf *b) { e8(b, 0x41); e8(b, 0x0F); e8(b, 0xB6); e8(b, 0xC3); }

/* Banco en memoria: [rbx + off]. */
static void ld_off(buf *b, int dst, uint32_t off) {
    uint8_t rex = (uint8_t)(0x40 | (dst >= 8 ? 4 : 0));
    if (rex != 0x40) e8(b, rex);
    e8(b, 0x8B); e8(b, (uint8_t)(0x80 | ((dst & 7) << 3) | 3)); e32(b, off);
}
static void st_off(buf *b, uint32_t off, int src) {
    uint8_t rex = (uint8_t)(0x40 | (src >= 8 ? 4 : 0));
    if (rex != 0x40) e8(b, rex);
    e8(b, 0x89); e8(b, (uint8_t)(0x80 | ((src & 7) << 3) | 3)); e32(b, off);
}
static void ld_mem(buf *b, int dst, int m) { ld_off(b, dst, (uint32_t)m * 4); }
static void st_mem(buf *b, int m, int src) { st_off(b, (uint32_t)m * 4, src); }

/* mem[rbp + rax] con el registro `reg`. */
static void self_mem(buf *b, uint8_t op, int size, int reg) {
    if (size == 2) e8(b, 0x66);
    if (reg >= 8) e8(b, 0x44);
    e8(b, op); e8(b, (uint8_t)(0x44 | ((reg & 7) << 3))); e8(b, 0x05); e8(b, 0x00);
}
static void self_load(buf *b, int size, int sign) {
    e8(b, 0x0F);
    if (size == 1) e8(b, (uint8_t)(sign ? 0xBE : 0xB6));
    else           e8(b, (uint8_t)(sign ? 0xBF : 0xB7));
    e8(b, 0x44); e8(b, 0x05); e8(b, 0x00);
}
/* imul/mul/div/idiv r/m32 (F7 /ext) con el operando [rbx+rt*4] o un registro. */
static void mul_op(buf *b, int ext, int host) {
    if (host >= 0) {
        if (host >= 8) e8(b, 0x41);
        e8(b, 0xF7); e8(b, (uint8_t)(0xC0 | ((ext & 7) << 3) | (host & 7)));
    } else {
        e8(b, 0xF7); e8(b, (uint8_t)(0x80 | ((ext & 7) << 3) | 3));
    }
}
static void mul_op_mem(buf *b, int ext, int m) {
    e8(b, 0xF7); e8(b, (uint8_t)(0x80 | ((ext & 7) << 3) | 3)); e32(b, (uint32_t)m * 4);
}
static void push_reg(buf *b, int r) {
    if (r >= 8) e8(b, 0x41);
    e8(b, (uint8_t)(0x50 + (r & 7)));
}
static void pop_reg(buf *b, int r) {
    if (r >= 8) e8(b, 0x41);
    e8(b, (uint8_t)(0x58 + (r & 7)));
}

/* ---- decodificación ----------------------------------------------------- */
typedef struct { uint32_t op, rs, rt, rd, sa, imm, target, funct; } ins;
static ins dec(uint32_t w) {
    ins i;
    i.op = w >> 26; i.rs = (w >> 21) & 31; i.rt = (w >> 16) & 31; i.rd = (w >> 11) & 31;
    i.sa = (w >> 6) & 31; i.imm = w & 0xFFFF; i.target = w & 0x3FFFFFF; i.funct = w & 0x3F;
    return i;
}
static int32_t simm(uint32_t v) { return (int32_t)(int16_t)(v & 0xFFFF); }
enum { F_ADD = 0x20, F_ADDU = 0x21, F_SUB = 0x22, F_SUBU = 0x23, F_AND = 0x24, F_OR = 0x25, F_XOR = 0x26,
       F_NOR = 0x27, F_SLT = 0x2A, F_SLTU = 0x2B, F_SLL = 0x00, F_SRL = 0x02, F_SRA = 0x03,
       F_SLLV = 0x04, F_SRLV = 0x06, F_SRAV = 0x07, F_JR = 0x08, F_JALR = 0x09,
       F_MULT = 0x18, F_MULTU = 0x19, F_DIV = 0x1A, F_DIVU = 0x1B, F_MFHI = 0x10, F_MFLO = 0x12,
       F_MTHI = 0x11, F_MTLO = 0x13 };
static int is_control(ins d) {
    if (d.op == 0x02 || d.op == 0x03) return 1;
    if (d.op == 0x04 || d.op == 0x05 || d.op == 0x06 || d.op == 0x07) return 1;
    if (d.op == 0x01 && (d.rt == 0 || d.rt == 1 || d.rt == 16 || d.rt == 17)) return 1;
    if (d.op == 0 && (d.funct == F_JR || d.funct == F_JALR)) return 1;
    return 0;
}

/* ---- caché de registros ------------------------------------------------- */
static const int POOL[9] = { R12, R13, R14, R15, R8, R9, R10, RDI, RSI };
static int host_of[32];
static int pool_used[9];

static void ld_gpr_to(buf *b, int dst, int m) {
    if (m == 0) { mov_imm(b, dst, 0); return; }
    if (host_of[m] >= 0) mov_reg(b, dst, host_of[m]);
    else ld_mem(b, dst, m);
}
static void wr_gpr(buf *b, int m, int src) {
    if (m == 0) return;
    if (host_of[m] >= 0) mov_reg(b, host_of[m], src);
    else st_mem(b, m, src);
}

/* rd = rs op rt, en sitio cuando el destino es uno de los operandos cacheados. */
static void emit_rrr(buf *b, uint8_t op, int rd, int rs, int rt) {
    if (host_of[rd] >= 0 && rd == rs && host_of[rt] >= 0) { alu_reg(b, op, host_of[rd], host_of[rt]); return; }
    if (host_of[rd] >= 0 && rd == rt && host_of[rs] >= 0) { alu_reg(b, op, host_of[rd], host_of[rs]); return; }
    ld_gpr_to(b, RAX, rs); ld_gpr_to(b, RCX, rt); alu_reg(b, op, RAX, RCX); wr_gpr(b, rd, RAX);
}
/* rt = rs op imm, en sitio si rt == rs cacheado. */
static void emit_rri(buf *b, int ext, int rt, int rs, uint32_t imm) {
    if (host_of[rt] >= 0 && rt == rs) { alu_imm(b, ext, host_of[rt], imm); return; }
    if (host_of[rt] >= 0 && host_of[rs] >= 0) { mov_reg(b, host_of[rt], host_of[rs]); alu_imm(b, ext, host_of[rt], imm); return; }
    ld_gpr_to(b, RAX, rs); alu_imm(b, ext, RAX, imm); wr_gpr(b, rt, RAX);
}

static void emit_insn(buf *b, uint32_t w) {
    ins d = dec(w);
    if (w == 0) return;
    switch (d.op) {
    case 0x0F: if (host_of[d.rt] >= 0) mov_imm(b, host_of[d.rt], d.imm << 16);
                else { mov_imm(b, RAX, d.imm << 16); wr_gpr(b, (int)d.rt, RAX); } return;
    case 0x0D: emit_rri(b, 1, (int)d.rt, (int)d.rs, d.imm); return;
    case 0x0C: emit_rri(b, 4, (int)d.rt, (int)d.rs, d.imm); return;
    case 0x0E: emit_rri(b, 6, (int)d.rt, (int)d.rs, d.imm); return;
    case 0x09: case 0x08: emit_rri(b, 0, (int)d.rt, (int)d.rs, (uint32_t)simm(d.imm)); return;
    case 0x0A: ld_gpr_to(b, RAX, (int)d.rs);
        e8(b, 0x3D); e32(b, (uint32_t)simm(d.imm)); setcc_r11(b, 0xC); movzx_eax_r11b(b); wr_gpr(b, (int)d.rt, RAX); return;
    case 0x0B: ld_gpr_to(b, RAX, (int)d.rs); e8(b, 0x3D); e32(b, (uint32_t)simm(d.imm)); setcc_r11(b, 0x2); movzx_eax_r11b(b); wr_gpr(b, (int)d.rt, RAX); return;
    case 0x23: ld_gpr_to(b, RAX, (int)d.rs); alu_imm(b, 0, RAX, (uint32_t)simm(d.imm)); self_mem(b, 0x8B, 4, RAX); wr_gpr(b, (int)d.rt, RAX); return;
    case 0x2B: ld_gpr_to(b, RAX, (int)d.rs); alu_imm(b, 0, RAX, (uint32_t)simm(d.imm)); ld_gpr_to(b, RCX, (int)d.rt); self_mem(b, 0x89, 4, RCX); return;
    case 0x20: ld_gpr_to(b, RAX, (int)d.rs); alu_imm(b, 0, RAX, (uint32_t)simm(d.imm)); self_load(b, 1, 1); wr_gpr(b, (int)d.rt, RAX); return;
    case 0x24: ld_gpr_to(b, RAX, (int)d.rs); alu_imm(b, 0, RAX, (uint32_t)simm(d.imm)); self_load(b, 1, 0); wr_gpr(b, (int)d.rt, RAX); return;
    case 0x21: ld_gpr_to(b, RAX, (int)d.rs); alu_imm(b, 0, RAX, (uint32_t)simm(d.imm)); self_load(b, 2, 1); wr_gpr(b, (int)d.rt, RAX); return;
    case 0x25: ld_gpr_to(b, RAX, (int)d.rs); alu_imm(b, 0, RAX, (uint32_t)simm(d.imm)); self_load(b, 2, 0); wr_gpr(b, (int)d.rt, RAX); return;
    case 0x28: ld_gpr_to(b, RAX, (int)d.rs); alu_imm(b, 0, RAX, (uint32_t)simm(d.imm)); ld_gpr_to(b, RCX, (int)d.rt); self_mem(b, 0x88, 1, RCX); return;
    case 0x29: ld_gpr_to(b, RAX, (int)d.rs); alu_imm(b, 0, RAX, (uint32_t)simm(d.imm)); ld_gpr_to(b, RCX, (int)d.rt); self_mem(b, 0x89, 2, RCX); return;
    case 0x00: break;
    default: break;
    }
    if (d.op == 0) {
        switch (d.funct) {
        case F_ADD: case F_ADDU: emit_rrr(b, 0x03, (int)d.rd, (int)d.rs, (int)d.rt); return;
        case F_SUB: case F_SUBU: emit_rrr(b, 0x2B, (int)d.rd, (int)d.rs, (int)d.rt); return;
        case F_AND: emit_rrr(b, 0x23, (int)d.rd, (int)d.rs, (int)d.rt); return;
        case F_OR:  emit_rrr(b, 0x0B, (int)d.rd, (int)d.rs, (int)d.rt); return;
        case F_XOR: emit_rrr(b, 0x33, (int)d.rd, (int)d.rs, (int)d.rt); return;
        case F_NOR: ld_gpr_to(b, RAX, (int)d.rs); ld_gpr_to(b, RCX, (int)d.rt); alu_reg(b, 0x0B, RAX, RCX); e8(b, 0xF7); e8(b, 0xD0); wr_gpr(b, (int)d.rd, RAX); return;
        case F_SLT:  ld_gpr_to(b, RAX, (int)d.rs); ld_gpr_to(b, RCX, (int)d.rt); alu_reg(b, 0x3B, RAX, RCX); setcc_r11(b, 0xC); movzx_eax_r11b(b); wr_gpr(b, (int)d.rd, RAX); return;
        case F_SLTU: ld_gpr_to(b, RAX, (int)d.rs); ld_gpr_to(b, RCX, (int)d.rt); alu_reg(b, 0x3B, RAX, RCX); setcc_r11(b, 0x2); movzx_eax_r11b(b); wr_gpr(b, (int)d.rd, RAX); return;
        case F_SLL: ld_gpr_to(b, RAX, (int)d.rt); shift_imm(b, 4, RAX, (int)d.sa); wr_gpr(b, (int)d.rd, RAX); return;
        case F_SRL: ld_gpr_to(b, RAX, (int)d.rt); shift_imm(b, 5, RAX, (int)d.sa); wr_gpr(b, (int)d.rd, RAX); return;
        case F_SRA: ld_gpr_to(b, RAX, (int)d.rt); shift_imm(b, 7, RAX, (int)d.sa); wr_gpr(b, (int)d.rd, RAX); return;
        case F_SLLV: ld_gpr_to(b, RAX, (int)d.rt); ld_gpr_to(b, RCX, (int)d.rs); shift_cl(b, 4, RAX); wr_gpr(b, (int)d.rd, RAX); return;
        case F_SRLV: ld_gpr_to(b, RAX, (int)d.rt); ld_gpr_to(b, RCX, (int)d.rs); shift_cl(b, 5, RAX); wr_gpr(b, (int)d.rd, RAX); return;
        case F_SRAV: ld_gpr_to(b, RAX, (int)d.rt); ld_gpr_to(b, RCX, (int)d.rs); shift_cl(b, 7, RAX); wr_gpr(b, (int)d.rd, RAX); return;
        case F_MULT: case F_MULTU:
            ld_gpr_to(b, RAX, (int)d.rs);
            if (host_of[d.rt] >= 0) mul_op(b, d.funct == F_MULT ? 5 : 4, host_of[d.rt]);
            else mul_op_mem(b, d.funct == F_MULT ? 5 : 4, (int)d.rt);
            st_off(b, 136, RDX); st_off(b, 140, RAX); return;
        case F_DIV: case F_DIVU:
            ld_off(b, RAX, 140); ld_off(b, RDX, 136);
            if (host_of[d.rt] >= 0) mul_op(b, d.funct == F_DIV ? 7 : 6, host_of[d.rt]);
            else mul_op_mem(b, d.funct == F_DIV ? 7 : 6, (int)d.rt);
            st_off(b, 136, RDX); st_off(b, 140, RAX); return;
        case F_MFHI: ld_off(b, RAX, 136); wr_gpr(b, (int)d.rd, RAX); return;
        case F_MFLO: ld_off(b, RAX, 140); wr_gpr(b, (int)d.rd, RAX); return;
        case F_MTHI: ld_gpr_to(b, RAX, (int)d.rs); st_off(b, 136, RAX); return;
        case F_MTLO: ld_gpr_to(b, RAX, (int)d.rs); st_off(b, 140, RAX); return;
        case F_JR: case F_JALR: return;
        }
    }
    fprintf(stderr, "jit: instrucción no soportada 0x%08X\n", w);
    exit(1);
}

/* ---- programa y bloques ------------------------------------------------- */
typedef struct block { uint32_t pc; size_t len; uint8_t *code; struct block *next; } block;
struct jit_program { uint32_t *code; int nwords; uint32_t base; block *cache; int owns_code; };

static void push_callee(buf *b, int r) { if (r == RBX || r == RBP || (r >= R12 && r <= R15)) push_reg(b, r); }
static void pop_callee(buf *b, int r)  { if (r == RBX || r == RBP || (r >= R12 && r <= R15)) pop_reg(b, r); }

static void count_regs(jit_program *p, int start, uint32_t *count, int *end_i) {
    memset(count, 0, 32 * sizeof *count);
    for (int i = start; i < p->nwords; i++) {
        ins d = dec(p->code[i]);
        if (d.rs && d.rs < 32) count[d.rs]++;
        if (d.rt && d.rt < 32) count[d.rt]++;
        if (d.rd && d.rd < 32) count[d.rd]++;
        if (is_control(d)) { if (end_i) *end_i = i; return; }
    }
    if (end_i) *end_i = p->nwords;
}

static void choose_regs(uint32_t *count) {
    for (int i = 0; i < 32; i++) host_of[i] = -1;
    for (int k = 0; k < 9; k++) pool_used[k] = 0;
    for (int k = 0; k < 9; k++) {
        int best = -1; uint32_t bv = 0;
        for (int m = 1; m < 32; m++) {
            if (host_of[m] >= 0) continue;
            if (count[m] > bv) { bv = count[m]; best = m; }
        }
        if (best < 0 || bv == 0) break;
        host_of[best] = POOL[k];
        pool_used[k] = 1;
    }
}

static void exit_pc(buf *b, uint32_t pc) { mov_imm(b, RAX, pc); }
static void emit_transfer(buf *b, jit_program *p, int i, int start);

static block *compile_block(jit_program *p, uint32_t pc) {
    uint32_t count[32];
    int start = (int)((pc - p->base) / 4);
    count_regs(p, start, count, NULL);
    choose_regs(count);

    buf b = {0};
    /* Prólogo: conservar los callee-saved usados, fijar rbx=estado, rbp=mem. */
    push_callee(&b, RBX);
    push_callee(&b, RBP);
    for (int k = 0; k < 9; k++) if (pool_used[k]) push_callee(&b, POOL[k]);
    e8(&b, 0x48); e8(&b, 0x89); e8(&b, 0xFB);                 /* mov rbx, rdi */
    e8(&b, 0x48); e8(&b, 0x8B); e8(&b, 0xAF); e32(&b, 128);   /* mov rbp, [rdi+128] */
    for (int m = 1; m < 32; m++) if (host_of[m] >= 0) ld_mem(&b, host_of[m], m);

    for (int i = start; ; i++) {
        if (i < 0 || i >= p->nwords) { exit_pc(&b, 0); break; }
        ins d = dec(p->code[i]);
        if (is_control(d)) { emit_transfer(&b, p, i, start); break; }
        emit_insn(&b, p->code[i]);
    }
    /* Epílogo: volcar los cacheados y restaurar. */
    for (int m = 1; m < 32; m++) if (host_of[m] >= 0) st_mem(&b, m, host_of[m]);
    for (int k = 8; k >= 0; k--) if (pool_used[k]) pop_callee(&b, POOL[k]);
    pop_callee(&b, RBP);
    pop_callee(&b, RBX);
    e8(&b, 0xC3);

    block *blk = calloc(1, sizeof *blk);
    if (!blk) exit(1);
    blk->pc = pc; blk->len = b.n;
    long pg = sysconf(_SC_PAGESIZE);
    size_t map = (b.n + (size_t)pg - 1) & ~((size_t)pg - 1);
    blk->code = mmap(NULL, map, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (blk->code == MAP_FAILED) { perror("mmap"); exit(1); }
    memcpy(blk->code, b.p, b.n);
    free(b.p);
    blk->next = p->cache; p->cache = blk;
    return blk;
}

static void emit_transfer(buf *b, jit_program *p, int i, int start) {
    (void)start;
    uint32_t w = p->code[i];
    ins d = dec(w);
    uint32_t br = p->base + (uint32_t)i * 4;
    uint32_t fall = br + 8;
    uint32_t target = br + 4 + (uint32_t)(simm(w) * 4);
    uint32_t slot = (i + 1 < p->nwords) ? p->code[i + 1] : 0;
    if (d.op == 0x02 || d.op == 0x03) target = d.target << 2;

    if (d.op == 0 && (d.funct == F_JR || d.funct == F_JALR)) {
        ld_gpr_to(b, R11, (int)d.rs);
        if (d.funct == F_JALR) { mov_imm(b, RAX, fall); wr_gpr(b, (int)d.rd, RAX); }
        emit_insn(b, slot);
        mov_eax_r11(b);
        return;
    }
    if (d.op == 0x02) { emit_insn(b, slot); exit_pc(b, target); return; }
    if (d.op == 0x03) { mov_imm(b, RAX, fall); wr_gpr(b, 31, RAX); emit_insn(b, slot); exit_pc(b, target); return; }

    int call = (d.op == 0x01 && (d.rt == 16 || d.rt == 17));
    if (call) { mov_imm(b, RAX, fall); wr_gpr(b, 31, RAX); }
    if (d.op == 0x04 || d.op == 0x05) {
        ld_gpr_to(b, RAX, (int)d.rs); ld_gpr_to(b, RCX, (int)d.rt);
        alu_reg(b, 0x3B, RAX, RCX);
        setcc_r11(b, d.op == 0x04 ? 0x4 : 0x5);
    } else {
        ld_gpr_to(b, RAX, (int)d.rs); test_host(b, RAX);
        if (d.op == 0x06) setcc_r11(b, 0xE);
        else if (d.op == 0x07) setcc_r11(b, 0xF);
        else if (d.rt == 0) setcc_r11(b, 0xC);
        else setcc_r11(b, 0xD);
    }
    emit_insn(b, slot);
    mov_imm(b, RAX, fall);
    test_r11b(b);
    e8(b, 0x74); e8(b, 5);
    mov_imm(b, RAX, target);
}

jit_program *jit_program_new(const uint32_t *code, int nwords, uint32_t base) {
    jit_program *p = calloc(1, sizeof *p);
    p->code = malloc((size_t)nwords * 4);
    memcpy(p->code, code, (size_t)nwords * 4);
    p->nwords = nwords; p->base = base; p->owns_code = 1;
    return p;
}
jit_program *jit_program_new_ref(const uint32_t *code, int nwords, uint32_t base) {
    jit_program *p = calloc(1, sizeof *p);
    p->code = (uint32_t *)(uintptr_t)code;
    p->nwords = nwords; p->base = base; p->owns_code = 0;
    return p;
}
void jit_program_set_memory(jit_program *p, const jit_mem_ops *ops) { (void)p; (void)ops; }
void jit_program_free(jit_program *p) {
    if (!p) return;
    long pg = sysconf(_SC_PAGESIZE);
    for (block *b = p->cache; b; ) {
        block *n = b->next;
        size_t map = (b->len + (size_t)pg - 1) & ~((size_t)pg - 1);
        munmap(b->code, map);
        free(b);
        b = n;
    }
    if (p->owns_code) free(p->code);
    free(p);
}

void jit_program_add_hle(jit_program *p, uint32_t addr, jit_hle_fn fn) { (void)p; (void)addr; (void)fn; }
void jit_program_set_leaf_hle(jit_program *p, jit_hle_fn fn) { (void)p; (void)fn; }
void jit_program_set_leaf_predicate(jit_program *p, int (*is_fn)(uint32_t)) { (void)p; (void)is_fn; }

uint32_t jit_run(jit_program *p, jit_state *st, uint32_t pc) {
    while (pc) {
        if (pc < p->base || pc >= p->base + (uint32_t)p->nwords * 4) return 0;
        block *b = p->cache;
        while (b && b->pc != pc) b = b->next;
        if (!b) b = compile_block(p, pc);
        uint32_t (*fn)(jit_state *) = (uint32_t (*)(jit_state *))(void *)b->code;
        pc = fn(st);
    }
    return 0;
}

/* ---- intérprete de referencia ------------------------------------------- */
static void exec1(jit_state *st, uint32_t w) {
    if (w == 0) return;
    ins d = dec(w);
    switch (d.op) {
    case 0x0F: st->r[d.rt] = d.imm << 16; return;
    case 0x0D: st->r[d.rt] = st->r[d.rs] | d.imm; return;
    case 0x0C: st->r[d.rt] = st->r[d.rs] & d.imm; return;
    case 0x0E: st->r[d.rt] = st->r[d.rs] ^ d.imm; return;
    case 0x09: case 0x08: st->r[d.rt] = st->r[d.rs] + (uint32_t)simm(d.imm); return;
    case 0x0A: st->r[d.rt] = (int32_t)st->r[d.rs] < simm(d.imm) ? 1 : 0; return;
    case 0x0B: st->r[d.rt] = st->r[d.rs] < (uint32_t)simm(d.imm) ? 1 : 0; return;
    case 0x23: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm); uint32_t v; memcpy(&v, st->mem + a, 4); st->r[d.rt] = v; return; }
    case 0x2B: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm); memcpy(st->mem + a, &st->r[d.rt], 4); return; }
    case 0x20: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm); st->r[d.rt] = (uint32_t)(int32_t)(int8_t)st->mem[a]; return; }
    case 0x24: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm); st->r[d.rt] = st->mem[a]; return; }
    case 0x21: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm); int16_t v; memcpy(&v, st->mem + a, 2); st->r[d.rt] = (uint32_t)(int32_t)v; return; }
    case 0x25: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm); uint16_t v; memcpy(&v, st->mem + a, 2); st->r[d.rt] = v; return; }
    case 0x28: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm); st->mem[a] = (uint8_t)st->r[d.rt]; return; }
    case 0x29: { uint32_t a = st->r[d.rs] + (uint32_t)simm(d.imm); uint16_t v = (uint16_t)st->r[d.rt]; memcpy(st->mem + a, &v, 2); return; }
    case 0x00:
        switch (d.funct) {
        case F_ADD: case F_ADDU: st->r[d.rd] = st->r[d.rs] + st->r[d.rt]; return;
        case F_SUB: case F_SUBU: st->r[d.rd] = st->r[d.rs] - st->r[d.rt]; return;
        case F_AND: st->r[d.rd] = st->r[d.rs] & st->r[d.rt]; return;
        case F_OR:  st->r[d.rd] = st->r[d.rs] | st->r[d.rt]; return;
        case F_XOR: st->r[d.rd] = st->r[d.rs] ^ st->r[d.rt]; return;
        case F_NOR: st->r[d.rd] = ~(st->r[d.rs] | st->r[d.rt]); return;
        case F_SLT: st->r[d.rd] = (int32_t)st->r[d.rs] < (int32_t)st->r[d.rt] ? 1 : 0; return;
        case F_SLTU: st->r[d.rd] = st->r[d.rs] < st->r[d.rt] ? 1 : 0; return;
        case F_SLL: st->r[d.rd] = st->r[d.rt] << d.sa; return;
        case F_SRL: st->r[d.rd] = st->r[d.rt] >> d.sa; return;
        case F_SRA: st->r[d.rd] = (uint32_t)((int32_t)st->r[d.rt] >> d.sa); return;
        case F_SLLV: st->r[d.rd] = st->r[d.rt] << (st->r[d.rs] & 31); return;
        case F_SRLV: st->r[d.rd] = st->r[d.rt] >> (st->r[d.rs] & 31); return;
        case F_SRAV: st->r[d.rd] = (uint32_t)((int32_t)st->r[d.rt] >> (st->r[d.rs] & 31)); return;
        case F_MULT: { int64_t v = (int64_t)(int32_t)st->r[d.rs] * (int32_t)st->r[d.rt]; st->lo = (uint32_t)v; st->hi = (uint32_t)((uint64_t)v >> 32); return; }
        case F_MULTU: { uint64_t v = (uint64_t)st->r[d.rs] * st->r[d.rt]; st->lo = (uint32_t)v; st->hi = (uint32_t)(v >> 32); return; }
        case F_DIV: if (st->r[d.rt]) { st->lo = (uint32_t)((int32_t)st->r[d.rs] / (int32_t)st->r[d.rt]); st->hi = (uint32_t)((int32_t)st->r[d.rs] % (int32_t)st->r[d.rt]); } return;
        case F_DIVU: if (st->r[d.rt]) { st->lo = st->r[d.rs] / st->r[d.rt]; st->hi = st->r[d.rs] % st->r[d.rt]; } return;
        case F_MFHI: st->r[d.rd] = st->hi; return;
        case F_MFLO: st->r[d.rd] = st->lo; return;
        case F_MTHI: st->hi = st->r[d.rs]; return;
        case F_MTLO: st->lo = st->r[d.rs]; return;
        }
        return;
    }
}

uint32_t jit_interpret(jit_program *p, jit_state *st, uint32_t pc) {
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
        int taken = 0;
        if (d.op == 0x04) taken = st->r[d.rs] == st->r[d.rt];
        else if (d.op == 0x05) taken = st->r[d.rs] != st->r[d.rt];
        else if (d.op == 0x06) taken = (int32_t)st->r[d.rs] <= 0;
        else if (d.op == 0x07) taken = (int32_t)st->r[d.rs] > 0;
        else if (d.op == 0x01) taken = (d.rt == 0 || d.rt == 16) ? ((int32_t)st->r[d.rs] < 0) : ((int32_t)st->r[d.rs] >= 0);
        uint32_t jt = (d.op == 0 && (d.funct == F_JR || d.funct == F_JALR)) ? st->r[d.rs] : 0;
        if (d.op == 0x03 || (d.op == 0x01 && (d.rt == 16 || d.rt == 17))) st->r[31] = fall;
        if (d.op == 0 && d.funct == F_JALR) st->r[d.rd] = fall;
        exec1(st, slot);
        if (d.op == 0x03 || d.op == 0x02) pc = target;
        else if (d.op == 0 && (d.funct == F_JR || d.funct == F_JALR)) pc = jt;
        else pc = taken ? target : fall;
    }
    return 0;
}
