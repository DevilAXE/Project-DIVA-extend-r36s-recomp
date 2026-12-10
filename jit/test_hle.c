/* Prueba del camino HLE del JIT: un `jal` a una dirección del sistema llama a
 * una función del anfitrión que lee/escribe st->r, y el bloque sigue en pc+8. */
#include "jit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t ADDIU(int rt,int rs,int im){return (0x09u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t JR(int rs){return ((uint32_t)rs<<21)|0x08;}
static uint32_t JAL(uint32_t a){return (0x03u<<26)|((a>>2)&0x3FFFFFF);}

static void hle_add(jit_state *st, uint32_t addr) { (void)addr; st->r[2] = st->r[4] + st->r[5]; }

int main(void) {
    uint32_t prog[] = {
        ADDIU(4,0,7), ADDIU(5,0,5), JAL(0x2000), 0,
        ADDIU(31,0,0), JR(31), 0,
    };
    uint8_t *mem = calloc(1, 65536);
    jit_state a, b; memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    a.mem = b.mem = mem;
    jit_program *p = jit_program_new(prog, 7, 0x1000);
    jit_program_add_hle(p, 0x2000, hle_add);
    jit_run(p, &a, 0x1000);
    jit_interpret(p, &b, 0x1000);
    printf("jit v0=%u  ref v0=%u  %s\n", a.r[2], b.r[2],
           (a.r[2] == 12 && b.r[2] == 12) ? "OK" : "MAL");
    jit_program_free(p); free(mem);
    return (a.r[2] == 12 && b.r[2] == 12) ? 0 : 1;
}
