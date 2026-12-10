/* Banco del JIT: mismos programas con JIT y con intérprete de referencia.
 * Incluye un programa "de verdad": factorial recursivo con pila y llamadas. */
#include "jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t ADDIU(int rt, int rs, int imm) { return (0x09u << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)imm & 0xFFFF); }
static uint32_t ADDU(int rd, int rs, int rt) { return ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)rd << 11) | 0x21; }
static uint32_t BNE(int rs, int rt, int off) { return (0x05u << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)off & 0xFFFF); }
static uint32_t BEQ(int rs, int rt, int off) { return (0x04u << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)off & 0xFFFF); }
static uint32_t JR(int rs) { return ((uint32_t)rs << 21) | 0x08; }
static uint32_t LUI(int rt, int imm) { return (0x0Fu << 26) | ((uint32_t)rt << 16) | ((uint32_t)imm & 0xFFFF); }
static uint32_t ORI(int rt, int rs, int imm) { return (0x0Du << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)imm & 0xFFFF); }
static uint32_t LW(int rt, int off, int rs) { return (0x23u << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)off & 0xFFFF); }
static uint32_t SW(int rt, int off, int rs) { return (0x2Bu << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)off & 0xFFFF); }
static uint32_t SLL(int rd, int rt, int sa) { return ((uint32_t)rt << 16) | ((uint32_t)rd << 11) | ((uint32_t)sa << 6); }
static uint32_t SLTI(int rt, int rs, int imm) { return (0x0Au << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)imm & 0xFFFF); }
static uint32_t JAL(uint32_t addr) { return (0x03u << 26) | ((addr >> 2) & 0x3FFFFFF); }
static uint32_t MULT(int rs, int rt) { return ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | 0x18; }
static uint32_t MFLO(int rd) { return ((uint32_t)rd << 11) | 0x12; }

static int run_one(const char *name, const uint32_t *prog, int n, const jit_state *in,
                   jit_state *out_jit, jit_state *out_ref) {
    uint8_t *mem = calloc(1, 65536);
    jit_state a = *in, b = *in;
    a.mem = b.mem = mem;
    jit_program *p = jit_program_new(prog, n, 0x1000);
    jit_run(p, &a, 0x1000);
    jit_interpret(p, &b, 0x1000);

    int ok = 1;
    for (int i = 0; i < 32; i++) if (a.r[i] != b.r[i]) ok = 0;
    printf("%-30s %s", name, ok ? "OK" : "DIFERENTE");
    if (!ok) {
        printf("\n");
        for (int i = 0; i < 32; i++) if (a.r[i] != b.r[i]) printf("   r%-2d jit %08X ref %08X\n", i, a.r[i], b.r[i]);
    } else printf("   (v0=%u)\n", a.r[2]);
    *out_jit = a; *out_ref = b;
    jit_program_free(p);
    free(mem);
    return ok;
}

int main(void) {
    int ok = 1;
    jit_state in, a, b;

    memset(&in, 0, sizeof in);
    {
        uint32_t prog[] = { ADDIU(3,3,1), ADDU(1,1,3), BNE(3,2,-3), 0, JR(31), 0 };
        in.r[1]=0; in.r[2]=10; in.r[3]=0; in.r[31]=0;
        ok &= run_one("bucle suma 1..10", prog, 6, &in, &a, &b);
        printf("   suma = %u (esperado 55) %s\n", a.r[1], a.r[1]==55 ? "OK" : "MAL");
        ok &= (a.r[1]==55);
    }
    memset(&in, 0, sizeof in);
    {
        uint32_t prog[] = { LUI(1,0x1234), ORI(1,1,0x5678), SW(1,0,0), LW(2,0,0), JR(31), 0 };
        ok &= run_one("sw/lw", prog, 6, &in, &a, &b);
        printf("   leido = %08X %s\n", a.r[2], a.r[2]==0x12345678u ? "OK" : "MAL");
        ok &= (a.r[2]==0x12345678u);
    }
    {
        uint32_t prog[] = { ADDIU(1,0,1), BEQ(0,0,2), 0, ADDIU(1,0,2), JR(31), 0 };
        ok &= run_one("beq adelante", prog, 6, &in, &a, &b);
        ok &= (a.r[1]==1);
    }
    {
        uint32_t prog[] = { ADDIU(1,0,3), SLL(2,1,4), JR(31), 0 };
        ok &= run_one("sll", prog, 4, &in, &a, &b);
        ok &= (a.r[2]==48);
    }

    /* Factorial recursivo con pila: el programa "de verdad". */
    {
        uint32_t prog[] = {
            ADDIU(29,29,-8),        /* 0  sp -= 8            */
            SW(31,4,29),            /* 1  sw ra, 4(sp)       */
            SW(4,0,29),             /* 2  sw a0, 0(sp)       */
            SLTI(1,4,2),            /* 3  at = a0 < 2        */
            BEQ(1,0,6),             /* 4  if at==0 -> 11     */
            0,                      /* 5  nop                */
            ADDIU(2,0,1),           /* 6  v0 = 1 (base)      */
            LW(31,4,29),            /* 7  lw ra, 4(sp)       */
            ADDIU(29,29,8),         /* 8  sp += 8            */
            JR(31),                 /* 9  return             */
            0,                      /* 10 nop                */
            ADDIU(4,4,-1),          /* 11 a0 -= 1            */
            JAL(0x1000),            /* 12 jal fact           */
            0,                      /* 13 nop                */
            LW(4,0,29),             /* 14 lw a0, 0(sp)       */
            LW(31,4,29),            /* 15 lw ra, 4(sp)       */
            ADDIU(29,29,8),         /* 16 sp += 8            */
            MULT(4,2),              /* 17 mult a0, v0        */
            MFLO(2),                /* 18 v0 = lo            */
            JR(31),                 /* 19 return             */
            0,                      /* 20 nop                */
        };
        memset(&in, 0, sizeof in);
        in.r[29] = 0x8000; in.r[4] = 5; in.r[31] = 0;
        ok &= run_one("factorial recursivo 5!", prog, 21, &in, &a, &b);
        printf("   5! = %u (esperado 120) %s\n", a.r[2], a.r[2]==120 ? "OK" : "MAL");
        ok &= (a.r[2]==120);
    }

    printf(ok ? "\nTODO OK\n" : "\nHAY FALLOS\n");
    return ok ? 0 : 1;
}
