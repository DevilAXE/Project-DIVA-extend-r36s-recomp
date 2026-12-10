/* Puente entre el JIT y el runtime de psprecomp.
 *
 * Todo lo dependiente del juego vive aquí: el estado `jit_state` se sincroniza
 * con `psp_cpu`, la memoria plana se sustituye por el mapa de `psp_mem`, y los
 * stubs de importación se conectan al despachador estático (que a su vez llama
 * al HLE por NID).  El backend no incluye nada del runtime.
 */
#ifndef DIVA_JIT_GLUE_H
#define DIVA_JIT_GLUE_H

#include "jit.h"

#include <stdint.h>

/* Instala la memoria del runtime en el programa. Debe llamarse después de
 * psp_mem_init() y antes de ejecutar. */
void jit_glue_set_memory(jit_program *p);

/* Instala la ejecución VFPU: la palabra se decodifica y ejecuta sobre
 * psp_cpu (registros vectoriales incluidos) desde el intérprete. */
void jit_glue_set_vfpu(jit_program *p);

/* Copia GPR + HI/LO entre el banco del JIT y psp_cpu (r[0] queda a cero). */
void jit_glue_state_from_cpu(jit_state *st);
void jit_glue_state_to_cpu(const jit_state *st);

/* Cualquier salto a una dirección de [lo,hi) (los thunks de importación, de 8
 * bytes) despacha al recompilado estático: psp_import_* → psp_hle_call(NID). */
void jit_glue_add_stub_range(jit_program *p, uint32_t lo, uint32_t hi);

/* Callback HLE de un stub: sincroniza el estado, despacha y vuelve. */
void jit_glue_stub(jit_state *st, uint32_t addr);

/* Diagnóstico: contadores y bloques calientes (si el JIT está activo). */
void jit_host_stats(FILE *out);

/* memcpy/memset del invitado interceptados como HLE. */
void jit_glue_memcpy(jit_state *st, uint32_t addr);
void jit_glue_memset(jit_state *st, uint32_t addr);

/* Predicado para el JIT: ¿la dirección es una función registrada? Así un
 * `jr $ra` normal dentro de un cuerpo no se confunde con un thunk. */
int jit_glue_is_registered(uint32_t addr);

#endif /* DIVA_JIT_GLUE_H */
