/* Biblioteca de DLC del launcher: ver dlc_lib.h. */
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "dlc_lib.h"
#include "../dlc/dlc.h"

#define MAX_EDAT_BYTES (64u << 20)   /* el más grande conocido ronda los 20 MB */

static wchar_t g_lib[MAX_PATH], g_act[MAX_PATH];
static dlc_item g_it[DLC_LIB_MAX];
static int g_n;

/* ---- archivos ----------------------------------------------------------------- */

static size_t handle_read(void *ctx, uint64_t at, void *buf, size_t n) {
    LARGE_INTEGER o;
    DWORD got = 0;
    o.QuadPart = (LONGLONG)at;
    if (!SetFilePointerEx((HANDLE)ctx, o, NULL, FILE_BEGIN) || !ReadFile((HANDLE)ctx, buf, (DWORD)n, &got, NULL)) return 0;
    return got;
}

static int read_info(const wchar_t *path, dlc_info *d, uint64_t *size) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER s = { 0 };
    GetFileSizeEx(f, &s);
    if (size) *size = (uint64_t)s.QuadPart;
    const int r = (uint64_t)s.QuadPart <= MAX_EDAT_BYTES ? dlc_read(handle_read, f, d) : -1;
    CloseHandle(f);
    return r;
}

static int file_exists_w(const wchar_t *p) {
    const DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* Si a y b son el mismo archivo en disco (enlaces duros incluidos). */
static int same_file(const wchar_t *a, const wchar_t *b) {
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE fa = CreateFileW(a, 0, share, NULL, OPEN_EXISTING, 0, NULL);
    HANDLE fb = CreateFileW(b, 0, share, NULL, OPEN_EXISTING, 0, NULL);
    BY_HANDLE_FILE_INFORMATION ia, ib;
    const int r = fa != INVALID_HANDLE_VALUE && fb != INVALID_HANDLE_VALUE && GetFileInformationByHandle(fa, &ia) &&
                  GetFileInformationByHandle(fb, &ib) && ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber &&
                  ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
    if (fa != INVALID_HANDLE_VALUE) CloseHandle(fa);
    if (fb != INVALID_HANDLE_VALUE) CloseHandle(fb);
    return r;
}

static void active_path(char cat, int num, wchar_t *out) {
    _snwprintf(out, MAX_PATH, L"%s\\%c\\%03d.EDAT", g_act, cat, num);
    out[MAX_PATH - 1] = 0;
}

/* Borra una carpeta entera; con undo va a la papelera. */
static void del_tree(const wchar_t *dir, int undo) {
    wchar_t from[MAX_PATH + 2] = { 0 };
    wcsncpy(from, dir, MAX_PATH);   /* SHFileOperation pide doble terminador */
    SHFILEOPSTRUCTW op = { 0 };
    op.wFunc = FO_DELETE;
    op.pFrom = from;
    op.fFlags = (FILEOP_FLAGS)(FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | (undo ? FOF_ALLOWUNDO : 0));
    SHFileOperationW(&op);
}

/* Llama a fn con cada archivo con extensión ext (".EDAT", ".zip") debajo de dir. */
typedef void (*file_fn)(const wchar_t *path, void *ctx);
static void walk(const wchar_t *dir, const wchar_t *ext, file_fn fn, void *ctx) {
    wchar_t pat[MAX_PATH];
    _snwprintf(pat, MAX_PATH, L"%s\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.') continue;
        wchar_t p[MAX_PATH];
        _snwprintf(p, MAX_PATH, L"%s\\%s", dir, fd.cFileName);
        p[MAX_PATH - 1] = 0;
        const size_t l = wcslen(fd.cFileName);
        const size_t el = wcslen(ext);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) walk(p, ext, fn, ctx);
        else if (l > el && !_wcsicmp(fd.cFileName + l - el, ext)) fn(p, ctx);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* ---- lista ---------------------------------------------------------------------- */

static void add_item(const wchar_t *path, void *ctx) {
    const wchar_t *pack = (const wchar_t *)ctx;
    dlc_info d;
    if (g_n >= DLC_LIB_MAX || read_info(path, &d, NULL)) return;
    dlc_item *it = &g_it[g_n++];
    memset(it, 0, sizeof *it);
    wcsncpy(it->pack, pack, 79);
    wcsncpy(it->path, path, 299);
    it->category = d.category;
    it->number = d.number;
    if (!MultiByteToWideChar(932, 0, d.name, -1, it->name, 64)) wcscpy(it->name, L"(sin nombre)");
    it->name[63] = 0;
    wchar_t a[MAX_PATH];
    active_path(d.category, d.number, a);
    it->enabled = d.number < dlc_capacity(d.category) && same_file(a, path);
}

static void scan_library(void) {
    g_n = 0;
    wchar_t pat[MAX_PATH];
    _snwprintf(pat, MAX_PATH, L"%s\\*", g_lib);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.' || !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        wchar_t dir[MAX_PATH];
        _snwprintf(dir, MAX_PATH, L"%s\\%s", g_lib, fd.cFileName);
        walk(dir, L".EDAT", add_item, fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* Un archivo de la carpeta activa que no es de la biblioteca: se mueve a «Instalado antes» y se
 * vuelve a enlazar donde estaba (si su número está dentro del cupo; si no, el juego no lo lee). */
static void adopt(const wchar_t *path, void *ctx) {
    int *adopted = (int *)ctx;
    for (int i = 0; i < g_n; i++)
        if (same_file(path, g_it[i].path)) return;
    dlc_info d;
    if (read_info(path, &d, NULL)) return;   /* no es un .EDAT que entendamos: se deja en paz */
    wchar_t dir[MAX_PATH], dest[MAX_PATH];
    _snwprintf(dir, MAX_PATH, L"%s\\Instalado antes\\%c", g_lib, d.category);
    SHCreateDirectoryExW(NULL, dir, NULL);
    _snwprintf(dest, MAX_PATH, L"%s\\%c%03d.EDAT", dir, d.category, d.number);
    for (int k = 2; file_exists_w(dest) && k < 100; k++) _snwprintf(dest, MAX_PATH, L"%s\\%c%03d_%d.EDAT", dir, d.category, d.number, k);
    if (!MoveFileW(path, dest)) return;
    if (d.number < dlc_capacity(d.category)) CreateHardLinkW(path, dest, NULL);
    (*adopted)++;
}

void dlc_lib_init(const wchar_t *root) {
    _snwprintf(g_lib, MAX_PATH, L"%s\\game\\data\\dlc", root);
    _snwprintf(g_act, MAX_PATH, L"%s\\game\\data\\ms\\PSP\\GAME\\ULJM05681", root);
}

int dlc_lib_scan(void) {
    scan_library();
    int adopted = 0;
    walk(g_act, L".EDAT", adopt, &adopted);
    if (adopted) scan_library();
    return g_n;
}

const dlc_item *dlc_lib_items(int *count) {
    *count = g_n;
    return g_it;
}

/* ---- activar ---------------------------------------------------------------------- */

/* El elemento y su pareja: una canción (B) y su audio (D) con el mismo número en el mismo paquete. */
static int group_of(int i, int *out) {
    int n = 0;
    out[n++] = i;
    const char pair = g_it[i].category == 'B' ? 'D' : g_it[i].category == 'D' ? 'B' : 0;
    for (int k = 0; pair && k < g_n; k++)
        if (g_it[k].category == pair && g_it[k].number == g_it[i].number && !wcscmp(g_it[k].pack, g_it[i].pack)) {
            out[n++] = k;
            break;
        }
    return n;
}

static int slot_free(const int *g, int n, int num) {
    for (int k = 0; k < n; k++) {
        wchar_t a[MAX_PATH];
        if (num >= dlc_capacity(g_it[g[k]].category)) return 0;
        active_path(g_it[g[k]].category, num, a);
        if (file_exists_w(a)) return 0;
    }
    return 1;
}

/* Reescribe el número dentro del archivo de la biblioteca. */
static int renumber(dlc_item *it, int num) {
    dlc_info d;
    char digits[3];
    if (read_info(it->path, &d, NULL) || dlc_digits(d.category, num, digits)) return -1;
    HANDLE f = CreateFileW(it->path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER o;
    DWORD put = 0;
    o.QuadPart = (LONGLONG)d.number_at;
    const int ok = SetFilePointerEx(f, o, NULL, FILE_BEGIN) && WriteFile(f, digits, 3, &put, NULL) && put == 3;
    CloseHandle(f);
    if (ok) it->number = num;
    return ok ? 0 : -1;
}

int dlc_lib_enable(int i, int on, wchar_t *msg, size_t msg_len) {
    if (i < 0 || i >= g_n) return -1;
    int g[2];
    const int n = group_of(i, g);
    for (int k = 0; k < n; k++) {   /* primero, fuera lo que hubiera de este grupo */
        dlc_item *it = &g_it[g[k]];
        wchar_t a[MAX_PATH];
        active_path(it->category, it->number, a);
        if (same_file(a, it->path)) DeleteFileW(a);
        it->enabled = 0;
    }
    if (!on) return 0;
    int num = g_it[i].number;
    if (!slot_free(g, n, num))
        for (num = 0; num < dlc_capacity(g_it[i].category) && !slot_free(g, n, num); num++) {}
    if (num >= dlc_capacity(g_it[i].category)) {
        _snwprintf(msg, msg_len, L"No hay números libres en la carpeta %c (el juego lee %d): desactiva otro primero.",
                   g_it[i].category, dlc_capacity(g_it[i].category));
        return -1;
    }
    for (int k = 0; k < n; k++) {
        dlc_item *it = &g_it[g[k]];
        wchar_t dir[MAX_PATH], a[MAX_PATH];
        if (it->number != num && renumber(it, num)) {
            _snwprintf(msg, msg_len, L"No se pudo cambiar el número de %s.", it->name);
            return -1;
        }
        _snwprintf(dir, MAX_PATH, L"%s\\%c", g_act, it->category);
        SHCreateDirectoryExW(NULL, dir, NULL);
        active_path(it->category, num, a);
        if (!CreateHardLinkW(a, it->path, NULL)) {
            _snwprintf(msg, msg_len, L"No se pudo activar %s (error %lu).", it->name, GetLastError());
            return -1;
        }
        it->enabled = 1;
    }
    return 0;
}

/* ---- añadir y quitar ---------------------------------------------------------------- */

typedef struct {
    wchar_t pack_dir[MAX_PATH];
    int added, duplicates, invalid;
} add_ctx;

static void copy_one(const wchar_t *src, void *vctx) {
    add_ctx *c = (add_ctx *)vctx;
    dlc_info d;
    uint64_t size = 0;
    if (read_info(src, &d, &size)) { c->invalid++; return; }
    /* El mismo contenido ya en la biblioteca (misma carpeta, nombre y tamaño): no se repite. */
    wchar_t name[64];
    MultiByteToWideChar(932, 0, d.name, -1, name, 64);
    name[63] = 0;
    for (int i = 0; i < g_n; i++) {
        if (g_it[i].category != d.category || wcscmp(g_it[i].name, name)) continue;
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(g_it[i].path, GetFileExInfoStandard, &fa) &&
            ((uint64_t)fa.nFileSizeHigh << 32 | fa.nFileSizeLow) == size) { c->duplicates++; return; }
    }
    wchar_t dir[MAX_PATH], dest[MAX_PATH];
    _snwprintf(dir, MAX_PATH, L"%s\\%c", c->pack_dir, d.category);
    SHCreateDirectoryExW(NULL, dir, NULL);
    _snwprintf(dest, MAX_PATH, L"%s\\%c%03d.EDAT", dir, d.category, d.number);
    for (int k = 2; file_exists_w(dest) && k < 100; k++) _snwprintf(dest, MAX_PATH, L"%s\\%c%03d_%d.EDAT", dir, d.category, d.number, k);
    if (CopyFileW(src, dest, TRUE)) c->added++;
    else c->invalid++;
}

/* Un .zip se abre con el tar.exe de Windows 10/11 (libarchive: no escribe fuera de la carpeta). */
static int unzip(const wchar_t *zip, const wchar_t *dest) {
    wchar_t sys[MAX_PATH], cmd[3 * MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    _snwprintf(cmd, 3 * MAX_PATH, L"\"%s\\tar.exe\" -xf \"%s\" -C \"%s\"", sys, zip, dest);
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code == 0 ? 0 : -1;
}

/* Un .zip dentro de la carpeta que se añade (así vienen los paquetes de la comunidad). */
static void copy_zip(const wchar_t *zip, void *vctx) {
    wchar_t tmp[MAX_PATH];
    _snwprintf(tmp, MAX_PATH, L"%s\\.tmp\\z", g_lib);
    del_tree(tmp, 0);
    SHCreateDirectoryExW(NULL, tmp, NULL);
    if (!unzip(zip, tmp)) walk(tmp, L".EDAT", copy_one, vctx);
    del_tree(tmp, 0);
}

int dlc_lib_add(const wchar_t *source, wchar_t *msg, size_t msg_len) {
    const DWORD attr = GetFileAttributesW(source);
    const size_t sl = wcslen(source);
    const int is_zip = sl > 4 && !_wcsicmp(source + sl - 4, L".zip");
    if (attr == INVALID_FILE_ATTRIBUTES || (!(attr & FILE_ATTRIBUTE_DIRECTORY) && !is_zip)) {
        _snwprintf(msg, msg_len, L"Arrastra una carpeta o un .zip con archivos .EDAT.");
        return -1;
    }
    dlc_lib_scan();

    /* Nombre del paquete: el de la carpeta o del zip, sin extensión y sin repetir. */
    const wchar_t *base = wcsrchr(source, L'\\');
    base = base ? base + 1 : source;
    wchar_t pack[72];
    wcsncpy(pack, base, 71);
    pack[71] = 0;
    if (is_zip && wcslen(pack) > 4) pack[wcslen(pack) - 4] = 0;
    add_ctx c = { 0 };
    _snwprintf(c.pack_dir, MAX_PATH, L"%s\\%s", g_lib, pack);
    for (int k = 2; GetFileAttributesW(c.pack_dir) != INVALID_FILE_ATTRIBUTES && k < 100; k++)
        _snwprintf(c.pack_dir, MAX_PATH, L"%s\\%s (%d)", g_lib, pack, k);
    const wchar_t *pack_name = wcsrchr(c.pack_dir, L'\\') + 1;

    wchar_t tmp[MAX_PATH];
    _snwprintf(tmp, MAX_PATH, L"%s\\.tmp", g_lib);
    const wchar_t *from = source;
    if (is_zip) {
        del_tree(tmp, 0);
        SHCreateDirectoryExW(NULL, tmp, NULL);
        if (unzip(source, tmp)) {
            del_tree(tmp, 0);
            _snwprintf(msg, msg_len, L"No se pudo abrir el zip.");
            return -1;
        }
        from = tmp;
    }
    walk(from, L".EDAT", copy_one, &c);
    if (is_zip) del_tree(tmp, 0);
    else walk(from, L".zip", copy_zip, &c);

    /* Activar lo nuevo que quepa. Una canción arrastra su audio (D) consigo, así que la pareja
     * llega ya activada y se cuenta una vez. */
    dlc_lib_scan();
    int on = 0, full = 0;
    wchar_t why[256] = L"";
    for (int i = 0; i < g_n; i++) {
        if (wcscmp(g_it[i].pack, pack_name) || g_it[i].enabled) continue;
        if (dlc_lib_enable(i, 1, why, 256) == 0) on++;
        else full++;
    }
    _snwprintf(msg, msg_len, L"«%s»: %d archivos nuevos, %d activados%s%s. Omitidos: %d repetidos, %d no válidos.",
               pack_name, c.added, on, full ? L", " : L"", full ? L"algunos sin número libre" : L"", c.duplicates, c.invalid);
    if (!c.added) del_tree(c.pack_dir, 0);
    return c.added;
}

int dlc_lib_remove_pack(const wchar_t *pack) {
    wchar_t msg[64];
    for (int i = 0; i < g_n; i++)
        if (!wcscmp(g_it[i].pack, pack) && g_it[i].enabled) dlc_lib_enable(i, 0, msg, 64);
    wchar_t dir[MAX_PATH];
    _snwprintf(dir, MAX_PATH, L"%s\\%s", g_lib, pack);
    del_tree(dir, 1);
    dlc_lib_scan();
    return 0;
}
