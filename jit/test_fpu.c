/* Banco COP1: ejecuta el mismo programa con el JIT y con el intérprete y exige
 * estado idéntico (GPR + banco f[] + fcr31). Cubre lo que usa el juego:
 * add/sub/mul/div/sqrt/abs/neg/mov, cvt.s.w, trunc.w.s, comparaciones,
 * mfc1/mtc1/cfc1, lwc1/swc1 y bc1f/bc1t. */
#include "jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t LUI(int rt,int im){return (0x0Fu<<26)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t ORI(int rt,int rs,int im){return (0x0Du<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t ADDIU(int rt,int rs,int im){return (0x09u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t JR(int rs){return ((uint32_t)rs<<21)|0x08;}
static uint32_t COP1(int rs,int rt,int fs,int fd,int f){return (0x11u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)fs<<11)|((uint32_t)fd<<6)|((uint32_t)f&0x3F);}
#define MTC1(ft,fs)     COP1(0x04, ft, fs, 0, 0)
#define MFC1(rt,fs)     COP1(0x00, rt, fs, 0, 0)
#define CFC1(rt)        COP1(0x02, rt, 31, 0, 0)
#define ADD_S(fd,fs,ft) COP1(0x10, ft, fs, fd, 0x00)
#define SUB_S(fd,fs,ft) COP1(0x10, ft, fs, fd, 0x01)
#define MUL_S(fd,fs,ft) COP1(0x10, ft, fs, fd, 0x02)
#define DIV_S(fd,fs,ft) COP1(0x10, ft, fs, fd, 0x03)
#define SQRT_S(fd,fs)   COP1(0x10, 0, fs, fd, 0x04)
#define ABS_S(fd,fs)    COP1(0x10, 0, fs, fd, 0x05)
#define NEG_S(fd,fs)    COP1(0x10, 0, fs, fd, 0x07)
#define CVT_W_S(fd,fs)  COP1(0x10, 0, fs, fd, 0x24)
#define TRUNC_W_S(fd,fs)COP1(0x10, 0, fs, fd, 0x0D)
#define CVT_S_W(fd,fs)  COP1(0x14, 0, fs, fd, 0x20)
#define C_EQ_S(fs,ft)   COP1(0x10, ft, fs, 0, 0x32)
#define C_LT_S(fs,ft)   COP1(0x10, ft, fs, 0, 0x3C)
static uint32_t BC1(int t, int off){return (0x11u<<26)|(8u<<21)|((uint32_t)t<<16)|((uint32_t)off&0xFFFF);}
#define LWC1(ft,o,rs)   ((0x31u<<26)|((uint32_t)rs<<21)|((uint32_t)ft<<16)|((uint32_t)o&0xFFFF))
#define SWC1(ft,o,rs)   ((0x39u<<26)|((uint32_t)rs<<21)|((uint32_t)ft<<16)|((uint32_t)o&0xFFFF))

static int fallos;

static uint32_t fbits(const jit_state *s, int i) { uint32_t v; memcpy(&v, &s->f[i], 4); return v; }

static void check(const char *name, uint32_t got, uint32_t want) {
    if (got != want) { printf("   %-24s MAL %08X != %08X\n", name, got, want); fallos++; }
}

static int run_one(const char *name, const uint32_t *prog, int n, jit_state *out) {
    uint8_t *m1 = calloc(1, 65536), *m2 = calloc(1, 65536);
    jit_state a, b; memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    a.mem = m1; b.mem = m2;
    jit_program *p = jit_program_new(prog, n, 0x1000);
    jit_run(p, &a, 0x1000);
    jit_interpret(p, &b, 0x1000);
    int ok = 1;
    for (int i = 0; i < 32; i++) if (a.r[i] != b.r[i]) ok = 0;
    for (int i = 0; i < 32; i++) if (memcmp(&a.f[i], &b.f[i], 4)) ok = 0;
    if (a.fcr31 != b.fcr31) ok = 0;
    printf("%-28s %s\n", name, ok ? "OK" : "DIFERENTE");
    if (!ok) {
        for (int i = 0; i < 32; i++) if (a.r[i] != b.r[i]) printf("   r%-2d jit %08X ref %08X\n", i, a.r[i], b.r[i]);
        for (int i = 0; i < 32; i++) if (memcmp(&a.f[i], &b.f[i], 4)) printf("   f%-2d jit %08X ref %08X\n", i, fbits(&a,i), fbits(&b,i));
        if (a.fcr31 != b.fcr31) printf("   fcr31 jit %08X ref %08X\n", a.fcr31, b.fcr31);
        fallos++;
    }
    if (out) *out = a;
    jit_program_free(p); free(m1); free(m2);
    return ok;
}

int main(void) {
    {   /* aritmética y conversiones */
        uint32_t prog[] = {
            LUI(1,0x4040), MTC1(1,0),               /* f0 = 3.0 */
            LUI(2,0x4080), MTC1(2,1),               /* f1 = 4.0 */
            ADD_S(2,0,1), MUL_S(3,2,1), DIV_S(4,3,1),
            SQRT_S(5,1), ABS_S(6,0), NEG_S(7,0),
            MFC1(3,2), MFC1(4,3), MFC1(5,5),
            C_EQ_S(0,0), CFC1(6),
            C_LT_S(5,1), CFC1(7),
            C_LT_S(1,5), CFC1(8),
            ORI(9,0,5), MTC1(9,7), CVT_S_W(8,7), MFC1(10,8),
            TRUNC_W_S(9,8), MFC1(11,9), CVT_W_S(10,8), MFC1(12,10),
            ORI(13,0,0x100),
            SWC1(2,0,13),
            LWC1(11,0,13), MFC1(14,11),
            JR(0), 0,
        };
        jit_state s;
        run_one("aritmética y conversiones", prog, (int)(sizeof prog / 4), &s);
        check("r3 add", s.r[3], 0x40E00000);          /* 7.0 */
        check("r4 mul", s.r[4], 0x41E00000);          /* 28.0 */
        check("r5 sqrt", s.r[5], 0x40000000);         /* 2.0 */
        check("r6 c.eq", s.r[6], 0x00800000);
        check("r7 c.lt", s.r[7], 0x00800000);
        check("r8 !c.lt", s.r[8], 0);
        check("r10 cvt.s.w", s.r[10], 0x40A00000);    /* 5.0 */
        check("r11 trunc.w.s", s.r[11], 5);
        check("r12 cvt.w.s", s.r[12], 5);
        check("r14 lwc1", s.r[14], 0x40E00000);       /* 7.0 */
    }
    {   /* ramas sobre la condición */
        uint32_t prog[] = {
            LUI(1,0x3F80), MTC1(1,0),               /* f0 = 1.0 */
            C_EQ_S(0,0),
            BC1(1,2),                               /* bc1t: tomada */
            ADDIU(2,0,0),                           /* delay slot */
            ADDIU(2,0,1),                           /* saltada */
            BC1(0,2),                               /* bc1f: no tomada */
            ADDIU(3,0,7),                           /* delay slot */
            ADDIU(3,0,8),                           /* no tomada: se ejecuta */
            JR(0), 0,
        };
        jit_state s;
        run_one("bc1t/bc1f", prog, (int)(sizeof prog / 4), &s);
        check("r2 bc1t", s.r[2], 0);
        check("r3 bc1f", s.r[3], 8);
    }
    printf(fallos ? "\n%d FALLOS\n" : "\nTODO OK\n", fallos);
    return fallos ? 1 : 0;
}
