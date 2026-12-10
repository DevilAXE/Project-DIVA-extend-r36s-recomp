/* JIT experimental de DIVA extend — módulo independiente del build del juego.
 *
 * Modelo: un programa MIPS (palabras + base), un caché de bloques y un despacho
 * por PC. Cada bloque compila hasta la primera transferencia de control (más su
 * delay slot) y devuelve el PC siguiente. Con eso ya hay funciones, `jal/jalr`,
 * `jr $ra`, recurrencia y pila.
 *
 * Estado: `jit_state` es el banco de registros MIPS + memoria + HI/LO. El JIT
 * todavía NO asigna registros del anfitrión (hito siguiente); cada instrucción
 * carga y guarda su operando.
 */
#ifndef DIVA_JIT_H
#define DIVA_JIT_H

#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint32_t r[32];
    uint8_t *mem;      /* 64 KiB en el banco de pruebas */
    uint32_t hi, lo;
    /* COP1 (solo precisión simple). `f[]` guarda los bits crudos, igual que el
     * recompilado: las conversiones W/S los reinterpretan. */
    float    f[32];
    uint32_t fcr31;
    uint32_t vfpu_cc;      /* condición VFPU (COP2 bvf/bvt) */
} jit_state;

typedef struct jit_program jit_program;
typedef void (*jit_hle_fn)(jit_state *st, uint32_t addr);

/* code[] son palabras consecutivas en base + 4*i. `jit_program_new` copia el
 * código; `jit_program_new_ref` lo referencia (para ejecutar la imagen ya
 * cargada en la memoria del invitado, sin duplicarla). */
jit_program *jit_program_new(const uint32_t *code, int nwords, uint32_t base);
jit_program *jit_program_new_ref(const uint32_t *code, int nwords, uint32_t base);
void jit_program_free(jit_program *p);

/* Una llamada al sistema: `jal addr` llama a una función del anfitrión que lee
 * y escribe st->r y recibe la dirección de destino. Devuelve al pc+8, dentro
 * del mismo bloque. */
void jit_program_add_hle(jit_program *p, uint32_t addr, jit_hle_fn fn);

/* Stubs de importación sin tabla: un destino que sea exactamente `jr $ra; nop`
 * (lo que deja el ELF en un thunk) y que el runtime reconozca como función se
 * entrega a `fn`, que lo despacha al recompilado estático. El predicado evita
 * confundir un `jr $ra` normal dentro de un cuerpo con un thunk. */
void jit_program_set_leaf_hle(jit_program *p, jit_hle_fn fn);
void jit_program_set_leaf_predicate(jit_program *p, int (*is_fn)(uint32_t addr));

/* ---- memoria del runtime ------------------------------------------------
 * En el banco de pruebas `st->mem` es un bloque plano de 64 KiB y el JIT indexa
 * `st->mem + dirección`. En el runtime del juego la dirección del invitado no
 * es un desplazamiento lineal: RAM, VRAM y scratchpad viven en ventanas
 * distintas y hay espejos de caché. Con esto instalado, el JIT resuelve la RAM
 * en línea (el caso normal) y llama a las funciones del puente para el resto.
 *
 * Los punteros los provee `jit_glue.c`; aquí son opacos para no depender del
 * runtime en el banco de pruebas. */
typedef struct {
    uint32_t (*ld8u )(uint32_t addr);
    uint32_t (*ld8s )(uint32_t addr);
    uint32_t (*ld16u)(uint32_t addr);
    uint32_t (*ld16s)(uint32_t addr);
    uint32_t (*ld32 )(uint32_t addr);
    void     (*st8 )(uint32_t addr, uint32_t val);
    void     (*st16)(uint32_t addr, uint32_t val);
    void     (*st32)(uint32_t addr, uint32_t val);
    uint32_t (*lwl)(uint32_t addr, uint32_t old);
    uint32_t (*lwr)(uint32_t addr, uint32_t old);
    void     (*swl)(uint32_t addr, uint32_t val);
    void     (*swr)(uint32_t addr, uint32_t val);
    uint8_t  *ram;          /* base anfitriona de la RAM del invitado */
    uint32_t  ram_base;     /* dirección del invitado de esa base */
    uint32_t  ram_size;
} jit_mem_ops;

void jit_program_set_memory(jit_program *p, const jit_mem_ops *ops);

/* ---- VFPU (COP2/Allegrex) -----------------------------------------------
 * El intérprete no reimplementa el banco vectorial: entrega la palabra a
 * `exec`, que en el juego es `psp_vfpu_exec` sobre `psp_cpu`. El backend
 * aarch64 no emite VFPU todavía: cuando `is` reconoce una palabra, el bloque
 * entero se interpreta (correcto, más lento) en vez de omitirla en silencio. */
typedef struct {
    int  (*is)(uint32_t word);
    void (*exec)(jit_state *st, uint32_t word);
} jit_vfpu_ops;

void jit_program_set_vfpu(jit_program *p, const jit_vfpu_ops *ops);

/* Diagnóstico de rendimiento. */
extern uint64_t g_jit_dispatch, g_jit_native, g_jit_fallback, g_jit_vfpu, g_jit_hle;
void jit_program_hot(jit_program *p, FILE *out, int n);

/* Ejecuta desde `pc` hasta que una transferencia devuelva 0. */
uint32_t jit_run(jit_program *p, jit_state *st, uint32_t pc);

/* Misma semántica, interpretada; referencia para el banco de pruebas. */
uint32_t jit_interpret(jit_program *p, jit_state *st, uint32_t pc);

#endif
