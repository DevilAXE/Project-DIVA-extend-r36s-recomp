/* Banco del puente JIT ↔ runtime, sin el juego: levanta un mapa PSP mínimo
 * (RAM + VRAM + scratchpad), ejecuta código con el JIT en modo runtime y
 * comprueba memoria, estado y el camino de los stubs de importación. */
#include "jit_glue.h"

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/dispatch.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- símbolos del runtime que el puente toca ---------------------------- */
psp_cpu_state psp_cpu;
/* El banco no ejecuta VFPU: el puente lo pide, pero aquí no hay vectorial. */
int psp_vfpu_is(uint32_t w) { (void)w; return 0; }
int psp_vfpu_exec(uint32_t w, uint32_t *r) { (void)w; (void)r; return 0; }
psp_memory psp_mem;
int psp_mem_watch_on;
uint8_t *psp_mem_module;
uint32_t psp_mem_module_base, psp_mem_module_size;

static uint8_t *map(uint32_t addr, uint32_t size) {
    const uint32_t a = addr & PSP_ADDR_MASK;
    uint32_t off;
    off = a - PSP_RAM_BASE;
    if (size <= PSP_RAM_SIZE && off <= PSP_RAM_SIZE - size) return psp_mem.ram + off;
    off = a - PSP_VRAM_BASE;
    if (size <= PSP_VRAM_SIZE && off <= PSP_VRAM_SIZE - size) return psp_mem.vram + off;
    off = a - PSP_SCRATCH_BASE;
    if (size <= PSP_SCRATCH_SIZE && off <= PSP_SCRATCH_SIZE - size) return psp_mem.scratch + off;
    return NULL;
}
uint8_t  psp_read8_slow (uint32_t a) { uint8_t *p = map(a, 1); return p ? *p : 0; }
uint16_t psp_read16_slow(uint32_t a) { uint16_t *p = (uint16_t *)map(a, 2); return p ? *p : 0; }
uint32_t psp_read32_slow(uint32_t a) { uint32_t *p = (uint32_t *)map(a, 4); return p ? *p : 0; }
void psp_write8_slow (uint32_t a, uint8_t  v) { uint8_t  *p = map(a, 1); if (p) *p = v; }
void psp_write16_slow(uint32_t a, uint16_t v) { uint16_t *p = (uint16_t *)map(a, 2); if (p) *p = v; }
void psp_write32_slow(uint32_t a, uint32_t v) { uint32_t *p = (uint32_t *)map(a, 4); if (p) *p = v; }

psp_fn_t psp_lookup(uint32_t addr) { return addr == 0x08BE8400 ? (psp_fn_t)1 : NULL; }

static uint32_t g_dispatched;
void psp_dispatch(uint32_t addr) {
    g_dispatched = addr;
    psp_cpu.r[2] = 0x55;             /* como si el HLE hubiera devuelto 0x55 */
}

/* ---- instrucciones ------------------------------------------------------ */
static uint32_t LUI(int rt,int im){return (0x0Fu<<26)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t ORI(int rt,int rs,int im){return (0x0Du<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t ADDIU(int rt,int rs,int im){return (0x09u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)im&0xFFFF);}
static uint32_t LW(int rt,int o,int rs){return (0x23u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t SW(int rt,int o,int rs){return (0x2Bu<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t LB(int rt,int o,int rs){return (0x20u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t LBU(int rt,int o,int rs){return (0x24u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t LH(int rt,int o,int rs){return (0x21u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t LHU(int rt,int o,int rs){return (0x25u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t SB(int rt,int o,int rs){return (0x28u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t SH(int rt,int o,int rs){return (0x29u<<26)|((uint32_t)rs<<21)|((uint32_t)rt<<16)|((uint32_t)o&0xFFFF);}
static uint32_t JAL(uint32_t a){return (0x03u<<26)|((a>>2)&0x3FFFFFF);}
static uint32_t JR(int rs){return ((uint32_t)rs<<21)|0x08;}

#define PROG_ADDR 0x08804000u
#define PROG_WORDS 64

static uint32_t *guest(uint32_t addr) {
    return (uint32_t *)(void *)(psp_mem.ram + (addr - PSP_RAM_BASE));
}

static int fallos;

static void check(const char *name, uint32_t got, uint32_t want) {
    if (got != want) { printf("  %-28s MAL   %08X != %08X\n", name, got, want); fallos++; }
    else printf("  %-28s OK    %08X\n", name, got);
}

int main(void) {
    psp_mem.ram = calloc(1, PSP_RAM_SIZE);
    psp_mem.vram = calloc(1, PSP_VRAM_SIZE);
    psp_mem.scratch = calloc(1, PSP_SCRATCH_SIZE);
    if (!psp_mem.ram || !psp_mem.vram || !psp_mem.scratch) return 1;

    /* Datos conocidos en VRAM (fuera de RAM: fuerza el camino del puente). */
    *(uint32_t *)(psp_mem.vram + 0x100) = 0xDEADBEEF;
    *(uint32_t *)(psp_mem.scratch + 0x20) = 0x0BADF00D;

    memset(&psp_cpu, 0, sizeof psp_cpu);
    psp_cpu.r[31] = 0;               /* fin del programa de prueba */

    /* ---- memoria: lw/sw, bytes, medias, VRAM y scratchpad ---- */
    uint32_t *p = guest(PROG_ADDR);
    int n = 0;
    p[n++] = LUI(1,0x1234); p[n++] = ORI(1,1,0x5678);
    p[n++] = LUI(2,0x0880); p[n++] = ORI(2,2,0x5000);
    p[n++] = SW(1,0,2);
    p[n++] = LW(3,0,2);
    p[n++] = ORI(1,0,0x00FF); p[n++] = SB(1,16,2);
    p[n++] = LB(4,16,2);
    p[n++] = LUI(5,0x0400); p[n++] = ORI(5,5,0x0100);
    p[n++] = LW(6,0,5);              /* VRAM: camino lento */
    p[n++] = ORI(1,0,0xBEEF); p[n++] = SH(1,18,2);
    p[n++] = LHU(7,18,2);
    p[n++] = LUI(5,0x0001); p[n++] = ORI(5,5,0x0020);
    p[n++] = LW(8,0,5);              /* scratchpad: camino lento */
    p[n++] = JR(0); p[n++] = 0;

    jit_program *prog = jit_program_new_ref(guest(PROG_ADDR), PROG_WORDS, PROG_ADDR);
    jit_glue_set_memory(prog);

    jit_state st; memset(&st, 0, sizeof st);
    jit_glue_state_from_cpu(&st);
    uint32_t next = jit_run(prog, &st, PROG_ADDR);
    jit_glue_state_to_cpu(&st);

    printf("memoria del runtime (next=%u)\n", next);
    check("ram[0x08805000]", *(uint32_t *)map(0x08805000, 4), 0x12345678);
    check("r3 lw", psp_cpu.r[3], 0x12345678);
    check("r4 lb sign", psp_cpu.r[4], 0xFFFFFFFF);
    check("r6 lw vram", psp_cpu.r[6], 0xDEADBEEF);
    check("r7 lhu", psp_cpu.r[7], 0xBEEF);
    check("r8 lw scratch", psp_cpu.r[8], 0x0BADF00D);
    jit_program_free(prog);

    /* ---- HLE: jal a un stub de importación ---- */
    memset(&psp_cpu, 0, sizeof psp_cpu);
    p = guest(PROG_ADDR);
    n = 0;
    p[n++] = ADDIU(4,0,7); p[n++] = ADDIU(5,0,5);
    p[n++] = JAL(0x08BE8400); p[n++] = 0;
    p[n++] = ADDIU(3,0,9);
    p[n++] = JR(0); p[n++] = 0;

    prog = jit_program_new_ref(guest(PROG_ADDR), PROG_WORDS, PROG_ADDR);
    jit_glue_set_memory(prog);
    jit_glue_add_stub_range(prog, 0x08BE83F0, 0x08BE8410);

    memset(&st, 0, sizeof st);
    jit_glue_state_from_cpu(&st);
    g_dispatched = 0;
    jit_run(prog, &st, PROG_ADDR);
    jit_glue_state_to_cpu(&st);

    printf("stub de importación\n");
    check("dirección despachada", g_dispatched, 0x08BE8400);
    check("v0 del HLE", psp_cpu.r[2], 0x55);
    check("continuación pc+8", psp_cpu.r[3], 9);
    jit_program_free(prog);

    /* ---- memcpy/memset del invitado interceptados ---- */
    {
        const uint32_t src = 0x08801000, dst = 0x08802000;
        uint8_t *ram = psp_mem.ram;

        memset(&psp_cpu, 0, sizeof psp_cpu);
        memcpy(ram + (src - PSP_RAM_BASE), "ABCDEFGH", 8);
        p = guest(PROG_ADDR); n = 0;
        p[n++] = JAL(0x089C761C); p[n++] = 0;
        p[n++] = JR(0); p[n++] = 0;
        prog = jit_program_new_ref(guest(PROG_ADDR), PROG_WORDS, PROG_ADDR);
        jit_glue_set_memory(prog);
        jit_program_add_hle(prog, 0x089C761C, jit_glue_memcpy);
        memset(&st, 0, sizeof st);
        st.r[4] = dst; st.r[5] = src; st.r[6] = 8;
        jit_run(prog, &st, PROG_ADDR);
        printf("memcpy del invitado\n");
        check("memcpy v0", st.r[2], dst);
        check("memcpy bytes", memcmp(ram + (dst - PSP_RAM_BASE), "ABCDEFGH", 8), 0);
        jit_program_free(prog);

        p = guest(PROG_ADDR); n = 0;
        p[n++] = JAL(0x089C7920); p[n++] = 0;
        p[n++] = JR(0); p[n++] = 0;
        prog = jit_program_new_ref(guest(PROG_ADDR), PROG_WORDS, PROG_ADDR);
        jit_glue_set_memory(prog);
        jit_program_add_hle(prog, 0x089C7920, jit_glue_memset);
        memset(&st, 0, sizeof st);
        st.r[4] = dst; st.r[5] = 0x5A; st.r[6] = 4;
        jit_run(prog, &st, PROG_ADDR);
        printf("memset del invitado\n");
        check("memset v0", st.r[2], dst);
        check("memset bytes", *(uint32_t *)(ram + (dst - PSP_RAM_BASE)), 0x5A5A5A5A);
        jit_program_free(prog);
    }

    free(psp_mem.ram); free(psp_mem.vram); free(psp_mem.scratch);
    printf(fallos ? "\n%d FALLOS\n" : "\nTODO OK\n", fallos);
    return fallos ? 1 : 0;
}
