/* DivaExtendRecomp: host mínimo para el primer arranque.
 *
 * Carga el EBOOT descifrado, registra el código recompilado, abre la ventana y
 * arranca el módulo. Un watchdog cierra el proceso tras N segundos y escribe el
 * estado en stderr, para depurar el arranque por iteraciones.
 *
 * Adaptado de src/host/main.c de ProjectDivaRecomp (MIT, Rhalekey), sin sus
 * extras (traducción, mods, opciones...), que se añadirán después.
 *
 *   diva_extend <eboot.elf> <carpeta del disco> <carpeta de datos> [segundos]
 */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/module.h>
#include <psprecomp/window.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#include <windows.h>
#else
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef uint64_t ULONGLONG;
typedef int32_t LONG;
typedef struct { long long QuadPart; } LARGE_INTEGER;

#define _strdup strdup
static inline LONG InterlockedIncrement(volatile LONG *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedExchange(volatile LONG *p, LONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static inline uint64_t host_tick_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
#define GetTickCount64 host_tick_ms
static inline void Sleep(unsigned ms) {
    struct timespec ts = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };
    nanosleep(&ts, NULL);
}
static inline void QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1000000000LL; }
static inline void QueryPerformanceCounter(LARGE_INTEGER *c) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    c->QuadPart = (long long)ts.tv_sec * 1000000000LL + (long long)ts.tv_nsec;
}
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_out.h"
#include "settings.h"
#include "sampler.h"

/* En portátiles con dos GPU, Windows da la integrada a todo programa que no pida
 * otra cosa. Estos dos símbolos exportados piden la dedicada a los drivers de
 * NVIDIA (Optimus) y AMD (PowerXpress). Medido en una canción con Iris Xe frente
 * a una RTX 3050: casi todo el tiempo de la GE se iba en el driver de Intel. */
#if defined(_WIN32) && !defined(DIVAEX_INTEGRATED_GPU)   /* la variante de pruebas diva_extend_igpu no la pide */
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif

#include <psprecomp/render.h>
#include "jit_host.h"

/* Captura del lado GL (lo que muestra la ventana), complementaria a la del
 * framebuffer emulado: un renderizador GL puede dibujar escenas que nunca vuelven
 * a la VRAM del juego. */
static char g_gl_shot[1100];
static void on_gl_shot(const uint8_t *bgra, int w, int h) {
    FILE *f = fopen(g_gl_shot, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        const uint8_t rgb[3] = { bgra[i * 4 + 2], bgra[i * 4 + 1], bgra[i * 4 + 0] };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

void psp_recomp_register(void); /* generado: build/generated/divaex_register.c */

/* Lo que el sonido tarda en llegar a la tarjeta (el mismo valor que ProjectDivaRecomp). */
#define AUDIO_LEAD_US 46000u

/* DIVAEX_MUTE=1: el audio sigue su ritmo real, pero a volumen cero (pruebas sin manos). */
static int g_mute;
/* Estadísticas de audio (para el log cada 5 s): bloques, pico de muestra y volumen pedido. */
static volatile LONG g_aud_blocks, g_aud_peak, g_aud_vmax;
static void audio_sink(int slot, const int16_t *samples, uint32_t frames, int stereo, uint32_t vl, uint32_t vr) {
    InterlockedIncrement(&g_aud_blocks);
    {
        const uint32_t n = frames * (stereo ? 2u : 1u);
        int peak = 0;
        for (uint32_t i = 0; i < n; i += 7) { const int a = samples[i] < 0 ? -samples[i] : samples[i]; if (a > peak) peak = a; }
        if (peak > g_aud_peak) g_aud_peak = peak;
        const LONG v = (LONG)(vl > vr ? vl : vr);
        if (v > g_aud_vmax) g_aud_vmax = v;
    }
    if (g_mute) vl = vr = 0;
    else if (g_settings.volume < 100) { vl = vl * (uint32_t)g_settings.volume / 100u; vr = vr * (uint32_t)g_settings.volume / 100u; }
    audio_out_submit(slot, samples, frames, stereo, vl, vr);
}

/* La PSP dibuja sus propias pantallas al guardar; aquí no se dibujan, así que un mensaje lo dice.
 * shortcut: en español fijo; pasará a los textos traducibles cuando existan. */
static void on_savedata_event(int event) {
    const char *msg = event == PSP_SAVEDATA_SAVED ? "Partida guardada"
                    : event == PSP_SAVEDATA_DELETED ? "Partida borrada"
                    : event == PSP_SAVEDATA_FAILED ? "No se pudo guardar la partida"
                    : event == PSP_SAVEDATA_UNREADABLE ? "No se pudo leer la partida" : NULL;
    if (msg) psp_render_gl_show_message(msg);
}

#define MODULE_SPAN         0x01800000u
#define USER_MEMORY_END     0x0A000000u
#define START_STACK_SIZE    0x00040000u
#define ORIGINAL_REFRESH_HZ 59.94

static unsigned  g_seconds;
static ULONGLONG g_started_ms;
static char      g_data_dir[1024];

static void on_dispatch_miss(uint32_t addr) {
    fprintf(stderr, "[host] salto a dirección desconocida 0x%08X (pc 0x%08X, ra 0x%08X)\n",
            addr, psp_cpu.pc, psp_cpu.r[PSP_REG_RA]);
    psp_trace_dump();
    _Exit(3);
}

#ifdef _WIN32
static LONG WINAPI on_crash(EXCEPTION_POINTERS *e) {
    fprintf(stderr, "[host] excepción 0x%08lX en %p (pc guest 0x%08X, ra 0x%08X)\n",
            e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress,
            psp_cpu.pc, psp_cpu.r[PSP_REG_RA]);
    _Exit(4);
}
#else
static void on_signal(int sig) {
    fprintf(stderr, "[host] señal %d (pc guest 0x%08X, ra 0x%08X)\n",
            sig, psp_cpu.pc, psp_cpu.r[PSP_REG_RA]);
    _Exit(4);
}
#endif

/* Modo de prueba sin manos. DIVAEX_AUTO es una lista de pasos separados por
 * comas ("up,circle,circle"); desde el segundo 20 pulsa un botón cada 3 s durante
 * AUTO_HOLD_MS, y repite el último cuando se acaba la lista. "1" equivale a "circle".
 * Un paso "until:DIR=VAL" o "until:DIR!=VAL" (hexadecimal, palabra de 32 bits;
 * con "/botón" al final, pulsa ese botón cada 3 s mientras espera)
 * detiene la secuencia hasta que la memoria del juego cumpla la condición: así la
 * prueba espera a que aparezca una pantalla en vez de fiarse del reloj, que se
 * desvía entre corridas. Mientras está activo, el teclado y el mando no cuentan. */
#define AUTO_MAX 4096   /* pasos de 3 s: hasta ~3,4 h de prueba */
/* Cuánto se mantiene cada botón. Con 200 ms (6 frames) los menús a veces ya
 * repetían la pulsación y un ↓ avanzaba dos posiciones. */
#define AUTO_HOLD_MS 100
typedef struct { uint32_t button, addr, val; int until; /* 0 botón, 1 igual, 2 distinto */ } auto_step;
static auto_step g_auto_seq[AUTO_MAX];
static int g_auto_n;

static uint32_t button_bit(const char *name) {
    static const struct { const char *n; uint32_t b; } T[] = {
        {"select", 0x0001}, {"start", 0x0008}, {"up", 0x0010}, {"right", 0x0020},
        {"down", 0x0040}, {"left", 0x0080}, {"l", 0x0100}, {"r", 0x0200},
        {"triangle", 0x1000}, {"circle", 0x2000}, {"cross", 0x4000}, {"square", 0x8000},
        {"none", 0}, {"1", 0x2000},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(name, T[i].n)) return T[i].b;
    fprintf(stderr, "[host] botón desconocido en DIVAEX_AUTO: %s\n", name);
    return 0;
}

static void auto_parse(const char *spec) {
    /* Antes se copiaba a un búfer de 512 caracteres y se guardaban 64 pasos: una
     * secuencia más larga se cortaba sin avisar y la prueba dejaba de pulsar a los 212 s. */
    char *buf = _strdup(spec);
    if (!buf) return;
    for (char *t = strtok(buf, ","); t && g_auto_n < AUTO_MAX; t = strtok(NULL, ",")) {
        auto_step st = {0};
        if (!strncmp(t, "until:", 6)) {
            char *eq = strchr(t + 6, '=');
            if (!eq) { fprintf(stderr, "[host] paso mal escrito en DIVAEX_AUTO: %s\n", t); continue; }
            st.until = eq > t + 6 && eq[-1] == '!' ? 2 : 1;
            st.addr = (uint32_t)strtoul(t + 6, NULL, 16);
            char *slash;
            st.val = (uint32_t)strtoul(eq + 1, &slash, 16);
            if (*slash == '/') st.button = button_bit(slash + 1);   /* se pulsa cada 3 s mientras espera */
        } else {
            st.button = button_bit(t);
        }
        g_auto_seq[g_auto_n++] = st;
    }
    free(buf);
    fprintf(stderr, "[host] DIVAEX_AUTO: %d pasos\n", g_auto_n);
}

static void auto_press(ULONGLONG elapsed_ms) {
    static int idx;
    static ULONGLONG step_ms = 20000;   /* cuándo empezó el paso actual */
    if (!g_auto_n || elapsed_ms < 20000) return;
    while (idx < g_auto_n - 1) {
        const auto_step *st = &g_auto_seq[idx];
        if (st->until) {
            const uint32_t v = psp_read32(st->addr);
            if ((st->until == 1) != (v == st->val)) {
                psp_ctrl_force((elapsed_ms - step_ms) % 3000 < AUTO_HOLD_MS ? st->button : 0);
                return;
            }
            fprintf(stderr, "[host] DIVAEX_AUTO: paso %d cumplido a los %.1f s (%08X = %08X)\n", idx,
                    elapsed_ms / 1000.0, st->addr, v);
            idx++;
            step_ms = elapsed_ms;
        } else if (elapsed_ms - step_ms >= 3000) {
            idx++;
            step_ms += 3000;
        } else {
            break;
        }
    }
    const auto_step *st = &g_auto_seq[idx];
    if (idx == g_auto_n - 1 && !st->until)   /* el último paso se repite cada 3 s */
        while (elapsed_ms - step_ms >= 3000) step_ms += 3000;
    psp_ctrl_force(!st->until && elapsed_ms - step_ms < AUTO_HOLD_MS ? st->button : 0);
}

/* Avance rápido: mientras se mantiene Tab (con la ventana enfocada), la pantalla
 * refresca a 4x y el juego, cuya velocidad sigue al refresco, va 4 veces más
 * rápido. Sirve para saltar logos, avisos y cargas. DIVAEX_TURBO=1 lo deja fijo,
 * para las pruebas sin manos. */
#define TURBO_FACTOR 4.0
static int g_turbo_on, g_turbo_fixed;

static void turbo_poll(void) {
    /* DIVAEX_TURBO_AT=<desde ms>,<hasta ms>: turbo solo en ese intervalo (prueba de soltar Tab). */
    static int window = -1;
    static ULONGLONG from, to;
    if (window < 0) {
        const char *w = getenv("DIVAEX_TURBO_AT");
        window = w && strchr(w, ',') ? 1 : 0;
        if (window) { from = strtoull(w, NULL, 10); to = strtoull(strchr(w, ',') + 1, NULL, 10); }
    }
    const ULONGLONG t = GetTickCount64() - g_started_ms;
    /* La tecla solo cuenta con la ventana del juego en primer plano, y la API de
     * ventana dice dónde está pulsada: así un Tab en otra aplicación no acelera. */
#ifdef _WIN32
    const int focused = psp_window_handle() && GetForegroundWindow() == (HWND)psp_window_handle();
    const int tab_down = focused && (GetAsyncKeyState(VK_TAB) & 0x8000) != 0;
#else
    const int focused = psp_window_focused();
    const int tab_down = focused && psp_window_key_down(0x09 /* VK_TAB */);
#endif
    const int want = g_turbo_fixed || (window && t >= from && t < to) || tab_down;
    if (want == g_turbo_on) return;
    g_turbo_on = want;
    psp_display_set_refresh_rate(want ? ORIGINAL_REFRESH_HZ * TURBO_FACTOR : ORIGINAL_REFRESH_HZ);
}

/* Hooks en el código del juego (allegrexrecomp emit --hook <addr>), ver scripts/regen.ps1. */
static void guest_str(uint32_t addr, char *out, size_t n) {
    size_t i = 0;
    if (addr >= 0x08000000u && addr < 0x0A000000u)
        for (; i + 1 < n; i++) { const char c = (char)psp_read8(addr + (uint32_t)i); if (!c) break; out[i] = c; }
    out[i] = 0;
}

#define SONG_FRAME_HOOK 0x089BC2DCu   /* juicio de notas */
#define PAD_HOOK        0x08A9C870u   /* lector del mando de Alchemy */
#define CRI_ERROR_HOOK  0x08B93CFCu   /* informe de errores de CRI: (mensaje, argumento) */
#define CRI_ERROR2_HOOK 0x08B93C7Cu   /* segundo informe de errores de CRI: (mensaje) */
/* Bucle de presentación (función 0x08ADC840): a0 = obj+0x1F8 justo antes; si vale 2, espera un
 * vblank extra y el juego va a 30 FPS. Con 1 no espera: lo mismo que el parche «60fps» de la
 * comunidad, que cambia la lectura por «ori a0, zero, 1». */
#define FPS60_HOOK      0x08ADC920u
static int g_60fps;   /* DIVAEX_60FPS=1 (experimental) */
/* La traducción española de la comunidad cambia «slti a0, a0, 37» por «ori t1, zero, 37» en
 * 0x0891273C: así las canciones a partir de la 37 (las del DLC) usan la misma pantalla previa,
 * ya traducida. El código recompilado es el japonés, pero el EBOOT cargado en memoria trae su
 * instrucción: si es la de la traducción, aquí se reproduce su efecto (justo después). */
#define SONG37_HOOK     0x08912740u
#define SONG37_AT       0x0891273Cu
#define SONG37_PATCHED  0x34090025u   /* ori t1, zero, 0x25 */

/* DIVAEX_HOOKS=1: cualquier otro hook de regen.ps1 imprime sus primeras 40 llamadas con
 * los argumentos. Para investigar una función basta con añadirla allí. */
static void trace_hook(uint32_t addr) {
    static volatile LONG hits[64];
    static uint32_t seen[64];
    static ULONGLONG hooks_from = (ULONGLONG)-1;   /* DIVAEX_HOOKS_FROM=<ms> */
    static uint32_t stack_hook = (uint32_t)-1;     /* DIVAEX_HOOK_STACK=<hex> */
    if (hooks_from == (ULONGLONG)-1) hooks_from = getenv("DIVAEX_HOOKS_FROM") ? strtoull(getenv("DIVAEX_HOOKS_FROM"), NULL, 10) : 0;
    if (stack_hook == (uint32_t)-1) stack_hook = getenv("DIVAEX_HOOK_STACK") ? (uint32_t)strtoul(getenv("DIVAEX_HOOK_STACK"), NULL, 16) : 0;
    const ULONGLONG t = GetTickCount64() - g_started_ms;
    if (t < hooks_from) return;
    int k = 0;
    while (k < 64 && seen[k] && seen[k] != addr) k++;
    if (k == 64) return;   /* shortcut: 64 direcciones distintas como mucho; de sobra para una investigación */
    seen[k] = addr;
    const LONG n = InterlockedIncrement(&hits[k]);
    if (n > 40) return;
    /* La pila del juego: las palabras que parecen direcciones de retorno del EBOOT. */
    if (addr == stack_hook) {
        fprintf(stderr, "[pila] %08X:", addr);
        const uint32_t sp = psp_cpu.r[PSP_REG_SP];
        int shown = 0;
        for (uint32_t o = 0; o < 0x600 && shown < 14; o += 4) {
            const uint32_t w = psp_read32(sp + o);
            if (w >= 0x08804000u && w < 0x08BE8000u && (w & 3) == 0) { fprintf(stderr, " %08X", w); shown++; }
        }
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "[hook] %08X a0=%08X a1=%08X a2=%08X a3=%08X ra=%08X t=%llums\n", addr,
            psp_cpu.r[PSP_REG_A0], psp_cpu.r[PSP_REG_A1], psp_cpu.r[PSP_REG_A2], psp_cpu.r[PSP_REG_A3],
            psp_cpu.r[PSP_REG_RA], (unsigned long long)t);
}

void psp_game_hook(uint32_t addr) {
    /* Juicio de notas: corre en cada frame de una canción y en ningún menú. El mezclador
     * solo recorta el retraso acumulado por un tirón mientras sabe que hay canción. */
    if (addr == SONG_FRAME_HOOK) { audio_out_song_frame(); return; }
    if (addr == FPS60_HOOK) { if (g_60fps) psp_cpu.r[PSP_REG_A0] = 1; return; }
    if (addr == SONG37_HOOK) {
        if (psp_read32(SONG37_AT) == SONG37_PATCHED) {   /* a0 vuelve a ser el valor leído en 0x08912730 */
            static int told;
            if (!told++) fprintf(stderr, "[idioma] instrucción de la traducción en 0x%08X activa (canción %u)\n",
                                 SONG37_AT, psp_read32(psp_cpu.r[PSP_REG_V0] + 16));
            psp_cpu.r[PSP_REG_A0] = psp_read32(psp_cpu.r[PSP_REG_V0] + 16);
            psp_cpu.r[9] = 37;   /* t1 */
        }
        return;
    }
    /* Lector del mando (a0 = mando, a1 = oyente que recibe los eventos), con DIVAEX_PADLOG=1:
     * cada cambio de botones, y el oyente cada 2 s. */
    if (addr == PAD_HOOK) {
        static int on = -1;
        if (on < 0) on = getenv("DIVAEX_PADLOG") != NULL;
        if (!on) return;
        static ULONGLONG next;
        static uint32_t last_buttons;
        const ULONGLONG now = GetTickCount64();
        const uint32_t buttons = psp_read32(psp_cpu.r[PSP_REG_A0] + 32);   /* los del frame anterior */
        if (buttons != last_buttons) {
            last_buttons = buttons;
            fprintf(stderr, "[pad] t=%.2fs botones %08X  gestor+28=%04X +24=%08X +32=%08X\n",
                    (double)(now - g_started_ms) / 1000.0, buttons, psp_read16(0x08CC5D18u + 28),
                    psp_read32(0x08CC5D18u + 24), psp_read32(0x08CC5D18u + 32));
        }
        if (now >= next) {
            next = now + 2000;
            const uint32_t l = psp_cpu.r[PSP_REG_A1];
            fprintf(stderr, "[pad] t=%llus mando=%08X oyente=%08X vtable=%08X ra=%08X\n",
                    (unsigned long long)((now - g_started_ms) / 1000), psp_cpu.r[PSP_REG_A0], l,
                    l ? psp_read32(l + 4) : 0, psp_cpu.r[PSP_REG_RA]);
        }
        return;
    }
    /* Los informes de error de CRI se imprimen siempre: son raros y explican un fallo de audio o de archivos. */
    if (addr == CRI_ERROR2_HOOK) {
        char msg[160];
        guest_str(psp_cpu.r[PSP_REG_A0], msg, sizeof msg);
        static volatile LONG n;
        if (InterlockedIncrement(&n) <= 40) fprintf(stderr, "[cri2] %s (ra 0x%08X)\n", msg, psp_cpu.r[PSP_REG_RA]);
        return;
    }
    if (addr == CRI_ERROR_HOOK) {
        char msg[160], arg[160];
        guest_str(psp_cpu.r[PSP_REG_A0], msg, sizeof msg);
        guest_str(psp_cpu.r[PSP_REG_A1], arg, sizeof arg);
        fprintf(stderr, "[cri] %s | a1=0x%08X \"%s\" (ra 0x%08X)\n", msg, psp_cpu.r[PSP_REG_A1], arg, psp_cpu.r[PSP_REG_RA]);
        return;
    }
    static int debug_hooks = -1;
    if (debug_hooks < 0) debug_hooks = getenv("DIVAEX_HOOKS") != NULL;
    if (debug_hooks) trace_hook(addr);
}

/* DIVAEX_SNAP=<ms>,<ms>,... y DIVAEX_SNAP_PAT=<v>,<v>,...: fotografía la RAM del juego
 * (0x08800000-0x0A000000) en esos instantes y, en la última, lista las direcciones
 * cuyo valor de 8, 16 o 32 bits siguió exactamente esa secuencia. Sirve para encontrar
 * una variable que se sabe cómo cambia (p. ej. la canción seleccionada: 0,1,2,3). */
#define SNAP_BASE 0x08800000u
#define SNAP_SIZE 0x01800000u
static void snap_poll(ULONGLONG elapsed) {
    static int n_times = -1, taken;
    static ULONGLONG times[16];
    static long pat[16];
    static int neg[16];   /* «!v»: distinto de v */
    static uint8_t *shots[16];
    if (n_times < 0) {
        n_times = 0;
        const char *t = getenv("DIVAEX_SNAP"), *p = getenv("DIVAEX_SNAP_PAT");
        if (!t || !p) return;
        for (const char *s = t; s && *s && n_times < 16; s = strchr(s, ',') ? strchr(s, ',') + 1 : NULL)
            times[n_times++] = strtoull(s, NULL, 10);
        int n_pat = 0;
        for (const char *s = p; s && *s && n_pat < 16; s = strchr(s, ',') ? strchr(s, ',') + 1 : NULL) {
            neg[n_pat] = *s == '!';
            pat[n_pat++] = strtol(*s == '!' ? s + 1 : s, NULL, 0);
        }
        if (n_pat != n_times) { fprintf(stderr, "[snap] hacen falta tantos valores como instantes\n"); n_times = 0; }
    }
    if (taken >= n_times || elapsed < times[taken]) return;
    const uint8_t *ram = (const uint8_t *)psp_mem_ptr(SNAP_BASE, SNAP_SIZE);
    shots[taken] = (uint8_t *)malloc(SNAP_SIZE);
    if (!ram || !shots[taken]) { n_times = 0; return; }
    memcpy(shots[taken], ram, SNAP_SIZE);
    fprintf(stderr, "[snap] foto %d a los %llu ms\n", taken, (unsigned long long)elapsed);
    if (++taken < n_times) return;
    static const int W[3] = { 1, 2, 4 };
    for (int wi = 0; wi < 3; wi++) {
        const int w = W[wi];
        int hits = 0;
        for (uint32_t o = 0; o + (uint32_t)w <= SNAP_SIZE && hits < 40; o += (uint32_t)w) {
            int ok = 1;
            for (int k = 0; k < n_times && ok; k++) {
                long v = w == 1 ? shots[k][o] : w == 2 ? (long)*(uint16_t *)(shots[k] + o) : (long)*(int32_t *)(shots[k] + o);
                ok = neg[k] ? v != pat[k] : v == pat[k];
            }
            if (ok) { fprintf(stderr, "[snap] %d bytes en 0x%08X\n", w, SNAP_BASE + o); hits++; }
        }
    }
    for (int k = 0; k < n_times; k++) free(shots[k]);
}

/* Modo de prueba: con segundos en la línea de órdenes o DIVAEX_SHOT_MS. */
static int g_test_mode;

#ifdef _WIN32
static unsigned __stdcall watchdog(void *arg)
#else
static void *watchdog(void *arg)
#endif
{
    (void)arg;
    const char *prof_env = getenv("DIVAEX_PROF_AT");   /* ms: cuándo empezar a contar funciones */
    const ULONGLONG prof_at = prof_env ? (ULONGLONG)atoi(prof_env) : 0;
    int prof_started = 0;
    psp_name_host_thread("host watchdog");
    /* DIVAEX_CPU_FROM=<ms>: medir la CPU por hilo desde ese momento hasta el final de la prueba. */
    const char *cpu_env = getenv("DIVAEX_CPU_FROM");
    int cpu_marked = 0;
    const char *ms_env = getenv("DIVAEX_SHOT_MS");
    const ULONGLONG shot_ms = ms_env && atoi(ms_env) > 0 ? (ULONGLONG)atoi(ms_env) : 5000;
    ULONGLONG next = g_started_ms + shot_ms;
    static int stats_always = -1;
    if (stats_always < 0) stats_always = getenv("DIVAEX_STATS") != NULL;
    ULONGLONG next_threads = g_started_ms + 30000;
    uint64_t last_parks = 0, last_switches = 0;
    uint64_t last_kind[16] = { 0 };
    for (;;) {
        Sleep(50);
        const ULONGLONG now = GetTickCount64();
        {   /* DIVAEX_AUTO_FRAMES=1: la secuencia avanza por fotogramas, no por reloj,
             * para que dos builds distintos lleguen al mismo estado en el mismo número. */
            static int frames = -1;
            if (frames < 0) frames = getenv("DIVAEX_AUTO_FRAMES") != NULL;
            auto_press(frames ? (ULONGLONG)(psp_display_flips() * 16683ull / 1000ull)
                              : (now - g_started_ms));
        }
        if (cpu_env && !cpu_marked && now - g_started_ms >= (ULONGLONG)atoi(cpu_env)) { cpu_mark(); cpu_marked = 1; }
        snap_poll(now - g_started_ms);
        /* DIVAEX_POKE=<dirección hex>,<valor>,<desde ms>: escribe ese valor de 32 bits cada
         * 50 ms a partir de ese momento (para probar hipótesis: «¿y si este campo fuera 0?»). */
        {
            static int poke = -1;
            static uint32_t poke_at, poke_val;
            static ULONGLONG poke_from;
            if (poke < 0) {
                const char *s = getenv("DIVAEX_POKE");
                poke = 0;
                if (s && strchr(s, ',') && strchr(strchr(s, ',') + 1, ',')) {
                    poke_at = (uint32_t)strtoul(s, NULL, 16);
                    poke_val = (uint32_t)strtoul(strchr(s, ',') + 1, NULL, 0);
                    poke_from = strtoull(strchr(strchr(s, ',') + 1, ',') + 1, NULL, 10);
                    poke = 1;
                }
            }
            if (poke && now - g_started_ms >= poke_from) psp_write32(poke_at, poke_val);
        }
        turbo_poll();
        if (prof_env && !prof_started && now - g_started_ms >= prof_at) { psp_prof_reset(); prof_started = 1; }
        if (now >= next && !g_test_mode && !stats_always) next = now + 3600000ull;   /* jugando: sin capturas ni estadísticas */
        if (now >= next) {
            uint64_t swap_us = 0, interval_us = 0, swap_n = 0;
            psp_window_gl_stats(&swap_us, &interval_us, &swap_n);
            uint64_t flip_us = 0, flip_n = 0;
            psp_render_gl_flip_stats(&flip_us, &flip_n);
            if ((now - g_started_ms) % 5000 < shot_ms) {
                { extern void jit_host_stats(FILE *); if (getenv("DIVAEX_JIT") && (now - g_started_ms) % 30000 < shot_ms) jit_host_stats(stderr); }
                fprintf(stderr, "[host] %llus  vblanks %llu  flips %llu  ge cmds %llu",
                        (unsigned long long)((now - g_started_ms) / 1000),
                        (unsigned long long)psp_display_vblanks(), (unsigned long long)psp_display_flips(),
                        (unsigned long long)psp_ge_command_count());
                if (swap_n)
                    fprintf(stderr, "  swap %.1f ms de %.1f", (double)swap_us / (double)swap_n / 1000.0,
                            (double)interval_us / (double)swap_n / 1000.0);
                {
                    /* El fotograma más largo del intervalo: un promedio esconde
                     * los tirones, que es justo lo que se nota al jugar. */
                    const uint64_t worst = psp_window_gl_worst_us();
                    if (worst) fprintf(stderr, "  peor %.0f ms", (double)worst / 1000.0);
                }
                if (flip_n)
                    fprintf(stderr, "  dibujo %.1f ms", (double)flip_us / (double)flip_n / 1000.0);
                {
                    static uint64_t last_ge;
                    const uint64_t ge = psp_ge_busy_us();
                    fprintf(stderr, "  ge %.0f ms/s", (double)(ge - last_ge) / 1000.0 / (shot_ms / 1000.0));
                    last_ge = ge;
                }
                {
                    /* CPU de todo el proceso y del hilo de la GE: la diferencia es
                     * el invitado (más audio y ventana), y con el fotograma dice si
                     * los dos van en serie. */
                    static uint64_t last_cpu, last_gecpu;
                    struct timespec ts;
                    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
                    const uint64_t cpu = (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
                    const uint64_t gec = psp_ge_cpu_us();
                    fprintf(stderr, "  cpu %.0f ms/s  ge_cpu %.0f ms/s",
                            (double)(cpu - last_cpu) / 1000.0 / (shot_ms / 1000.0),
                            (double)(gec - last_gecpu) / 1000.0 / (shot_ms / 1000.0));
                    last_cpu = cpu; last_gecpu = gec;
                }
                if (getenv("DIVAEX_PRESENT_PROBE")) {
                    /* take() ya vacía los contadores: son del intervalo. */
                    uint64_t g = 0, w = 0, n = 0;
                    psp_render_gl_present_probe_take(&g, &w, &n);
                    fprintf(stderr, "  gpu %.1f ms swap %.1f ms",
                            n ? (double)g / (double)n / 1000.0 : 0.0,
                            n ? (double)w / (double)n / 1000.0 : 0.0);
                }
                {
                    /* Cuanto espera el invitado a la GE: es lo que va en serie. */
                    static uint64_t ls, lsn, le, len;
                    const uint64_t ws = psp_ge_sync_us(), wsn = psp_ge_sync_calls();
                    const uint64_t we = psp_ge_enqueue_us(), wen = psp_ge_enqueue_calls();
                    fprintf(stderr, "  espera sync %.0f ms/s (%llu) cola %.0f ms/s (%llu)",
                            (double)(ws - ls) / 1000.0 / (shot_ms / 1000.0), (unsigned long long)(wsn - lsn),
                            (double)(we - le) / 1000.0 / (shot_ms / 1000.0), (unsigned long long)(wen - len));
                    ls = ws; lsn = wsn; le = we; len = wen;
                }
                fprintf(stderr, "  tex %.0f MB  relevos %llu/%llu", (double)psp_render_gl_texture_bytes() / 1e6,
                        (unsigned long long)psp_threadman_handover_expired(),
                        (unsigned long long)psp_threadman_handovers());
                {
                    static uint64_t lp, lv;
                    const uint64_t cp = psp_ge_early_culled(), cv = psp_ge_early_skipped();
                    fprintf(stderr, "  temprano %llu rechazos %llu verts", (unsigned long long)(cp - lp),
                            (unsigned long long)(cv - lv));
                    lp = cp; lv = cv;
                }
                fprintf(stderr, "\n");
                if (getenv("DIVAEX_GE_PROFILE")) {
                    psp_render_gl_profile p;
                    psp_render_gl_profile_take(&p);
                    const double secs = shot_ms / 1000.0;
                    static uint64_t last_flips_prof;
                    const uint64_t cur_flips = psp_display_flips();
                    const uint64_t df = cur_flips - last_flips_prof;
                    last_flips_prof = cur_flips;
                    const double overdraw = (df && p.canvas_w > 0 && p.canvas_h > 0)
                        ? p.area_px / (double)df / ((double)p.canvas_w * (double)p.canvas_h) : 0.0;
                    static uint64_t last_vtx, last_vc, last_lit, last_skin, last_xf;
                    const uint64_t vtx = psp_ge_vertex_us(), vc = psp_ge_vertex_count();
                    const uint64_t lit = psp_ge_lit_count(), skin = psp_ge_skin_count();
                    const uint64_t xf = psp_ge_xf_updates();
                    const uint64_t dxf = xf - last_xf; last_xf = xf;
                    const uint64_t dvtx = vtx - last_vtx, dvc = vc - last_vc;
                    const uint64_t dlit = lit - last_lit, dskin = skin - last_skin;
                    const double nsv = dvc ? (double)dvtx * 1000.0 / (double)dvc : 0.0;
                    last_vtx = vtx; last_vc = vc; last_lit = lit; last_skin = skin;
                    fprintf(stderr, "[ge] dibujo %.0f texturas %.0f hash %.0f decod %.0f driver %.0f subida %.0f ms/s culled %llu |"
                                    " draws %llu lotes %llu tex %llu hash %llu subidas %llu |"
                                    " verts %llu tris %llu area %.1f Mpx/s sobre %.1fx blits %llu |"
                                    " vert %.0f envio %.0f fbo %llu texpar %llu rep %llu |"
                                    " vtx %.0f ms/s %.0f ns/v ilum %llu piel %llu mat %llu temprano %llu/%llu\n",
                            (double)p.draw_us / 1000.0 / secs, (double)p.texture_us / 1000.0 / secs,
                            (double)p.hash_us / 1000.0 / secs,
                            (double)p.decode_us / 1000.0 / secs, (double)p.driver_us / 1000.0 / secs,
                            (double)p.upload_us / 1000.0 / secs, (unsigned long long)p.culled,
                            (unsigned long long)p.draws, (unsigned long long)p.batches,
                            (unsigned long long)p.textures, (unsigned long long)p.hashes,
                            (unsigned long long)p.uploads,
                            (unsigned long long)p.verts, (unsigned long long)p.tris,
                            p.area_px / 1e6 / secs, overdraw, (unsigned long long)p.sample_blits,
                            (double)p.sub_us / 1000.0 / secs, (double)p.send_us / 1000.0 / secs,
                            (unsigned long long)p.fbo_switches, (unsigned long long)p.texparams,
                            (unsigned long long)p.repeats,
                            (double)dvtx / 1000.0 / secs, nsv,
                            (unsigned long long)dlit, (unsigned long long)dskin,
                            (unsigned long long)dxf,
                            (unsigned long long)psp_ge_early_culled(), (unsigned long long)psp_ge_early_skipped());
                    psp_render_gl_overdraw_report(stderr, (unsigned)df);
                }

                const uint64_t parks = psp_threadman_parks(), switches = psp_threadman_switches();
                fprintf(stderr, "[hilos] paradas %llu cambios %llu\n",
                        (unsigned long long)(parks - last_parks), (unsigned long long)(switches - last_switches));
                last_parks = parks;
                last_switches = switches;
                fprintf(stderr, "[hilos] esperas:");
                for (int k = 1; k <= 6; k++) {
                    const uint64_t v = psp_threadman_parks_kind(k);
                    fprintf(stderr, " %llu", (unsigned long long)(v - last_kind[k]));
                    last_kind[k] = v;
                }
                fprintf(stderr, "  (dormir retardo sema flag fin vpl)\n");
                if (now >= next_threads) {
                    while (now >= next_threads) next_threads += 30000;
                    psp_threadman_dump_times(stderr);
                }
            }
            fprintf(stderr, "[audio] bloques %ld  pico %ld  volumen max 0x%lX  subidas sin datos %llu  cola %.0f ms  recortes %llu%s%c",
                    g_aud_blocks, g_aud_peak, g_aud_vmax, (unsigned long long)audio_out_underruns(),
                    audio_out_queued_now(), (unsigned long long)audio_out_trims(),
                    g_mute ? "  (silenciado)" : "", 10);
            g_aud_peak = 0; g_aud_vmax = 0;
            /* Una captura del framebuffer cada 5 s (PPM), para ver el arranque. */
            char shot[1100];
            snprintf(shot, sizeof shot, "%s/frame_%06llums.ppm", g_data_dir,
                     (unsigned long long)(now - g_started_ms));
            /* DIVAEX_PEEK=<dirección hex>,<bytes>: vuelca esa memoria del juego cada 5 s
             * (palabras y, al lado, las mismas como float). */
            const char *peek = getenv("DIVAEX_PEEK");
            if (peek) {
                uint32_t at = (uint32_t)strtoul(peek, NULL, 16), len = 64;
                const char *comma = strchr(peek, ',');
                if (comma) len = (uint32_t)strtoul(comma + 1, NULL, 0);
                for (uint32_t o = 0; o < len; o += 16) {
                    fprintf(stderr, "[peek] %08X:", at + o);
                    for (uint32_t k = 0; k < 16 && o + k < len; k += 4) fprintf(stderr, " %08X", psp_read32(at + o + k));
                    fprintf(stderr, "  |");
                    for (uint32_t k = 0; k < 16 && o + k < len; k += 4) {
                        uint32_t w = psp_read32(at + o + k);
                        float fv;
                        memcpy(&fv, &w, 4);
                        fprintf(stderr, " %g", fv);
                    }
                    fprintf(stderr, "\n");
                }
            }
            /* DIVAEX_NOSHOT=1: estadísticas sí, capturas no (para medir rendimiento sin
             * los parones de leer la imagen de la GPU). DIVAEX_SHOTS=1 las pide aunque
             * haya estadísticas: es lo que se usa para ver la pantalla de la consola. */
            static int noshot = -1, shots = -1;
            if (noshot < 0) noshot = stats_always || getenv("DIVAEX_NOSHOT") != NULL;
            if (shots < 0) shots = getenv("DIVAEX_SHOTS") != NULL;
            /* Con capturas pedidas, no más de 24 (dos minutos): llenar la tarjeta no ayuda. */
            static int shots_taken;
            if (shots && shots_taken >= 24) shots = 0;
            if (!noshot || shots) {
                psp_display_capture(shot);
                snprintf(g_gl_shot, sizeof g_gl_shot, "%s/frame_%06llums_gl.ppm", g_data_dir,
                         (unsigned long long)(now - g_started_ms));
                psp_render_gl_take_screenshot(on_gl_shot);
            }
            next += shot_ms;
        }
        if (g_seconds && now - g_started_ms >= g_seconds * 1000ull) {
            fprintf(stderr, "[host] fin de la prueba (%u s)\n", g_seconds);
            sampler_dump("sample.txt");
            if (getenv("DIVAEX_WATCH")) psp_mem_watch_dump();   /* últimos escritores (build de traza) */
            if (cpu_marked) cpu_report(stderr);
            if (getenv("DIVAEX_DUMP")) { psp_threadman_dump(stderr); psp_threadman_dump_times(stderr); psp_hle_dump_counts(stderr, 60); psp_hle_dump_recent(stderr); if (prof_started) psp_prof_dump(stderr, 0); }
            fflush(NULL);
            _Exit(0);
        }
        if (psp_window_closed()) _Exit(0);
    }
}

#ifdef _WIN32
static void start_watchdog(void) { _beginthreadex(NULL, 0, watchdog, NULL, 0, NULL); }
#else
static void *watchdog_trampoline(void *arg) { watchdog(arg); return NULL; }
static void start_watchdog(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, watchdog_trampoline, NULL) == 0) pthread_detach(t);
}
#endif

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "uso: %s <eboot.elf> <carpeta del disco> <carpeta de datos> [segundos]\n", argv[0]);
        return 2;
    }
    setvbuf(stderr, NULL, _IONBF, 0);
    g_seconds = argc > 4 ? (unsigned)strtoul(argv[4], NULL, 10) : 0;
    g_test_mode = g_seconds != 0 || getenv("DIVAEX_SHOT_MS") != NULL;
    snprintf(g_data_dir, sizeof g_data_dir, "%s", argv[3]);
    if (getenv("DIVAEX_AUTO") && strcmp(getenv("DIVAEX_AUTO"), "0") != 0) auto_parse(getenv("DIVAEX_AUTO"));
#ifdef _WIN32
    SetUnhandledExceptionFilter(on_crash);
#else
    signal(SIGSEGV, on_signal);
    signal(SIGBUS, on_signal);
    signal(SIGABRT, on_signal);
    signal(SIGFPE, on_signal);
#endif

    char ms[1100];
    snprintf(ms, sizeof ms, "%s/ms", argv[3]);
#ifdef _WIN32
    _mkdir(argv[3]);
    _mkdir(ms);
#else
    mkdir(argv[3], 0777);
    mkdir(ms, 0777);
#endif

    if (psp_mem_init() != 0) { fprintf(stderr, "[host] no se pudo iniciar la memoria\n"); return 1; }
    /* DIVAEX_WATCH=<hex>: vigila las escrituras a esa dirección (ver psp_mem_watch_dump). */
    if (getenv("DIVAEX_WATCH")) psp_mem_watch_write((uint32_t)strtoul(getenv("DIVAEX_WATCH"), NULL, 16));
    psp_module m;
    if (psp_module_load(argv[1], MODULE_SPAN, &m) != 0) return 1;
    psp_cpu_reset();
    psp_hle_init();
    psp_threadman_set_realtime(1);
    psp_set_miss_handler(on_dispatch_miss);
    psp_display_set_refresh_rate(ORIGINAL_REFRESH_HZ);

    psp_sysmem_set_range((m.mem_end + 0xFFFu) & ~0xFFFu, USER_MEMORY_END);
    const uint32_t stack = psp_sysmem_alloc(START_STACK_SIZE, 1);
    if (!stack) { fprintf(stderr, "[host] sin memoria para la pila inicial\n"); return 1; }
    m.stack_top = stack + START_STACK_SIZE - 16;

    psp_io_set_root(argv[3]);
    psp_savedata_set_event_handler(on_savedata_event);
    psp_io_set_disc_root(argv[2]);
    psp_recomp_register();
    fprintf(stderr, "[host] módulo 0x%08X..0x%08X  entry 0x%08X  gp 0x%08X  %d constructores  %u funciones\n",
            m.base, m.mem_end, m.entry, m.gp, m.nctors, psp_dispatch_count());

    settings_load(g_data_dir);
#ifdef _WIN32
    if (psp_window_start("DivaExtendRecomp", 2) != 0) {
#else
    /* En la consola se abre directamente a pantalla completa, si así se pidió,
     * antes de que la ventana llegue a verse del tamaño de escritorio. */
    if (g_settings.window_mode == 2) setenv("DIVAEX_FULLSCREEN", "1", 1);
    if (psp_window_start("DivaExtendRecomp", g_settings.scale) != 0) {
#endif
        fprintf(stderr, "[host] no se pudo abrir la ventana\n");
        return 1;
    }
    /* Remapeo del mando de settings.ini: se aplica ahora porque al abrir la
     * ventana se restablecen los valores por defecto. */
    for (int i = 0; i < DIVAEX_PAD_BINDS; i++)
        if (g_settings.pad[i]) psp_window_set_pad(i, g_settings.pad[i]);
    /* Palanca y zoom: en DIVA la palanca izquierda gira/acerca y la cruz mueve el
     * cursor, así que por omisión la palanca no pulsa la cruz (entraría dos veces). */
    psp_window_set_stick_dpad(g_settings.stick_dpad);
    psp_window_set_zoom_buttons(g_settings.zoom_buttons ? g_settings.zoom_up : 0,
                                g_settings.zoom_buttons ? g_settings.zoom_down : 0);
    /* Renderizador y opciones gráficas desde settings.ini (ver settings.c). Las variables
     * DIVAEX_RENDERER=gl|software y DIVAEX_SCALE=1..8 lo anulan, para las pruebas.
     * El renderizador se elige antes de psp_ge_set_async(1). */
    const char *renderer = getenv("DIVAEX_RENDERER");
    if (renderer) {
        g_settings.software = !strcmp(renderer, "software");
        g_settings.nullr = !strcmp(renderer, "null");
    }
    /* DIVAEX_RENDERER=null o renderizador = null: sin dibujar nada, para medir
     * cuánto tarda el invitado solo (el techo al que puede llegar el juego). */
    const int null_renderer = g_settings.nullr;
    if (getenv("DIVAEX_SCALE")) g_settings.scale = atoi(getenv("DIVAEX_SCALE"));
    g_60fps = getenv("DIVAEX_60FPS") ? strcmp(getenv("DIVAEX_60FPS"), "0") != 0 : g_settings.fps60;
    if (!g_settings.software) {
        psp_render_gl_set_scale(g_settings.scale);
        psp_render_gl_set_present_filter(g_settings.smooth);
        if (getenv("DIVAEX_NO_BLUR")) psp_render_gl_set_blur(0);
        psp_render_gl_set_aspect(g_settings.aspect);
        /* El color del contador se mide contra el ritmo que toca: 30, o 60 con la opción. */
        psp_render_gl_set_overlay(g_settings.show_fps ? (g_60fps ? 60 : 30) : 0);
        /* DIVAEX_TEXDUMP=<carpeta>: guarda cada textura como <huella>.png (para encontrar las que hay que traducir) */
        if (getenv("DIVAEX_TEXDUMP")) psp_render_gl_set_dump_dir(getenv("DIVAEX_TEXDUMP"));
        {   /* texturas traducidas del idioma: <carpeta del EBOOT>/texturas/<huella>.rgba (las arma el launcher) */
            static char dir[1024];
            snprintf(dir, sizeof dir, "%s", argv[1]);
            char *slash = strrchr(dir, '/');
#ifdef _WIN32
            char *backslash = strrchr(dir, '\\');
            if (backslash && (!slash || backslash > slash)) slash = backslash;
#endif
            if (slash && (size_t)(slash - dir) + 10 < sizeof dir) {
                strcpy(slash, "/texturas");
#ifdef _WIN32
                if (GetFileAttributesA(dir) != INVALID_FILE_ATTRIBUTES) psp_render_gl_set_language_dir(dir);
#else
                struct stat st;
                if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) psp_render_gl_set_language_dir(dir);
#endif
            }
        }
        /* Medido: con VSync los flips siguen sin bloquear (~0,07 ms) y el ritmo no cambia. */
        psp_render_gl_set_vsync(getenv("DIVAEX_VSYNC") ? strcmp(getenv("DIVAEX_VSYNC"), "0") != 0 : g_settings.vsync);
        psp_render_gl_set_frameskip(getenv("DIVAEX_FRAMESKIP") ? atoi(getenv("DIVAEX_FRAMESKIP")) != 0 : g_settings.frameskip);
        if (psp_render_select("gl") == 0) psp_window_set_external(1);
        else fprintf(stderr, "[host] OpenGL no disponible, se usa el renderizador por software\n");
    }
    if (null_renderer) psp_render_select("null");   /* medir al invitado sin GPU */
    psp_window_set_mode(g_settings.window_mode);
    fprintf(stderr, "[host] renderizador %s\n", psp_render_current()->name);
    psp_ge_set_async(1);

    g_turbo_fixed = getenv("DIVAEX_TURBO") && strcmp(getenv("DIVAEX_TURBO"), "0") != 0;
    g_mute = getenv("DIVAEX_MUTE") && strcmp(getenv("DIVAEX_MUTE"), "0") != 0;
    audio_out_start();
    psp_audio_set_sink(audio_sink);
    psp_audio_set_lead(AUDIO_LEAD_US);

    g_started_ms = GetTickCount64();
    sampler_start();
    start_watchdog();
    psp_name_host_thread("host vblank");
    jit_host_init(&m);   /* DIVAEX_JIT=1: el invitado corre en el JIT (solo aarch64) */
    const uint32_t result = psp_module_start(&m);
    fprintf(stderr, "[host] module_start devolvió 0x%08X\n", result);
    psp_threadman_start_guest_cpu();
    if (psp_threadman_guest_cpu_running()) {
        /* With fibers the guest CPU is one host thread and delivers its own
         * vblank interrupts; this thread must not run guest code. */
        for (;;) Sleep(1000);
    }

    /* DIVAEX_VBTRACE=1: cuándo corre cada interrupción de vblank (vbtrace.txt),
     * con el mismo reloj que la traza HLE. */
    FILE *vbt = getenv("DIVAEX_VBTRACE") ? fopen("vbtrace.txt", "w") : NULL;
    if (vbt) setvbuf(vbt, NULL, _IOFBF, 1 << 16);
    LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
    for (;;) {
        /* Espera al siguiente vblank y entrega su interrupción, salvo que el
         * hilo principal del juego haya llegado antes y ya lo haya hecho. */
        LARGE_INTEGER a, b;
        QueryPerformanceCounter(&a);
        psp_display_wait_vblank();
        QueryPerformanceCounter(&b);
        if (vbt) fprintf(vbt, "%12.3f vblank-intr %.3f ms\n", (double)a.QuadPart * 1000.0 / (double)qf.QuadPart,
                         (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)qf.QuadPart);
    }
}
