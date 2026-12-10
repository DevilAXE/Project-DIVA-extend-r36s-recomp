/* VFPU: contraste del camino NEON (tamaño 4, sin prefijos) con la aritmética
 * escalar de referencia. Se ejecuta en aarch64 (qemu). */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/vfpu.h>

#include <stdio.h>
#include <string.h>

psp_cpu_state psp_cpu;
psp_memory psp_mem;
int psp_mem_watch_on;
uint8_t *psp_mem_module;
uint32_t psp_mem_module_base, psp_mem_module_size;
uint8_t  psp_read8_slow (uint32_t a) { (void)a; return 0; }
uint16_t psp_read16_slow(uint32_t a) { (void)a; return 0; }
uint32_t psp_read32_slow(uint32_t a) { (void)a; return 0; }
float    psp_read_f32_slow(uint32_t a) { (void)a; return 0; }
void psp_write8_slow (uint32_t a, uint8_t v)  { (void)a; (void)v; }
void psp_write16_slow(uint32_t a, uint16_t v) { (void)a; (void)v; }
void psp_write32_slow(uint32_t a, uint32_t v) { (void)a; (void)v; }
void psp_write_f32_slow(uint32_t a, float v)  { (void)a; (void)v; }

static int fallos;
#define CHECK(name, got, want) do { \
    float _g = (got), _w = (want); \
    if (memcmp(&_g, &_w, 4) != 0) { printf("  %-18s MAL %.9g != %.9g\n", name, _g, _w); fallos++; } \
} while (0)

int main(void) {
    const float a[4] = { 1.5f, -2.25f, 0.0f, 3.75f };
    const float b[4] = { 0.5f, 4.0f, -1.0f, 2.0f };
    psp_vfpu_reset();
    for (int i = 0; i < 4; i++) { psp_cpu.v[i] = a[i]; psp_cpu.v[4 + i] = b[i]; }

    psp_vadd(8, 0, 4, 4);
    for (int i = 0; i < 4; i++) CHECK("vadd", psp_cpu.v[8 + i], a[i] + b[i]);
    psp_vsub(8, 0, 4, 4);
    for (int i = 0; i < 4; i++) CHECK("vsub", psp_cpu.v[8 + i], a[i] - b[i]);
    psp_vmul(8, 0, 4, 4);
    for (int i = 0; i < 4; i++) CHECK("vmul", psp_cpu.v[8 + i], a[i] * b[i]);
    psp_vdiv(8, 0, 4, 4);
    for (int i = 0; i < 4; i++) CHECK("vdiv", psp_cpu.v[8 + i], a[i] / b[i]);
    psp_vsge(8, 0, 4, 4);
    for (int i = 0; i < 4; i++) CHECK("vsge", psp_cpu.v[8 + i], a[i] >= b[i] ? 1.0f : 0.0f);
    psp_vslt(8, 0, 4, 4);
    for (int i = 0; i < 4; i++) CHECK("vslt", psp_cpu.v[8 + i], a[i] < b[i] ? 1.0f : 0.0f);
    psp_vscmp(8, 0, 4, 4);
    for (int i = 0; i < 4; i++)
        CHECK("vscmp", psp_cpu.v[8 + i], a[i] < b[i] ? -1.0f : (a[i] > b[i] ? 1.0f : 0.0f));

    psp_cpu.v[4] = 2.0f;
    psp_vscl(8, 0, 4, 4);
    for (int i = 0; i < 4; i++) CHECK("vscl", psp_cpu.v[8 + i], a[i] * 2.0f);

    /* vtfm: matriz 4x4 column-major en v16..v31, vector en v0..v3. */
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++)
            psp_cpu.v[16 + c * 32 + r] = (float)(1 + c * 4 + r);
    for (int i = 0; i < 4; i++) psp_cpu.v[i] = a[i];
    psp_vtfm(4, 16, 0, 4);
    for (int r = 0; r < 4; r++) {
        float sum = 0.0f;
        for (int c = 0; c < 4; c++) sum += (float)(1 + c * 4 + r) * a[c];
        CHECK("vtfm", psp_cpu.v[4 + r], sum);
    }

    printf(fallos ? "\n%d FALLOS\n" : "\nTODO OK\n", fallos);
    return fallos ? 1 : 0;
}
