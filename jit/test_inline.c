/* Inlining de hojas minúsculas: un getter de dos instrucciones (`jr $ra` +
 * delay slot) debe ejecutarse dentro del bloque llamante, sin despacho ni
 * prólogo/epílogo. Se ejecuta en aarch64 (qemu). */
#include "jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fallos;
#define CHECK(name, got, want) do { \
    uint32_t _g = (uint32_t)(got), _w = (uint32_t)(want); \
    if (_g != _w) { printf("  %-20s MAL %08X != %08X\n", name, _g, _w); fallos++; } \
} while (0)

int main(void) {
    enum { BASE = 0x1000, WORDS = 0x404 };
    uint32_t *code = calloc(WORDS, sizeof *code);
    int n = 0;
    /* Llamante en 0x1000. */
    code[n++] = (0x09u << 26) | (4u << 16) | 0x123u;              /* addiu a0,0,0x123 */
    code[n++] = (0x03u << 26) | ((0x2000u >> 2) & 0x3FFFFFFu);    /* jal 0x2000 */
    code[n++] = 0;                                                 /* delay slot */
    code[n++] = 0x08u;                                             /* jr $zero: fin */
    code[n++] = 0;
    /* Hoja en 0x2000 (índice 0x400): jr $ra; addiu v0,0,7. */
    code[0x400] = (0x00u << 26) | (31u << 21) | 0x08u;
    code[0x401] = (0x09u << 26) | (2u << 16) | 7u;

    jit_program *p = jit_program_new(code, WORDS, BASE);
    jit_state st;
    memset(&st, 0, sizeof st);
    jit_run(p, &st, BASE);
    CHECK("v0 de la hoja", st.r[2], 7);
    CHECK("a0 intacto", st.r[4], 0x123);
    printf(fallos ? "\n%d FALLOS\n" : "\nTODO OK\n", fallos);
    jit_program_free(p);
    free(code);
    return fallos ? 1 : 0;
}
