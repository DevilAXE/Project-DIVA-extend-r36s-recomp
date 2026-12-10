/* Perfilador por muestreo (DIVAEX_SAMPLE=<ms>): cada ~1 ms detiene un instante los
 * demás hilos del proceso y anota dónde están; al final lo agrupa por función con
 * los símbolos del .pdb (build con DIVAEX_PROFILE=ON). Y, siempre disponible, el
 * tiempo de CPU de cada hilo entre dos instantes (cpu_mark / cpu_report). */
#include "sampler.h"

#ifndef _WIN32
/* Muestreador SIGPROF para Linux: cada milisegundo de CPU del proceso apunta el
 * PC y el hilo que corría. Se vuelca crudo (tid pc) y se simboliza aparte; el
 * binario no está stripped. Sirve para separar el fil del invitado del fil GE. */
#include <signal.h>
#include <sys/time.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <sys/ucontext.h>
#ifndef REG_RIP
#define REG_RIP 16
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SAMPLE_MAX (1u << 20)
static uint64_t g_pc[SAMPLE_MAX];
static uint32_t g_tid[SAMPLE_MAX];
static uint32_t g_npc;
static volatile int g_on;

static void on_prof(int sig, siginfo_t *si, void *uc_) {
    (void)sig; (void)si;
    const ucontext_t *uc = (const ucontext_t *)uc_;
    uint64_t pc = 0;
#if defined(__x86_64__)
    pc = (uint64_t)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__aarch64__)
    pc = (uint64_t)uc->uc_mcontext.pc;
#endif
    if (!pc) return;
    const uint32_t i = __atomic_fetch_add(&g_npc, 1, __ATOMIC_RELAXED);
    if (i < SAMPLE_MAX) { g_pc[i] = pc; g_tid[i] = (uint32_t)syscall(SYS_gettid); }
}

void sampler_start(void) {
    if (!getenv("DIVAEX_SAMPLE")) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGPROF, &sa, NULL) != 0) return;
    struct itimerval it;
    it.it_interval.tv_sec = 0; it.it_interval.tv_usec = 1000;
    it.it_value = it.it_interval;
    if (setitimer(ITIMER_PROF, &it, NULL) == 0) g_on = 1;
}

void sampler_dump(const char *path) {
    if (g_on) {
        struct itimerval z; memset(&z, 0, sizeof z);
        setitimer(ITIMER_PROF, &z, NULL);
        g_on = 0;
    }
    FILE *f = fopen(path, "w");
    if (!f) return;
    const uint32_t n = g_npc < SAMPLE_MAX ? g_npc : SAMPLE_MAX;
    uint32_t seen[256]; int nseen = 0;
    for (uint32_t i = 0; i < n; i++) {
        int k = 0;
        while (k < nseen && seen[k] != g_tid[i]) k++;
        if (k == nseen && nseen < 256) {
            seen[nseen++] = g_tid[i];
            char p[64], name[64] = "?";
            snprintf(p, sizeof p, "/proc/self/task/%u/comm", g_tid[i]);
            FILE *c = fopen(p, "r");
            if (c) { if (fgets(name, sizeof name, c)) { size_t l = strlen(name); if (l && name[l-1]=='\n') name[l-1]=0; } fclose(c); }
            fprintf(f, "# %u %s\n", g_tid[i], name);
        }
        fprintf(f, "%u %llx\n", g_tid[i], (unsigned long long)g_pc[i]);
    }
    fclose(f);
}

void cpu_mark(void) {}
void cpu_report(FILE *out) { (void)out; }
#else

#include <process.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <tlhelp32.h>
#include <dbghelp.h>

/* ---- CPU por hilo ---------------------------------------------------------- */

typedef struct { DWORD tid; uint64_t cpu100ns; } cpu_entry;
static cpu_entry g_cpu_mark[256];
static int g_ncpu_mark;
static ULONGLONG g_cpu_mark_ms;

typedef HRESULT (WINAPI *get_desc_fn)(HANDLE, PWSTR *);

static int cpu_snapshot(cpu_entry *out, char (*names)[48]) {
    const DWORD pid = GetCurrentProcessId();
    const get_desc_fn get_desc = (get_desc_fn)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription");
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te = { sizeof te };
    int n = 0;
    for (BOOL ok = Thread32First(snap, &te); ok && n < 256; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid) continue;
        HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
        if (!h) continue;
        FILETIME c, e, k, u;
        if (GetThreadTimes(h, &c, &e, &k, &u)) {
            out[n].tid = te.th32ThreadID;
            out[n].cpu100ns = ((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime);
            if (names) {
                PWSTR d = NULL;
                names[n][0] = 0;
                if (get_desc && SUCCEEDED(get_desc(h, &d)) && d) {
                    WideCharToMultiByte(CP_UTF8, 0, d, -1, names[n], 48, NULL, NULL);
                    LocalFree(d);
                }
                if (!names[n][0]) {
                    /* Sin nombre: el módulo de su función de arranque (un driver, el CRT...). */
                    typedef LONG (WINAPI *nqit_fn)(HANDLE, int, PVOID, ULONG, PULONG);
                    static nqit_fn nqit;
                    if (!nqit) nqit = (nqit_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
                    void *start = NULL;
                    HANDLE q = OpenThread(THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
                    if (q && nqit) nqit(q, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof start, NULL);
                    if (q) CloseHandle(q);
                    HMODULE mod = NULL;
                    char mname[32] = "?";
                    if (start && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                                    (LPCWSTR)start, &mod)) {
                        wchar_t w[MAX_PATH];
                        GetModuleFileNameW(mod, w, MAX_PATH);
                        const wchar_t *b = wcsrchr(w, L'\\');
                        WideCharToMultiByte(CP_UTF8, 0, b ? b + 1 : w, -1, mname, sizeof mname, NULL, NULL);
                    }
                    snprintf(names[n], 48, "(hilo %lu de %s)", (unsigned long)te.th32ThreadID, mname);
                }
            }
            n++;
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    return n;
}

void cpu_mark(void) {
    g_ncpu_mark = cpu_snapshot(g_cpu_mark, NULL);
    g_cpu_mark_ms = GetTickCount64();
}

void cpu_report(FILE *out) {
    static cpu_entry now[256];
    static char names[256][48];
    const int n = cpu_snapshot(now, names);
    const double secs = (double)(GetTickCount64() - g_cpu_mark_ms) / 1000.0;
    double total = 0;
    fprintf(out, "[cpu] %.1f s medidos; %% de un núcleo por hilo (los que pasan del 0,5 %%):\n", secs);
    for (int i = 0; i < n; i++) {
        uint64_t before = 0;
        for (int j = 0; j < g_ncpu_mark; j++) if (g_cpu_mark[j].tid == now[i].tid) before = g_cpu_mark[j].cpu100ns;
        const double pct = secs > 0 ? (double)(now[i].cpu100ns - before) / 1e7 / secs * 100.0 : 0;
        total += pct;
        if (pct >= 0.5) fprintf(out, "[cpu]   %6.1f %%  %s\n", pct, names[i]);
    }
    fprintf(out, "[cpu]   %6.1f %%  TOTAL\n", total);
}

#define SLOTS (1u << 20)
typedef struct { uint32_t rva, count; } slot;
static slot *g_slots;
static uint64_t g_samples, g_outside, g_idle;
static uintptr_t g_base, g_end;
static volatile LONG g_running;
typedef struct { uintptr_t lo, hi; uint64_t count; char name[64]; } module_bucket;
static module_bucket g_mod[128];
static int g_nmod;
/* Muestras fuera del exe, por la función del exe desde la que se llamó (y la DLL de arriba). */
typedef struct { uint32_t rva, count; int mod; } via_slot;
static via_slot *g_via;
/* Las mismas muestras con las CHAIN primeras funciones nuestras de la pila. */
#define CHAIN 5
#define CHAINS 8192u
typedef struct { uint32_t rva[CHAIN], count; } chain_slot;
static chain_slot g_chains[CHAINS];

static void record_chain(const uint32_t *rva) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < CHAIN; i++) h = (h ^ rva[i]) * 16777619u;
    for (uint32_t n = 0; n < CHAINS; n++, h++) {
        chain_slot *s = &g_chains[h % CHAINS];
        if (s->count == 0) { memcpy(s->rva, rva, sizeof s->rva); s->count = 1; return; }
        if (!memcmp(s->rva, rva, sizeof s->rva)) { s->count++; return; }
    }
}

static void record(uintptr_t pc) {
    if (pc < g_base || pc >= g_end) { g_outside++; return; }
    const uint32_t rva = (uint32_t)(pc - g_base);
    for (uint32_t h = (rva * 2654435761u) & (SLOTS - 1);; h = (h + 1) & (SLOTS - 1)) {
        if (g_slots[h].count == 0) { g_slots[h].rva = rva; g_slots[h].count = 1; return; }
        if (g_slots[h].rva == rva) { g_slots[h].count++; return; }
    }
}

static unsigned __stdcall sampler_thread(void *arg) {
    (void)arg;
    const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE th[256]; DWORD tid[256]; int n = 0;
    ULONGLONG refresh = 0;
    timeBeginPeriod(1);
    typedef HRESULT (WINAPI *get_desc_fn)(HANDLE, PWSTR *);
    const get_desc_fn get_desc = (get_desc_fn)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription");
    /* DIVAEX_SAMPLE=<ms>: empezar a muestrear a partir de ese momento (1 = desde el inicio). */
    const ULONGLONG from = GetTickCount64() + (ULONGLONG)atoi(getenv("DIVAEX_SAMPLE"));
    while (g_running && GetTickCount64() < from) Sleep(10);
    while (g_running) {
        if (GetTickCount64() >= refresh) {   /* la lista de hilos cambia poco */
            for (int i = 0; i < n; i++) CloseHandle(th[i]);
            n = 0;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            THREADENTRY32 te = { sizeof te };
            for (BOOL ok = Thread32First(snap, &te); ok && n < 256; ok = Thread32Next(snap, &te)) {
                if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
                HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
                if (!h) continue;
                /* DIVAEX_SAMPLE_THREAD=<nombre>: solo ese hilo del juego (p. ej. user_main). */
                const char *only = getenv("DIVAEX_SAMPLE_THREAD");
                if (only && get_desc) {
                    PWSTR d = NULL; char name[64] = "";
                    if (SUCCEEDED(get_desc(h, &d)) && d) { WideCharToMultiByte(CP_UTF8, 0, d, -1, name, sizeof name, NULL, NULL); LocalFree(d); }
                    if (strcmp(name, only)) { CloseHandle(h); continue; }
                }
                th[n] = h; tid[n] = te.th32ThreadID; n++;
            }
            CloseHandle(snap);
            /* Las DLL cargadas (el driver de OpenGL, ntdll...), para repartir lo que cae fuera del exe. */
            snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
            MODULEENTRY32W me = { sizeof me };
            for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me)) {
                const uintptr_t lo = (uintptr_t)me.modBaseAddr;
                int k = 0;
                while (k < g_nmod && g_mod[k].lo != lo) k++;
                if (k == g_nmod && g_nmod < 128) {
                    g_mod[k].lo = lo; g_mod[k].hi = lo + me.modBaseSize;
                    WideCharToMultiByte(CP_UTF8, 0, me.szModule, -1, g_mod[k].name, sizeof g_mod[k].name, NULL, NULL);
                    g_nmod++;
                }
            }
            CloseHandle(snap);
            refresh = GetTickCount64() + 1000;
        }
        for (int i = 0; i < n; i++) {
            if (SuspendThread(th[i]) == (DWORD)-1) continue;
            CONTEXT c; c.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(th[i], &c)) {
                g_samples++;
                /* Un hilo esperando en el núcleo está en ntdll: no cuenta como trabajo. */
                if (c.Rip < g_base || c.Rip >= g_end) {
                    g_idle++;
                    int top = -1;
                    for (int k = 0; k < g_nmod; k++)
                        if (c.Rip >= g_mod[k].lo && c.Rip < g_mod[k].hi) { g_mod[k].count++; top = k; break; }
                    /* ¿Desde qué función nuestra se llegó ahí? Se desenrolla la pila hasta el exe. */
                    uint32_t chain[CHAIN] = { 0 }; int nchain = 0;
                    for (int depth = 0; depth < 64 && nchain < CHAIN; depth++) {
                        DWORD64 image = 0;
                        PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(c.Rip, &image, NULL);
                        if (!fe) {
                            if (!c.Rsp) break;
                            c.Rip = *(DWORD64 *)c.Rsp;
                            c.Rsp += 8;
                        } else {
                            void *hd; DWORD64 est;
                            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, fe, &c, &hd, &est, NULL);
                        }
                        if (!c.Rip) break;
                        if (c.Rip >= g_base && c.Rip < g_end) {
                            const uint32_t rva = (uint32_t)(c.Rip - g_base);
                            if (nchain == 0)
                                for (uint32_t h = (rva * 2654435761u) & (SLOTS - 1);; h = (h + 1) & (SLOTS - 1)) {
                                    if (g_via[h].count == 0) { g_via[h].rva = rva; g_via[h].count = 1; g_via[h].mod = top; break; }
                                    if (g_via[h].rva == rva) { g_via[h].count++; break; }
                                }
                            chain[nchain++] = rva;
                        }
                    }
                    if (nchain) record_chain(chain);
                } else record(c.Rip);
            }
            ResumeThread(th[i]);
        }
        Sleep(1);
    }
    (void)tid;
    return 0;
}

void sampler_start(void) {
    if (!getenv("DIVAEX_SAMPLE")) return;
    HMODULE m = GetModuleHandleW(NULL);
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const uint8_t *)m + ((const IMAGE_DOS_HEADER *)m)->e_lfanew);
    g_base = (uintptr_t)m;
    g_end = g_base + nt->OptionalHeader.SizeOfImage;
    g_slots = (slot *)calloc(SLOTS, sizeof *g_slots);
    g_via = (via_slot *)calloc(SLOTS, sizeof *g_via);
    if (!g_slots || !g_via) return;
    g_running = 1;
    _beginthreadex(NULL, 0, sampler_thread, NULL, 0, NULL);
}

static int by_count(const void *a, const void *b) {
    const slot *x = (const slot *)a, *y = (const slot *)b;
    return x->count < y->count ? 1 : x->count > y->count ? -1 : 0;
}

/* Agrupa por función con DbgHelp (necesita el .pdb: build con DIVAEX_PROFILE=ON). */
typedef struct { char name[96]; uint64_t count; } fn_total;

static int by_total(const void *a, const void *b) {
    const fn_total *x = (const fn_total *)a, *y = (const fn_total *)b;
    return x->count < y->count ? 1 : x->count > y->count ? -1 : 0;
}

static void print_table(FILE *f, const char *title, int syms, const uint32_t *rva, const uint32_t *cnt,
                        const int *mod, uint32_t n, uint64_t total) {
    fprintf(f, "%s\n", title);
    fn_total *tot = (fn_total *)calloc(n ? n : 1, sizeof *tot);
    uint32_t nt = 0;
    for (uint32_t i = 0; i < n; i++) {
        char name[96] = "?";
        if (syms) {
            union { SYMBOL_INFO s; char buf[sizeof(SYMBOL_INFO) + 96]; } u;
            memset(&u, 0, sizeof u);
            u.s.SizeOfStruct = sizeof u.s; u.s.MaxNameLen = 95;
            DWORD64 disp = 0;
            if (SymFromAddr(GetCurrentProcess(), g_base + rva[i], &disp, &u.s)) snprintf(name, sizeof name, "%s", u.s.Name);
        }
        if (!strcmp(name, "?")) snprintf(name, sizeof name, "rva_%08X", rva[i] & ~0xFFFu);
        if (mod && mod[i] >= 0) {
            const size_t l = strlen(name);
            snprintf(name + l, sizeof name - l, " <- %s", g_mod[mod[i]].name);
        }
        uint32_t k = 0;
        while (k < nt && strcmp(tot[k].name, name)) k++;
        if (k == nt) { memcpy(tot[nt].name, name, sizeof name); nt++; }
        tot[k].count += cnt[i];
    }
    qsort(tot, nt, sizeof *tot, by_total);
    for (uint32_t i = 0; i < nt && i < 60; i++)
        fprintf(f, "%6.2f%%  %8llu  %s\n", total ? 100.0 * tot[i].count / total : 0.0, (unsigned long long)tot[i].count, tot[i].name);
    free(tot);
}

void sampler_dump(const char *path) {
    if (!g_slots || !g_via) return;
    g_running = 0;
    Sleep(20);
    FILE *f = fopen(path, "w");
    if (!f) return;
    uint64_t busy = 0;
    uint32_t used = 0;
    for (uint32_t i = 0; i < SLOTS; i++) if (g_slots[i].count) { busy += g_slots[i].count; g_slots[used++] = g_slots[i]; }
    fprintf(f, "# muestras %llu: en el exe %llu, fuera (esperas, drivers, CRT) %llu\n",
            (unsigned long long)g_samples, (unsigned long long)busy, (unsigned long long)g_idle);
    qsort(g_slots, used, sizeof *g_slots, by_count);
    for (int k = 0; k < g_nmod; k++)
        if (g_mod[k].count * 200 > g_samples)   /* las DLL con más del 0,5 % */
            fprintf(f, "# fuera: %-24s %llu\n", g_mod[k].name, (unsigned long long)g_mod[k].count);

    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    /* El .pdb junto al exe: la ruta que guarda el exe puede no valer si se movió. */
    char exe_dir[MAX_PATH];
    GetModuleFileNameA(NULL, exe_dir, MAX_PATH);
    char *slash = strrchr(exe_dir, '\\');
    if (slash) *slash = 0;
    const int syms = SymInitialize(GetCurrentProcess(), exe_dir, TRUE);
    {
        union { SYMBOL_INFO s; char buf[sizeof(SYMBOL_INFO) + 96]; } u;
        memset(&u, 0, sizeof u);
        u.s.SizeOfStruct = sizeof u.s; u.s.MaxNameLen = 95;
        DWORD64 disp = 0;
        const BOOL ok = SymFromAddr(GetCurrentProcess(), (DWORD64)(uintptr_t)&sampler_dump, &disp, &u.s);
        fprintf(f, "# símbolos: SymInitialize %d, prueba %s (error %lu)\n", syms, ok ? u.s.Name : "falló", ok ? 0ul : GetLastError());
    }
    uint32_t *rva = (uint32_t *)malloc((size_t)used * 4 + 4), *cnt = (uint32_t *)malloc((size_t)used * 4 + 4);
    for (uint32_t i = 0; i < used; i++) { rva[i] = g_slots[i].rva; cnt[i] = g_slots[i].count; }
    print_table(f, "## Trabajo dentro del exe", syms, rva, cnt, NULL, used, busy);
    free(rva); free(cnt);

    uint32_t vused = 0; uint64_t vtotal = 0;
    for (uint32_t i = 0; i < SLOTS; i++) if (g_via[i].count) vused++;
    rva = (uint32_t *)malloc((size_t)vused * 4 + 4); cnt = (uint32_t *)malloc((size_t)vused * 4 + 4);
    int *mod = (int *)malloc((size_t)vused * sizeof(int) + 4);
    vused = 0;
    for (uint32_t i = 0; i < SLOTS; i++)
        if (g_via[i].count) { rva[vused] = g_via[i].rva; cnt[vused] = g_via[i].count; mod[vused] = g_via[i].mod; vtotal += g_via[i].count; vused++; }
    print_table(f, "\n## Fuera del exe, por la función nuestra que llamó (<- DLL donde estaba)", syms, rva, cnt, mod, vused, vtotal);
    free(rva); free(cnt); free(mod);

    /* Cadenas: se ordenan por cuenta y se escriben con nombres (las 40 primeras). */
    fprintf(f, "\n## Esperas por cadena de llamadas (de dentro hacia fuera)\n");
    chain_slot *cs = (chain_slot *)malloc(sizeof g_chains);
    uint32_t ncs = 0;
    for (uint32_t i = 0; i < CHAINS; i++) if (g_chains[i].count) cs[ncs++] = g_chains[i];
    for (uint32_t i = 0; i < ncs; i++)          /* selección: pocas entradas */
        for (uint32_t j = i + 1; j < ncs; j++)
            if (cs[j].count > cs[i].count) { const chain_slot t = cs[i]; cs[i] = cs[j]; cs[j] = t; }
    for (uint32_t i = 0; i < ncs && i < 40; i++) {
        fprintf(f, "%6.2f%%  ", vtotal ? 100.0 * cs[i].count / vtotal : 0.0);
        for (int k = 0; k < CHAIN && cs[i].rva[k]; k++) {
            char name[96] = "?";
            union { SYMBOL_INFO s; char buf[sizeof(SYMBOL_INFO) + 96]; } u;
            memset(&u, 0, sizeof u);
            u.s.SizeOfStruct = sizeof u.s; u.s.MaxNameLen = 95;
            DWORD64 disp = 0;
            if (syms && SymFromAddr(GetCurrentProcess(), g_base + cs[i].rva[k], &disp, &u.s)) snprintf(name, sizeof name, "%s", u.s.Name);
            fprintf(f, "%s%s", k ? " < " : "", name);
        }
        fprintf(f, "\n");
    }
    free(cs);
    fclose(f);
}
#endif /* _WIN32 */
