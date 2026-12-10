/* Contraste del intérprete con los ayudantes del recompilado estático
 * (recomp_rt.h), que son la referencia real del juego. Se ejecuta en el
 * anfitrión (x86) y no necesita QEMU. */
#include "jit.h"

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/recomp_rt.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

psp_cpu_state psp_cpu;
psp_memory psp_mem;
int psp_mem_watch_on;
uint8_t *psp_mem_module;
uint32_t psp_mem_module_base, psp_mem_module_size;

static uint8_t *map(uint32_t a, uint32_t size) {
    const uint32_t x = a & PSP_ADDR_MASK; uint32_t off;
    off = x - PSP_RAM_BASE;
    if (size <= PSP_RAM_SIZE && off <= PSP_RAM_SIZE - size) return psp_mem.ram + off;
    off = x - PSP_VRAM_BASE;
    if (size <= PSP_VRAM_SIZE && off <= PSP_VRAM_SIZE - size) return psp_mem.vram + off;
    return NULL;
}
uint8_t  psp_read8_slow (uint32_t a) { uint8_t *p = map(a,1); return p ? *p : 0; }
uint16_t psp_read16_slow(uint32_t a) { uint16_t *p = (uint16_t *)map(a,2); return p ? *p : 0; }
uint32_t psp_read32_slow(uint32_t a) { uint32_t *p = (uint32_t *)map(a,4); return p ? *p : 0; }
void psp_write8_slow (uint32_t a, uint8_t v)  { uint8_t *p = map(a,1); if (p) *p = v; }
void psp_write16_slow(uint32_t a, uint16_t v) { uint16_t *p = (uint16_t *)map(a,2); if (p) *p = v; }
void psp_write32_slow(uint32_t a, uint32_t v) { uint32_t *p = (uint32_t *)map(a,4); if (p) *p = v; }

static int fallos;
#define CHECK(name, got, want) do { \
    uint32_t _g = (uint32_t)(got), _w = (uint32_t)(want); \
    if (_g != _w) { printf("  %-24s MAL %08X != %08X\n", name, _g, _w); fallos++; } \
} while (0)

static uint32_t R(int a,int b,int c,int d,int e,int f){return ((uint32_t)a<<26)|((uint32_t)b<<21)|((uint32_t)c<<16)|((uint32_t)d<<11)|((uint32_t)e<<6)|(uint32_t)f;}
#define JR0 (0x08u)

static void run1(const uint32_t *prog, int n, jit_state *st) {
    jit_program *p = jit_program_new(prog, n, 0x1000);
    jit_interpret(p, st, 0x1000);
    jit_program_free(p);
}

static uint32_t rnd(void) { return ((uint32_t)rand() << 16) ^ (uint32_t)rand(); }

/* Ramas likely: el delay slot solo se ejecuta si la rama se toma. El bucle de
 * fundido de DIVA extend usa bc1fl con `mov.s f20,f22` en el slot; ejecutarlo
 * de más recortaba el fundido y reiniciaba la escena. */
static void likely_tests(void) {
    uint32_t code[6];
    jit_state st;
    memset(&st, 0, sizeof st);
    st.r[31] = 0;
    jit_program *p;

    /* c.lt.s f0,f1 ; bc1fl +1 ; addiu r2,0,0x5555 ; jr ra */
    code[0] = (0x11u << 26) | (0x10u << 21) | (1u << 16) | (0u << 11) | 0x3Cu;
    code[1] = (0x11u << 26) | (0x08u << 21) | (2u << 16) | 1u;   /* bc1fl */
    code[2] = (0x09u << 26) | (2u << 16) | 0x5555u;              /* delay slot */
    code[3] = (0x00u << 26) | (31u << 11) | 0x08u;               /* jr ra */
    code[4] = 0;
    p = jit_program_new(code, 5, 0x1000);
    st.f[0] = 0.0f; st.f[1] = 1.0f; st.r[2] = 0xAAAA;            /* condición cierta */
    jit_interpret(p, &st, 0x1000);
    CHECK("bc1fl no tomada", st.r[2], 0xAAAA);
    st.r[31] = 0; st.f[0] = 1.0f; st.f[1] = 0.0f; st.r[2] = 0xAAAA;
    jit_interpret(p, &st, 0x1000);                               /* condición falsa */
    CHECK("bc1fl tomada", st.r[2], 0x5555);

    code[1] = (0x11u << 26) | (0x08u << 21) | (3u << 16) | 1u;   /* bc1tl */
    jit_program_free(p);
    p = jit_program_new(code, 5, 0x1000);   /* el programa copia el código */
    st.r[31] = 0; st.f[0] = 0.0f; st.f[1] = 1.0f; st.r[2] = 0xAAAA;
    jit_interpret(p, &st, 0x1000);                               /* tomada */
    CHECK("bc1tl tomada", st.r[2], 0x5555);
    st.r[31] = 0; st.f[0] = 1.0f; st.f[1] = 0.0f; st.r[2] = 0xAAAA;
    jit_interpret(p, &st, 0x1000);                               /* no tomada */
    CHECK("bc1tl no tomada", st.r[2], 0xAAAA);
    jit_program_free(p);

    /* bvfl/bvtl (COP2): misma regla, condición en vfpu_cc. El c.lt.s previo no
     * importa; se deja como relleno ejecutable. */
    code[1] = (0x12u << 26) | (0x08u << 21) | (2u << 16) | 1u;   /* bvfl */
    p = jit_program_new(code, 5, 0x1000);
    st.r[31] = 0; st.vfpu_cc = 1; st.r[2] = 0xAAAA;              /* cierta: no tomada */
    jit_interpret(p, &st, 0x1000);
    CHECK("bvfl no tomada", st.r[2], 0xAAAA);
    st.r[31] = 0; st.vfpu_cc = 0; st.r[2] = 0xAAAA;              /* falsa: tomada */
    jit_interpret(p, &st, 0x1000);
    CHECK("bvfl tomada", st.r[2], 0x5555);
    jit_program_free(p);
}

int main(void) {
    psp_mem.ram = calloc(1, PSP_RAM_SIZE);
    psp_mem.vram = calloc(1, PSP_VRAM_SIZE);
    psp_mem.scratch = calloc(1, PSP_SCRATCH_SIZE);
    uint8_t *mem = calloc(1, 65536);
    jit_state st; memset(&st, 0, sizeof st); st.mem = mem;
    uint32_t prog[2];

    likely_tests();
    srand(12345);
    for (int it = 0; it < 20000; it++) {
        uint32_t a = rnd(), b = rnd(), c = rnd();

        /* clz / clo / seb / seh / bitrev / wsbh */
        st.r[1] = a; prog[0] = R(0,1,0,2,0,0x16); prog[1] = JR0;
        run1(prog,2,&st); CHECK("clz", st.r[2], psp_clz(a));
        st.r[1] = a; prog[0] = R(0,1,0,2,0,0x17); run1(prog,2,&st); CHECK("clo", st.r[2], psp_clo(a));
        st.r[1] = a; prog[0] = R(0x1f,0,1,2,0x10,0x20); run1(prog,2,&st); CHECK("seb", st.r[2], psp_seb(a));
        st.r[1] = a; prog[0] = R(0x1f,0,1,2,0x18,0x20); run1(prog,2,&st); CHECK("seh", st.r[2], psp_seh(a));
        st.r[1] = a; prog[0] = R(0x1f,0,1,2,0x14,0x20); run1(prog,2,&st); CHECK("bitrev", st.r[2], psp_bitrev(a));
        st.r[1] = a; prog[0] = R(0x1f,0,1,2,0x02,0x20); run1(prog,2,&st); CHECK("wsbh", st.r[2], psp_wsbh(a));
        { unsigned pos = it & 31, size = 1 + ((it >> 5) & 31); if (pos + size > 32) size = 32 - pos;
          st.r[1] = a; prog[0] = R(0x1f,1,0,2,pos,0x00) | ((size-1) << 11); /* rd=size-1 */
          /* el campo rd son bits 15..11: R() ya lo pone; rehacer */
          prog[0] = (0x1fu<<26)|((uint32_t)1<<21)|((uint32_t)2<<16)|((uint32_t)(size-1)<<11)|((uint32_t)pos<<6);
          run1(prog,2,&st); CHECK("ext", st.r[2], psp_ext(a,pos,size));
          st.r[2] = b; st.r[1] = a;
          prog[0] = (0x1fu<<26)|((uint32_t)1<<21)|((uint32_t)2<<16)|((uint32_t)(pos+size-1)<<11)|((uint32_t)pos<<6)|0x04;
          run1(prog,2,&st); CHECK("ins", st.r[2], psp_ins(b,a,pos,size));
        }

        /* desplazamientos variables */
        st.r[1]=a; st.r[2]=b & 63;
        prog[0]=R(0,2,1,3,0,0x04); run1(prog,2,&st); CHECK("sllv", st.r[3], psp_sll(a, b));
        st.r[1]=a; st.r[2]=b & 63; prog[0]=R(0,2,1,3,0,0x06); run1(prog,2,&st); CHECK("srlv", st.r[3], psp_srl(a, b));
        st.r[1]=a; st.r[2]=b & 63; prog[0]=R(0,2,1,3,0,0x07); run1(prog,2,&st); CHECK("srav", st.r[3], psp_sra(a, b));

        /* max/min, movz/movn */
        st.r[1]=a; st.r[2]=b; prog[0]=R(0,1,2,3,0,0x2c); run1(prog,2,&st); CHECK("max", st.r[3], psp_max(a,b));
        st.r[1]=a; st.r[2]=b; prog[0]=R(0,1,2,3,0,0x2d); run1(prog,2,&st); CHECK("min", st.r[3], psp_min(a,b));
        st.r[1]=a; st.r[2]=0; st.r[3]=b; prog[0]=R(0,1,2,3,0,0x0a); run1(prog,2,&st); CHECK("movz", st.r[3], a);
        st.r[1]=a; st.r[2]=0; st.r[3]=b; prog[0]=R(0,1,2,3,0,0x0b); run1(prog,2,&st); CHECK("movn", st.r[3], b);
        st.r[1]=a; st.r[2]=5; st.r[3]=b; prog[0]=R(0,1,2,3,0,0x0a); run1(prog,2,&st); CHECK("movz=0", st.r[3], b);
        st.r[1]=a; st.r[2]=5; st.r[3]=b; prog[0]=R(0,1,2,3,0,0x0b); run1(prog,2,&st); CHECK("movn!=0", st.r[3], a);

        /* mult/div y HI/LO */
        st.r[1]=a; st.r[2]=b;
        prog[0]=R(0,1,2,0,0,0x18); run1(prog,2,&st);
        { int64_t v=(int64_t)(int32_t)a*(int32_t)b; CHECK("mult lo", st.lo, (uint32_t)v); CHECK("mult hi", st.hi, (uint32_t)((uint64_t)v>>32)); }
        st.r[1]=a; st.r[2]=b; prog[0]=R(0,1,2,0,0,0x19); run1(prog,2,&st);
        { uint64_t v=(uint64_t)a*b; CHECK("multu lo", st.lo, (uint32_t)v); CHECK("multu hi", st.hi, (uint32_t)(v>>32)); }
        st.r[1]=a; st.r[2]=b;
        prog[0]=R(0,1,2,0,0,0x1a); run1(prog,2,&st);
        if (b) { CHECK("div lo", st.lo, (uint32_t)((int32_t)a/(int32_t)b)); CHECK("div hi", st.hi, (uint32_t)((int32_t)a%(int32_t)b)); }
        st.r[1]=a; st.r[2]=b; prog[0]=R(0,1,2,0,0,0x1b); run1(prog,2,&st);
        if (b) { CHECK("divu lo", st.lo, a/b); CHECK("divu hi", st.hi, a%b); }

    }
    printf(fallos ? "\n%d FALLOS\n" : "\nTODO OK\n", fallos);
    return fallos ? 1 : 0;
}
