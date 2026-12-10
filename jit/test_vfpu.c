/* VFPU dentro de un bloque compilado: comprueba que la llamada al ayudante
 * conserva la ABI del JIT, que el GPR base de lv/sv se vuelca antes y que el
 * destino de mfv se recarga después. Se ejecuta en aarch64 (qemu). */
#include "jit.h"

#include <stdio.h>
#include <string.h>

static int called;
static uint32_t seen_base;

#define MAGIC_ARITH 0x60000000u                              /* op 0x18 */
#define MAGIC_LV    ((0x32u << 26) | (1u << 21))              /* lv.s base r1 */
#define MAGIC_MFV   ((0x12u << 26) | (3u << 21) | (2u << 16)) /* mfv rt=r2 */

static int fake_is(uint32_t w) {
    return w == MAGIC_ARITH || w == MAGIC_LV || w == MAGIC_MFV;
}

/* Como el VFPU real: la aritmética y lv.s no tocan GPR; mfv sí escribe rt. */
static void fake_exec(jit_state *st, uint32_t w) {
    called++;
    if (w == MAGIC_LV) seen_base = st->r[1];         /* debe venir volcado */
    else if (w == MAGIC_MFV) st->r[2] = 0x42;
}

static const jit_vfpu_ops ops = { fake_is, fake_exec };

static int fallos;
#define CHECK(name, got, want) do { \
    uint32_t _g = (uint32_t)(got), _w = (uint32_t)(want); \
    if (_g != _w) { printf("  %-24s MAL %08X != %08X\n", name, _g, _w); fallos++; } \
} while (0)

static void run(const char *name, uint32_t magic, uint32_t r1,
                uint32_t want, uint32_t want_base) {
    for (int interp = 0; interp <= 1; interp++) {
        uint32_t code[7];
        int n = 0;
        code[n++] = (0x09u << 26) | (1u << 16) | (r1 & 0xFFFFu);      /* addiu r1,0,r1 */
        code[n++] = (0x09u << 26) | (2u << 16) | 8u;                  /* addiu r2,0,8 */
        code[n++] = magic;
        code[n++] = (0x00u << 26) | (1u << 21) | (2u << 16) | (3u << 11) | 0x21u; /* addu r3,r1,r2 */
        code[n++] = (0x00u << 26) | (31u << 11) | 0x08u;               /* jr ra */
        code[n++] = 0;

        jit_program *p = jit_program_new(code, n, 0x1000);
        jit_program_set_vfpu(p, &ops);
        jit_state st;
        memset(&st, 0, sizeof st);
        st.r[31] = 0;
        called = 0; seen_base = 0;
        if (interp) jit_interpret(p, &st, 0x1000);
        else        jit_run(p, &st, 0x1000);
        char label[64];
        snprintf(label, sizeof label, "%s %s", name, interp ? "interp" : "jit");
        CHECK(label, st.r[3], want);
        CHECK("llamada VFPU", called, 1);
        if (want_base) CHECK("base de lv.s", seen_base, want_base);
        jit_program_free(p);
    }
}

int main(void) {
    run("aritmética", MAGIC_ARITH, 7, 7 + 8, 0);
    run("lv.s base", MAGIC_LV, 0x1000, 0x1000 + 8, 0x1000);
    run("mfv destino", MAGIC_MFV, 7, 7 + 0x42, 0);
    printf(fallos ? "\n%d FALLOS\n" : "\nTODO OK\n", fallos);
    return fallos ? 1 : 0;
}
