/* Banco del resto de la ISA que usa el juego: SPECIAL3 (ext/ins/seb/seh/
 * bitrev), clz, movz/movn, max/min, madd y la división por cero. Compara JIT
 * contra intérprete y comprueba valores esperados. */
#include "jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t LUI(int rt,int im){return (0x0Fu<<26)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t ORI(int rt,int rs,int im){return (0x0Du<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t ADDIU(int rt,int rs,int im){return (0x09u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t JR(int rs){return ((uint32_t)rs<<21)|0x08;}
static uint32_t S3(int funct,int rt,int rs,int rd,int sa){return (0x1Fu<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)rd<<11)|((uint32_t)sa<<6)|((uint32_t)funct&0x3F);}
static uint32_t SEB(int rd,int rt){return S3(0x20,rt,0,rd,0x10);}
static uint32_t SEH(int rd,int rt){return S3(0x20,rt,0,rd,0x18);}
static uint32_t BITREV(int rd,int rt){return S3(0x20,rt,0,rd,0x14);}
static uint32_t EXT(int rt,int rs,int pos,int size){return S3(0x00,rt,rs,size-1,pos);}
static uint32_t INS(int rt,int rs,int pos,int size){return S3(0x04,rt,rs,pos+size-1,pos);}
static uint32_t CLZ(int rd,int rs){return ((uint32_t)rs<<21)|((uint32_t)rd<<11)|0x16;}
static uint32_t MOVZ(int rd,int rs,int rt){return ((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)rd<<11)|0x0A;}
static uint32_t MOVN(int rd,int rs,int rt){return ((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)rd<<11)|0x0B;}
static uint32_t MAX(int rd,int rs,int rt){return ((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)rd<<11)|0x2C;}
static uint32_t MIN(int rd,int rs,int rt){return ((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)rd<<11)|0x2D;}
static uint32_t SW(int rt,int o,int rs){return (0x2Bu<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t LW(int rt,int o,int rs){return (0x23u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t SLTI(int rt,int rs,int im){return (0x0Au<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t JAL(uint32_t a){return (0x03u<<26)|((a>>2)&0x3FFFFFF);}
static uint32_t BEQ(int rs,int rt,int off){return (0x04u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)off&0xFFFF);}
static uint32_t BNE(int rs,int rt,int off){return (0x05u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)off&0xFFFF);}
static uint32_t BEQL(int rs,int rt,int off){return (0x14u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)off&0xFFFF);}
static uint32_t BNEL(int rs,int rt,int off){return (0x15u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)off&0xFFFF);}
static uint32_t REGIMM(int rs,int rt,int off){return (0x01u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)off&0xFFFF);}
static uint32_t SLT(int rd,int rs,int rt){return ((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)rd<<11)|0x2A;}
static uint32_t MADD(int rs,int rt){return ((uint32_t)rs<<21)|((uint32_t)rt<<16)|0x1C;}
static uint32_t DIV(int rs,int rt){return ((uint32_t)rs<<21)|((uint32_t)rt<<16)|0x1A;}
static uint32_t MTHI(int rs){return ((uint32_t)rs<<21)|0x11;}
static uint32_t MFLO(int rd){return ((uint32_t)rd<<11)|0x12;}
static uint32_t MTLO(int rs){return ((uint32_t)rs<<21)|0x13;}

static int fallos;
static void check(const char *name, uint32_t got, uint32_t want) {
    if (got != want) { printf("   %-22s MAL %08X != %08X\n", name, got, want); fallos++; }
}

int main(void) {
    uint32_t prog[] = {
        ORI(1,0,0x00FF), SEB(2,1),
        ORI(3,0,0xFFFF), SEH(4,3),
        ADDIU(5,0,1), BITREV(6,5),
        LUI(7,0xF0F0), ORI(7,7,0xF0F0), EXT(8,7,4,8),
        ADDIU(9,0,-1), INS(9,0,8,8),
        ADDIU(10,0,1), CLZ(11,10),
        ADDIU(12,0,7), ADDIU(13,0,5), ADDIU(14,0,0), MOVZ(12,13,14),
        ADDIU(15,0,9), ADDIU(16,0,1), ADDIU(17,0,1), MOVN(15,17,16),
        ADDIU(18,0,-5), ADDIU(19,0,3), MAX(20,18,19), MIN(21,18,19),
        /* división por cero: HI/LO no cambian */
        ADDIU(22,0,111), MTHI(22), ADDIU(23,0,222), MTLO(23), MFLO(23),
        ADDIU(24,0,9), DIV(24,0), MFLO(23),
        JR(0), 0,
    };
    uint8_t *m1 = calloc(1, 65536), *m2 = calloc(1, 65536);
    jit_state a, b; memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    a.mem = m1; b.mem = m2;
    jit_program *p = jit_program_new(prog, (int)(sizeof prog / 4), 0x1000);
    jit_run(p, &a, 0x1000);
    jit_interpret(p, &b, 0x1000);
    int ok = 1;
    for (int i = 0; i < 32; i++) if (a.r[i] != b.r[i]) ok = 0;
    if (a.hi != b.hi || a.lo != b.lo) ok = 0;
    printf("%-28s %s\n", "SPECIAL3/clz/movz/max/div", ok ? "OK" : "DIFERENTE");
    if (!ok) {
        for (int i = 0; i < 32; i++) if (a.r[i] != b.r[i]) printf("   r%-2d jit %08X ref %08X\n", i, a.r[i], b.r[i]);
        printf("   hi/lo jit %08X:%08X ref %08X:%08X\n", a.hi, a.lo, b.hi, b.lo);
        fallos++;
    }
    check("seb", a.r[2], 0xFFFFFFFF);
    check("seh", a.r[4], 0xFFFFFFFF);
    check("bitrev", a.r[6], 0x80000000);
    check("ext", a.r[8], 0x0000000F);
    check("ins", a.r[9], 0xFFFF00FF);
    check("clz", a.r[11], 31);
    check("movz", a.r[12], 5);
    check("movn", a.r[15], 1);
    check("max", a.r[20], 3);
    check("min", a.r[21], 0xFFFFFFFB);
    check("div0 conserva lo", a.r[23], 222);
    {   /* bucle con beql/bnel dentro, como el del juego: debe terminar */
        uint32_t d[] = {
            ADDIU(19,0,0), ADDIU(17,0,0), ADDIU(18,0,0), ADDIU(20,0,2),
            BEQL(19,20,8), ADDIU(19,19,1),        /* si s3==s4: slot y a cond */
            ADDIU(17,17,1),
            JAL(0x1048), 0,                        /* helper en el índice 18 */
            BEQL(2,0,3), ADDIU(19,19,1),           /* v0==0: slot y a cond */
            ADDIU(18,18,1), ADDIU(19,19,1),
            SLTI(4,19,5),
            BNE(4,0,-11), 0,                       /* vuelve al índice 4 */
            JR(0), 0,
            ADDIU(2,0,0), 0, JR(31), 0,            /* helper */
        };
        jit_state c; memset(&c, 0, sizeof c);
        uint8_t *m1 = calloc(1, 65536), *m2 = calloc(1, 65536);
        c.mem = m1;
        jit_program *q = jit_program_new(d, (int)(sizeof d / 4), 0x1000);
        jit_run(q, &c, 0x1000);
        jit_state e; memset(&e, 0, sizeof e); e.mem = m2;
        jit_interpret(q, &e, 0x1000);
        printf("bucle likely              %s (s3=%u s1=%u s2=%u)\n",
               (c.r[19] == e.r[19] && c.r[19] == 5 && c.r[17] == 4) ? "OK" : "MAL",
               c.r[19], c.r[17], c.r[18]);
        if (!(c.r[19] == e.r[19] && c.r[19] == 5 && c.r[17] == 4)) fallos++;
        jit_program_free(q); free(m1); free(m2);
    }
    {   /* offset de carga > 0xFFF: no debe truncarse a 12 bits */
        uint32_t d[] = {
            LUI(1,0x1234), ORI(1,1,0x5678),
            SW(1,0x732C,0), LW(2,0x732C,0),
            JR(0), 0,
        };
        jit_state c; memset(&c, 0, sizeof c);
        uint8_t *m1 = calloc(1, 65536), *m2 = calloc(1, 65536);
        c.mem = m1;
        jit_program *q = jit_program_new(d, (int)(sizeof d / 4), 0x1000);
        jit_run(q, &c, 0x1000);
        jit_state e; memset(&e, 0, sizeof e); e.mem = m2;
        jit_interpret(q, &e, 0x1000);
        check("lw offset 0x732C (jit)", c.r[2], 0x12345678);
        check("lw offset 0x732C (ref)", e.r[2], 0x12345678);
        jit_program_free(q); free(m1); free(m2);
    }
    {   /* ramas "likely": el delay slot no se ejecuta si no se toman */
        uint32_t d[] = {
            ADDIU(1,0,0), ADDIU(2,0,1),
            BEQL(1,2,2), ADDIU(3,0,99),        /* no tomada: slot saltado */
            ADDIU(4,0,7),
            ADDIU(1,0,1), ADDIU(2,0,2),
            BNEL(1,2,2), ADDIU(5,0,5),         /* tomada: slot ejecutado */
            ADDIU(6,0,99),
            ADDIU(7,0,7),
            ADDIU(8,0,5),
            REGIMM(8,2,2), ADDIU(9,0,99),      /* bltzl no tomada */
            ADDIU(10,0,10),
            ADDIU(11,0,0),
            REGIMM(11,3,2), ADDIU(12,0,12),    /* bgezl tomada */
            ADDIU(13,0,99),
            ADDIU(14,0,14),
            JR(0), 0,
        };
        jit_state c; memset(&c, 0, sizeof c);
        uint8_t *m1 = calloc(1, 65536), *m2 = calloc(1, 65536);
        c.mem = m1;
        jit_program *q = jit_program_new(d, (int)(sizeof d / 4), 0x1000);
        jit_run(q, &c, 0x1000);
        jit_state e; memset(&e, 0, sizeof e); e.mem = m2;
        jit_interpret(q, &e, 0x1000);
        int same = 1;
        for (int i = 0; i < 32; i++) if (c.r[i] != e.r[i]) same = 0;
        printf("likely JIT/intérprete        %s\n", same ? "OK" : "DIFERENTE");
        if (!same) fallos++;
        check("beql no tomada: slot", c.r[3], 0);
        check("beql sigue", c.r[4], 7);
        check("bnel tomada: slot", c.r[5], 5);
        check("bnel salta", c.r[6], 0);
        check("bnel sigue", c.r[7], 7);
        check("bltzl no tomada: slot", c.r[9], 0);
        check("bltzl sigue", c.r[10], 10);
        check("bgezl tomada: slot", c.r[12], 12);
        check("bgezl salta", c.r[13], 0);
        check("bgezl sigue", c.r[14], 14);
        jit_program_free(q); free(m1); free(m2);
    }
    {   /* el delay slot no debe pisar la condición de la rama */
        uint32_t d[] = {
            ADDIU(1,0,1), ADDIU(2,0,1),
            BEQ(1,2,2), SLT(3,2,1),            /* delay slot usa el temporal de condición */
            ADDIU(4,0,99),                      /* saltada */
            ADDIU(5,0,5),
            JR(0), 0,
        };
        jit_state c; memset(&c, 0, sizeof c);
        c.mem = calloc(1, 65536);
        jit_program *q = jit_program_new(d, (int)(sizeof d / 4), 0x1000);
        jit_run(q, &c, 0x1000);
        check("delay slot slt", c.r[3], 0);
        check("rama tomada", c.r[4], 0);
        check("tras la rama", c.r[5], 5);
        jit_program_free(q); free(c.mem);
    }
    {   /* madd: bloque no compilado por el JIT -> interpretado */
        uint32_t m[] = {
            ADDIU(1,0,222), ADDIU(2,0,111), MTHI(2), MTLO(1), MFLO(1),   /* lo=222 */
            ADDIU(3,0,3), ADDIU(4,0,4), MADD(3,4),
            JR(0), 0,
        };
        jit_state c; memset(&c, 0, sizeof c);
        c.mem = calloc(1, 65536);
        jit_program *q = jit_program_new(m, (int)(sizeof m / 4), 0x1000);
        jit_run(q, &c, 0x1000);
        check("madd lo", c.lo, 234);        /* 222 + 3*4 */
        check("madd hi", c.hi, 111);
        jit_program_free(q); free(c.mem);
    }
    printf(fallos ? "\n%d FALLOS\n" : "\nTODO OK\n", fallos);
    jit_program_free(p); free(m1); free(m2);
    return fallos ? 1 : 0;
}
