/* Prueba del repli por bloque: un bloque con lwl (que el JIT no compila) se
 * interpreta entero y el JIT sigue. El estado final debe coincidir con el
 * intérprete de referencia. */
#include "jit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t LUI(int rt,int im){return (0x0Fu<<26)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t ORI(int rt,int rs,int im){return (0x0Du<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t SW(int rt,int o,int rs){return (0x2Bu<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t LWL(int rt,int o,int rs){return (0x22u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t LWR(int rt,int o,int rs){return (0x26u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t BEQ(int rs,int rt,int o){return (0x04u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t JR(int rs){return ((uint32_t)rs<<21)|0x08;}

int main(void) {
    uint32_t prog[] = {
        LUI(1,0x1234), ORI(1,1,0x5678), SW(1,0,0), BEQ(0,0,2), 0, 0,
        LWL(2,1,0), LWR(2,4,0), JR(31), 0,
    };
    uint8_t *m1 = calloc(1, 65536), *m2 = calloc(1, 65536);
    jit_state a, b; memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    a.mem = m1; b.mem = m2;
    jit_program *p = jit_program_new(prog, 10, 0x1000);
    jit_run(p, &a, 0x1000);
    jit_interpret(p, &b, 0x1000);
    int ok = 1;
    for (int i = 0; i < 32; i++) if (a.r[i] != b.r[i]) ok = 0;
    printf("jit r2=%08X  ref r2=%08X  %s\n", a.r[2], b.r[2], ok ? "OK" : "DIFERENTE");
    jit_program_free(p); free(m1); free(m2);
    return ok ? 0 : 1;
}
