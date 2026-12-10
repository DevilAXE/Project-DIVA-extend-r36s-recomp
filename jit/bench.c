/* Mide el JIT sobre una vuelta con cuerpo largo (donde el caché de registros
 * debe notarse). Compara dos compilaciones del mismo jit.c. */
#include "jit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t ADDIU(int rt,int rs,int im){return (0x09u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t ADDU(int rd,int rs,int rt){return ((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)rd<<11)|0x21;}
static uint32_t BNE(int rs,int rt,int off){return (0x05u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)off&0xFFFF);}
static uint32_t JR(int rs){return ((uint32_t)rs<<21)|0x08;}

int main(void) {
    enum { N = 100000, ADD = 40 };
    uint32_t prog[64]; int n = 0;
    prog[n++] = ADDIU(3,3,1);
    for (int k = 0; k < ADD; k++) {
        int a = 4 + (k % 20), b = 4 + ((k + 1) % 20);
        prog[n++] = ADDU(a, a, b);
    }
    prog[n++] = BNE(3,2,-(ADD+2));
    prog[n++] = 0;
    prog[n++] = JR(31);
    prog[n++] = 0;

    uint8_t *mem = calloc(1, 65536);
    jit_state st; memset(&st, 0, sizeof st);
    st.mem = mem; st.r[2] = N; st.r[3] = 0;
    for (int i = 4; i < 24; i++) st.r[i] = i;
    st.r[31] = 0;

    jit_program *p = jit_program_new(prog, n, 0x1000);
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    jit_run(p, &st, 0x1000);
    clock_gettime(CLOCK_MONOTONIC, &b);
    double ms = (b.tv_sec-a.tv_sec)*1e3 + (b.tv_nsec-a.tv_nsec)/1e6;
    printf("%d vueltas x %d instr: %.1f ms  (r3=%u)\n", N, ADD+1, ms, st.r[3]);
    jit_program_free(p); free(mem);
    return 0;
}
