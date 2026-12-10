/* Puente del JIT con el host del juego. Ver jit_host.h.
 *
 * Solo se activa con DIVAEX_JIT=1. En aarch64 ejecuta el invitado con el
 * backend nativo; en x86 usa el intérprete portable (el backend emite
 * aarch64). Los thunks de importación vuelven al recompilado estático
 * (psp_dispatch -> psp_hle_call), así que el HLE no cambia.
 */
#include "jit_host.h"

#include <psprecomp/dispatch.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jit.h"
#include "jit_glue.h"

static jit_program *g_prog;
static uint32_t g_hybrid_funcs[32];
static int g_hybrid_n;

int psp_jit_try(uint32_t entry) {
    if (!g_prog || !g_hybrid_n) return 0;
    int found = 0;
    for (int i = 0; i < g_hybrid_n; i++) if (g_hybrid_funcs[i] == entry) { found = 1; break; }
    if (!found) return 0;
    jit_state st;
    memset(&st, 0, sizeof st);
    jit_glue_state_from_cpu(&st);
    const uint32_t caller_ra = st.r[31];
    st.r[31] = 0xFFFFFFFFu;          /* fuera del programa: el jr $ra lo para */
    jit_run(g_prog, &st, entry);
    st.r[31] = caller_ra;            /* el llamante conserva su $ra invitado */
    jit_glue_state_to_cpu(&st);
    return 1;
}

/* Una llamada del host (hilo, callback, constructor). El invitado no tiene a
 * quién volver: se guarda el $ra del que llama, se pone a cero (como el marco
 * de psp_call_from_host) y se restaura al acabar. */
static void run_guest(uint32_t entry) {
    jit_state st;
    memset(&st, 0, sizeof st);
    jit_glue_state_from_cpu(&st);
    const uint32_t caller_ra = st.r[31];
    st.r[31] = 0;
    jit_run(g_prog, &st, entry);
    st.r[31] = caller_ra;
    jit_glue_state_to_cpu(&st);
}

void jit_host_stats(FILE *out) {
    if (g_prog) jit_program_hot(g_prog, out, 8);
}

void jit_host_init(const psp_module *m) {
    const char *on = getenv("DIVAEX_JIT");
    const char *funcs = getenv("DIVAEX_JIT_FUNCS");
    const int hybrid = funcs && *funcs && (!on || !*on || !strcmp(on, "0"));
    if ((!on || !*on || !strcmp(on, "0")) && !hybrid) return;

#if !defined(__aarch64__)
    /* Anfitrión x86: el backend emite aarch64, así que se usa el intérprete
     * portable. Sirve para depurar la semántica a velocidad nativa. */
#ifdef _WIN32
    _putenv_s("JIT_INTERP", "1");
#else
    setenv("JIT_INTERP", "1", 1);
#endif
    fprintf(stderr, "[jit] anfitrión no aarch64: modo intérprete\n");
#endif
    if (!m || m->mem_end <= m->base || !psp_mem.ram) return;
    const uint32_t span = m->mem_end - m->base;
    uint8_t *img = psp_mem_ptr(m->base, span);
    if (!img) {
        fprintf(stderr, "[jit] la imagen no es contigua (0x%08X..0x%08X)\n", m->base, m->mem_end);
        return;
    }
    g_prog = jit_program_new_ref((const uint32_t *)(const void *)img, (int)(span / 4), m->base);
    jit_glue_set_memory(g_prog);
    jit_glue_set_vfpu(g_prog);
    if (funcs && *funcs) {
        char *buf = strdup(funcs);
        if (buf) {
            for (char *t = strtok(buf, ","); t && g_hybrid_n < 32; t = strtok(NULL, ","))
                g_hybrid_funcs[g_hybrid_n++] = (uint32_t)strtoul(t, NULL, 0);
            free(buf);
        }
        fprintf(stderr, "[jit] híbrido: %d funciones", g_hybrid_n);
        for (int i = 0; i < g_hybrid_n; i++) fprintf(stderr, " %08X", g_hybrid_funcs[i]);
        fprintf(stderr, "\n");
    }
    /* Atajos para las copias del motor: son bucles byte a byte llamados desde
     * cientos de sitios y dominaban el perfil del invitado. */
    jit_program_add_hle(g_prog, 0x089C761Cu, jit_glue_memcpy);
    jit_program_add_hle(g_prog, 0x089C7920u, jit_glue_memset);
    jit_program_set_leaf_hle(g_prog, jit_glue_stub);
    jit_program_set_leaf_predicate(g_prog, jit_glue_is_registered);
    if (!hybrid) psp_guest_call_hook = run_guest;
    fprintf(stderr, "[jit] activo hasta 0x%08X (%u KiB)\n", m->mem_end, span / 1024);
}
