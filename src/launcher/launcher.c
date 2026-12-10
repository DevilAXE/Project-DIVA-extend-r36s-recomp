/* DivaExtendRecomp Launcher (Windows, Win32 nativo, sin dependencias).
 *
 * 1. Pide tu copia del juego (ISO de Hatsune Miku: Project DIVA extend, NPJH50465 v1.01).
 * 2. La prepara en tu PC: verifica el SHA1, la extrae, descifra y reubica el EBOOT,
 *    genera el C y compila el port. Nada del juego sale de tu equipo.
 * 3. Edita las opciones (settings.ini) y lanza el juego.
 *
 * La interfaz se dibuja a mano (GDI + WIC) sobre un búfer de 32 bits. El arte de fondo
 * (PIC1.PNG / ICON0.PNG) sale de TU ISO en tiempo de ejecución; nunca se distribuye.
 *
 * Todo lo derivado del juego queda en game\ y build\, fuera de git.
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <objbase.h>
#include <wincodec.h>
#include <urlmon.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <wchar.h>

#include "../host/settings.h"   /* las mismas opciones que lee el juego */
#include "dlc_lib.h"
#include "../lang/lang.h"
#include "../lang/cpk.h"
#include "../lang/font.h"
#include "../lang/image.h"
#include "../lang/png.h"

#define APP_TITLE L"DivaExtendRecomp Launcher"
#define EXPECTED_SHA1 "1549099B9C2254088B87853B8554AFA840949D9F"
#define BASE_ADDR 0x08804000u

#define WM_APP_LOG  (WM_APP + 1)
#define WM_APP_DONE (WM_APP + 2)
#define WM_APP_DLC  (WM_APP + 3)

static HWND g_wnd;
static wchar_t g_root[MAX_PATH];      /* carpeta del proyecto */
static wchar_t g_iso_path[MAX_PATH];
static volatile LONG g_busy;

/* ---- utilidades -------------------------------------------------------- */

static void path_join(wchar_t *out, size_t n, const wchar_t *a, const wchar_t *b) {
    _snwprintf(out, n, L"%s\\%s", a, b);
    out[n - 1] = 0;
}

static int file_exists(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* Sube desde el exe hasta la carpeta que tiene CMakeLists.txt y scripts\. */
static int find_root(void) {
    GetModuleFileNameW(NULL, g_root, MAX_PATH);
    for (int up = 0; up < 6; up++) {
        wchar_t *slash = wcsrchr(g_root, L'\\');
        if (!slash) return 0;
        *slash = 0;
        wchar_t a[MAX_PATH], b[MAX_PATH];
        path_join(a, MAX_PATH, g_root, L"CMakeLists.txt");
        path_join(b, MAX_PATH, g_root, L"scripts\\build.ps1");
        if (file_exists(a) && file_exists(b)) return 1;
        path_join(a, MAX_PATH, g_root, L"sdk\\lib\\libpsprecomp.a");   /* paquete para otros PC */
        if (file_exists(a)) return 1;
    }
    return 0;
}

/* La interfaz del launcher en inglés . */
static const wchar_t *const UI_EN[][2] = {
    { L"¡A cantar! El juego está en marcha.", L"Let's sing! The game is running." },
    { L"No se pudo iniciar el juego.", L"The game could not be started." },
    { L"Aquí verás el progreso al preparar el juego.", L"Progress shows up here while the game is prepared." },
    { L"Después de jugar, aquí aparece lo que escribió el juego.", L"After playing, the game's own log shows up here." },
    { L"Ventana", L"Window" },
    { L"Sin bordes", L"Borderless" },
    { L"Pantalla completa", L"Fullscreen" },
    { L"Software (sin GPU)", L"Software (no GPU)" },
    { L"Japonés (original)", L"Japanese (original)" },
    { L"Gráficos", L"Graphics" },
    { L"Resolución", L"Resolution" },
    { L"Idioma", L"Language" },
    { L"Pantalla", L"Display" },
    { L"Preparar juego", L"Prepare Game" },
    { L"Elegir ISO", L"Choose ISO" },
    { L"Partidas", L"Saves" },
    { L"Cerrar", L"Close" },
    { L"Ocultar", L"Hide" },
    { L"Registro", L"Log" },
    { L"Suavizado", L"Smoothing" },
    { L"Mostrar FPS", L"Show FPS" },
    { L"Volumen", L"Volume" },
    { L"Port nativo para PC  ·  DivaExtendRecomp", L"Native PC port  ·  DivaExtendRecomp" },
    { L"Preparada", L"Ready" },
    { L"Elige tu ISO para empezar", L"Choose your ISO to begin" },
    { L"Opciones", L"Options" },
    { L"Al elegir tu ISO se mostrará su arte", L"Your ISO's artwork appears once you choose it" },
    { L"DLC y contenido extra", L"DLC and extra content" },
    { L"Arrastra aquí carpetas o .zip con archivos .EDAT. Nada se descarga ni se sube.", L"Drop folders or .zip files with .EDAT files here. Nothing is downloaded or uploaded." },
    { L"Añadir .zip…", L"Add .zip…" },
    { L"Añadir carpeta…", L"Add folder…" },
    { L"Añadiendo el paquete… (copia los archivos a tu biblioteca)", L"Adding the pack… (copying the files to your library)" },
    { L"Canciones", L"Songs" },
    { L"Módulos", L"Modules" },
    { L"Cuarto", L"Room" },
    { L"Otros", L"Other" },
    { L"Quitar paquete", L"Remove pack" },
    { L"Nada aquí todavía.", L"Nothing here yet." },
    { L"Después de activar o desactivar algo, en el juego: Opciones → Importar cont. adic. (en japonés, 追加データインポート). "
      L"Lo que el juego no encuentre al jugarlo te devuelve a la lista sin colgarse.",
      L"After turning something on or off, in the game: Options → Import Additional Data (in Japanese, 追加データインポート). "
      L"Anything the game can't find just sends you back to the list; it won't crash." },
    { L"No se pudo añadir.", L"Could not add it." },
    { L"Elige un paquete de DLC", L"Choose a DLC pack" },
    { L"Elige una carpeta con archivos .EDAT", L"Choose a folder with .EDAT files" },
    { L"%s %s (%c/%03d). Para que el juego lo note: Opciones → Importar cont. adic. (en japonés, 追加データインポート).", L"%s %s (%c/%03d). For the game to see it: Options → Import Additional Data (in Japanese, 追加データインポート)." },
    { L"Desactivado:", L"Turned off:" },
    { L"Activado:", L"Turned on:" },
    { L"¿Quitar el paquete «%s»? Sus archivos van a la papelera.", L"Remove the pack \"%s\"? Its files go to the Recycle Bin." },
    { L"Paquete «%s» quitado.", L"Pack \"%s\" removed." },
    { L"Instalando la traducción... (unos minutos, no cierres el launcher)", L"Installing the translation... (a few minutes, keep the launcher open)" },
    { L"Elige tu ISO de Project DIVA extend", L"Choose your Project DIVA extend ISO" },
    { L"ISO elegida. Pulsa «Preparar juego» (unos minutos, solo la primera vez).", L"ISO chosen. Click \"Prepare Game\" (a few minutes, first time only)." },
    { L"Preparando... no cierres el launcher.", L"Preparing... keep the launcher open." },
    { L"Traducción instalada y elegida en «Idioma». ¡Pulsa JUGAR!", L"Translation installed and chosen under \"Language\". Click PLAY!" },
    { L"No se pudo instalar la traducción: mira el registro.", L"The translation could not be installed: check the log." },
    { L"¡Listo! Tu juego está preparado. Pulsa JUGAR.", L"Done! Your game is ready. Click PLAY." },
    { L"La preparación falló: mira el registro.", L"Preparing failed: check the log." },
    { L"Se está preparando el juego. ¿Salir de todos modos?", L"The game is being prepared. Quit anyway?" },
    { L"Tu juego está preparado. ¡Pulsa JUGAR!", L"Your game is ready. Click PLAY!" },
    { L"TU COPIA DEL JUEGO", L"YOUR COPY OF THE GAME" },
    { L"Elige tu ISO para empezar.", L"Choose your ISO to begin." },
    { L"\x25B6  JUGAR", L"\x25B6  PLAY" },
    /* el registro (logf_ traduce su formato) */
    { L"  verificando... %d%%", L"  verifying... %d%%" },
    { L"  %u reubicaciones aplicadas, imagen de %u bytes", L"  %u relocations applied, %u-byte image" },
    { L"  no se pudo ejecutar: %s", L"  could not run: %s" },
    { L"  descargando %s ...", L"  downloading %s ..." },
    { L"ERROR: no se pudo descargar (¿hay internet?).", L"ERROR: the download failed (is there an internet connection?)." },
    { L"ERROR: el archivo descargado no es el esperado (SHA256 distinto); no se usa.", L"ERROR: the downloaded file is not the expected one (different SHA256); it is not used." },
    { L"ERROR: falta sdk\\hooks.txt.", L"ERROR: sdk\\hooks.txt is missing." },
    { L"ERROR: no hay C generado en build\\generated.", L"ERROR: there is no generated C in build\\generated." },
    { L"ERROR: no se pudo ejecutar Zig.", L"ERROR: Zig could not be run." },
    { L"  compilando... %d%% (%d de %d)", L"  compiling... %d%% (%d of %d)" },
    { L"ERROR: falló la compilación de %s.", L"ERROR: compiling %s failed." },
    { L"  enlazando...", L"  linking..." },
    { L"[1/6] Verificando la ISO (SHA1)...", L"[1/6] Checking the ISO (SHA1)..." },
    { L"ERROR: no se pudo leer la ISO.", L"ERROR: the ISO could not be read." },
    { L"ERROR: esta ISO no es NPJH50465 v1.01 (SHA1 %s). El port solo admite esa versión.", L"ERROR: this ISO is not NPJH50465 v1.01 (SHA1 %s). The port only supports that version." },
    { L"  ISO correcta (NPJH50465 v1.01).", L"  ISO OK (NPJH50465 v1.01)." },
    { L"[2/6] Extrayendo la ISO en game\\jp...", L"[2/6] Extracting the ISO into game\\jp..." },
    { L"ERROR: falló la extracción.", L"ERROR: extraction failed." },
    { L"[3/6] Descifrando el EBOOT...", L"[3/6] Decrypting the EBOOT..." },
    { L"ERROR: no se pudo descifrar el EBOOT.", L"ERROR: the EBOOT could not be decrypted." },
    { L"[4/6] Reubicando el EBOOT en 0x08804000...", L"[4/6] Relocating the EBOOT to 0x08804000..." },
    { L"ERROR: falló la reubicación.", L"ERROR: relocation failed." },
    { L"[5/6] Generando el C del juego...", L"[5/6] Generating the game's C code..." },
    { L"ERROR: falló la generación de C.", L"ERROR: generating the C code failed." },
    { L"[6/6] Compilando el port (varios minutos la primera vez)...", L"[6/6] Compiling the port (several minutes the first time)..." },
    { L"  primera vez: el compilador Zig (100 MB) se descarga de ziglang.org.", L"  first time: the Zig compiler (100 MB) is downloaded from ziglang.org." },
    { L"ERROR: falló la compilación.", L"ERROR: compiling failed." },
    { L"Idiomas incluidos (español e inglés)...", L"Built-in languages (English and Spanish)..." },
    { L"Listo: el juego está preparado. Pulsa «Jugar».", L"Done: the game is ready. Click \"Play\"." },
    { L"  dudoso (se deja el original): %s", L"  doubtful (the original is kept): %s" },
    { L"  cambia: %s", L"  changes: %s" },
    { L"[1/4] Usando la ISO traducida %s...", L"[1/4] Using the translated ISO %s..." },
    { L"[1/4] Aplicando el parche %s a tu ISO japonesa...", L"[1/4] Applying the patch %s to your Japanese ISO..." },
    { L"ERROR: falta xdelta3 en tools\\xdelta3.", L"ERROR: xdelta3 is missing from tools\\xdelta3." },
    { L"ERROR: elige primero tu ISO japonesa («Elegir ISO»).", L"ERROR: choose your Japanese ISO first (\"Choose ISO\")." },
    { L"ERROR: xdelta3 no pudo aplicar el parche.", L"ERROR: xdelta3 could not apply the patch." },
    { L"ERROR: no se pudo verificar el resultado del parche.", L"ERROR: the patched result could not be verified." },
    { L"  Aviso: %d bloques no cuadran: tu ISO no es exactamente la del autor del parche.", L"  Warning: %d blocks do not match: your ISO is not exactly the patch author's." },
    { L"[2/4] Buscando qué archivos cambia la traducción...", L"[2/4] Finding which files the translation changes..." },
    { L"ERROR: no se pudo leer la ISO parcheada.", L"ERROR: the patched ISO could not be read." },
    { L"ERROR: el resultado no es una ISO válida o no cambia nada.", L"ERROR: the result is not a valid ISO or changes nothing." },
    { L"ERROR: el EBOOT de la traducción sale dañado con tu ISO (el parche se hizo sobre otra copia).", L"ERROR: the translation's EBOOT comes out damaged with your ISO (the patch was made for another copy)." },
    { L"  Usa la ISO traducida completa (arrástrala aquí) o el parche hecho para tu versión.", L"  Use the complete translated ISO (drop it here) or a patch made for your version." },
    { L"[3/4] Preparando su EBOOT...", L"[3/4] Preparing its EBOOT..." },
    { L"ERROR: falta el EBOOT japonés reubicado.", L"ERROR: the relocated Japanese EBOOT is missing." },
    { L"ERROR: el EBOOT de la traducción va cifrado; todavía no se admite.", L"ERROR: the translation's EBOOT is encrypted; that is not supported yet." },
    { L"ERROR: no se pudo reubicar el EBOOT de la traducción.", L"ERROR: the translation's EBOOT could not be relocated." },
    { L"[4/4] Enlazando el resto del disco (sin copiar)...", L"[4/4] Linking the rest of the disc (no copies)..." },
    { L"Listo: %d archivos traducidos. Idioma elegido: %s.", L"Done: %d translated files. Language chosen: %s." },
    { L"  línea %d: no es «dirección = texto».", L"  line %d: not \"address = text\"." },
    { L"  línea %d: %08X no es el comienzo de una frase del EBOOT.", L"  line %d: %08X is not the start of a sentence in the EBOOT." },
    { L"  línea %d: %08X repetida.", L"  line %d: %08X repeated." },
    { L"  línea %d: la letra U+%04X no está en letras.txt ni en Shift-JIS.", L"  line %d: the letter U+%04X is neither in letras.txt nor in Shift-JIS." },
    { L"  línea %d: %08X no cabe (%u bytes en un hueco de %u).", L"  line %d: %08X does not fit (%u bytes in a %u-byte slot)." },
    { L"ERROR: no se pudo cargar %s.", L"ERROR: %s could not be loaded." },
    { L"ERROR: la fuente «%s» no está (GDI eligió «%s»).", L"ERROR: the font \"%s\" is missing (GDI chose \"%s\")." },
    { L"  %s_imagenes.txt, línea %d: no es «archivo | x,y,ancho,alto | x,base | estilo | texto».", L"  %s_imagenes.txt, line %d: not \"file | x,y,width,height | x,base | style | text\"." },
    { L"  línea %d: no se pudo leer %hs del CPK.", L"  line %d: %hs could not be read from the CPK." },
    { L"ERROR: no se pudo leer %s.", L"ERROR: %s could not be read." },
    { L"ERROR: no se pudo leer %hs del CPK.", L"ERROR: %hs could not be read from the CPK." },
    { L"ERROR: no sé dibujar la letra U+%04X de letras.txt.", L"ERROR: cannot draw the letter U+%04X from letras.txt." },
    { L"  imágenes: %d archivos con texto redibujado.", L"  pictures: %d files with redrawn text." },
    { L"ERROR: no se pudo copiar %s.", L"ERROR: %s could not be copied." },
    { L"ERROR: no se pudo escribir %hs.", L"ERROR: %hs could not be written." },
    { L"ERROR: falta %s o lang\\letras.txt.", L"ERROR: %s or lang\\letras.txt is missing." },
    { L"ERROR: falta el EBOOT japonés reubicado: prepara el juego primero.", L"ERROR: the relocated Japanese EBOOT is missing: prepare the game first." },
    { L"ERROR: lang\\letras.txt está mal escrito.", L"ERROR: lang\\letras.txt is malformed." },
    { L"ERROR: el EBOOT reubicado no es válido.", L"ERROR: the relocated EBOOT is not valid." },
    { L"ERROR: no se pudo escribir %s.", L"ERROR: %s could not be written." },
    { L"  fuente: %d letras nuevas en Diva2ExData.cpk...", L"  font: %d new letters in Diva2ExData.cpk..." },
    { L"  Aviso: sin la fuente nueva, los acentos se verán como kana.", L"  Warning: without the new font, accents will show as kana." },
    { L"Idioma %s: %d frases traducidas.", L"Language %s: %d translated sentences." },
    { L"  idioma %s...", L"  language %s..." },
    { L"%d idiomas rehechos.", L"%d languages rebuilt." },
};

/* La interfaz va en inglés salvo que el idioma del juego sea español o, con el japonés o una
 * traducción de terceros, que Windows esté en español. */
static int g_ui_en;
static void ui_lang_update(void) {
    g_ui_en = !strncmp(g_settings.lang, "en", 2) ? 1 : !strncmp(g_settings.lang, "es", 2) ? 0
            : PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_SPANISH;
}
/* Un texto de la interfaz en su idioma (la clave es el texto en español). */
static const wchar_t *T(const wchar_t *es) {
    for (size_t i = 0; g_ui_en && i < sizeof UI_EN / sizeof UI_EN[0]; i++)
        if (!wcscmp(es, UI_EN[i][0])) return UI_EN[i][1];
    return es;
}

/* Envía una línea al registro desde cualquier hilo. */
static void logf_(const wchar_t *fmt, ...) {
    wchar_t buf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, 1023, T(fmt), ap);   /* el registro también sigue el idioma de la interfaz */
    va_end(ap);
    buf[1023] = 0;
    if (g_wnd) PostMessageW(g_wnd, WM_APP_LOG, 0, (LPARAM)_wcsdup(buf));
    else {   /* modos de prueba sin ventana: a stdout, en UTF-8 */
        char u8[3200];
        const int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, u8, sizeof u8 - 1, NULL, NULL);
        DWORD put;
        if (n > 1) { u8[n - 1] = '\n'; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), u8, (DWORD)n, &put, NULL); }
    }
}

static void mkdirs(const wchar_t *path) {
    wchar_t tmp[MAX_PATH];
    wcsncpy(tmp, path, MAX_PATH - 1);
    tmp[MAX_PATH - 1] = 0;
    for (wchar_t *p = tmp + 3; *p; p++) {
        if (*p == L'\\' || *p == L'/') { wchar_t c = *p; *p = 0; CreateDirectoryW(tmp, NULL); *p = c; }
    }
    CreateDirectoryW(tmp, NULL);
}

/* ---- paso 1: SHA1 de la ISO (BCrypt) ----------------------------------- */

/* Hash de un archivo en hexadecimal (mayúsculas). progress: escribe el avance en el registro. */
static int hash_file(const wchar_t *path, LPCWSTR algorithm, ULONG dig_len, char *out_hex, int progress) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    BCRYPT_ALG_HANDLE alg = NULL; BCRYPT_HASH_HANDLE h = NULL;
    int ok = 0;
    if (BCryptOpenAlgorithmProvider(&alg, algorithm, NULL, 0) == 0 &&
        BCryptCreateHash(alg, &h, NULL, 0, NULL, 0, 0) == 0) {
        static uint8_t buf[1 << 20];
        DWORD got;
        LARGE_INTEGER size; GetFileSizeEx(f, &size);
        uint64_t done = 0; int last_pct = -1;
        while (ReadFile(f, buf, sizeof buf, &got, NULL) && got) {
            BCryptHashData(h, buf, got, 0);
            done += got;
            int pct = (int)(done * 100 / (uint64_t)size.QuadPart);
            if (progress && pct / 10 != last_pct / 10) { last_pct = pct; logf_(L"  verificando... %d%%", pct); }
        }
        uint8_t dig[64];
        if (dig_len <= sizeof dig && BCryptFinishHash(h, dig, dig_len, 0) == 0) {
            for (ULONG i = 0; i < dig_len; i++) sprintf(out_hex + i * 2, "%02X", dig[i]);
            ok = 1;
        }
    }
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return ok;
}

static int sha1_file(const wchar_t *path, char out_hex[41]) { return hash_file(path, BCRYPT_SHA1_ALGORITHM, 20, out_hex, 1); }

/* ---- paso 2: extraer la ISO (ISO9660, solo PSP_GAME) -------------------- */

static HANDLE g_isof;

static int iso_read(uint32_t lba, uint32_t bytes, void *out) {
    LARGE_INTEGER off; off.QuadPart = (LONGLONG)lba * 2048;
    if (!SetFilePointerEx(g_isof, off, NULL, FILE_BEGIN)) return 0;
    DWORD got;
    return ReadFile(g_isof, out, bytes, &got, NULL) && got == bytes;
}

static int iso_copy(uint32_t lba, uint32_t size, const wchar_t *dst) {
    HANDLE o = CreateFileW(dst, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (o == INVALID_HANDLE_VALUE) return 0;
    static uint8_t buf[1 << 20];
    LARGE_INTEGER off; off.QuadPart = (LONGLONG)lba * 2048;
    SetFilePointerEx(g_isof, off, NULL, FILE_BEGIN);
    uint32_t left = size;
    int ok = 1;
    while (left) {
        DWORD want = left > sizeof buf ? sizeof buf : left, got, put;
        if (!ReadFile(g_isof, buf, want, &got, NULL) || got != want || !WriteFile(o, buf, got, &put, NULL)) { ok = 0; break; }
        left -= got;
    }
    CloseHandle(o);
    return ok;
}

static int iso_walk(uint32_t lba, uint32_t size, const wchar_t *dir, int depth) {
    if (depth > 8) return 1;
    uint8_t *d = (uint8_t *)malloc(size);
    if (!d || !iso_read(lba, size, d)) { free(d); return 0; }
    mkdirs(dir);
    for (uint32_t pos = 0; pos < size;) {
        uint8_t len = d[pos];
        if (!len) { pos = (pos / 2048 + 1) * 2048; continue; }       /* relleno hasta el siguiente sector */
        uint32_t elba = *(uint32_t *)(d + pos + 2), esize = *(uint32_t *)(d + pos + 10);
        uint8_t flags = d[pos + 25], nlen = d[pos + 32];
        const char *name = (const char *)(d + pos + 33);
        if (!(nlen == 1 && (name[0] == 0 || name[0] == 1))) {
            wchar_t wname[256]; int k = 0;
            for (int i = 0; i < nlen && i < 255 && name[i] != ';'; i++) wname[k++] = (wchar_t)(unsigned char)name[i];
            wname[k] = 0;
            wchar_t child[MAX_PATH];
            path_join(child, MAX_PATH, dir, wname);
            if (flags & 2) { if (!iso_walk(elba, esize, child, depth + 1)) { free(d); return 0; } }
            else {
                logf_(L"  %s (%u KB)", child + wcslen(g_root) + 1, esize / 1024);
                if (!iso_copy(elba, esize, child)) { free(d); return 0; }
            }
        }
        pos += len;
    }
    free(d);
    return 1;
}

static int extract_iso(const wchar_t *iso, const wchar_t *outdir) {
    g_isof = CreateFileW(iso, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (g_isof == INVALID_HANDLE_VALUE) return 0;
    uint8_t pvd[2048];
    int ok = iso_read(16, 2048, pvd) && pvd[0] == 1 && !memcmp(pvd + 1, "CD001", 5);
    if (ok) {
        const uint8_t *root = pvd + 156;
        ok = iso_walk(*(uint32_t *)(root + 2), *(uint32_t *)(root + 10), outdir, 0);
    }
    CloseHandle(g_isof);
    return ok;
}

/* ---- paso 4: reubicar el PRX (port de scripts/prxreloc.py) ------------- */

static uint8_t *read_all(const wchar_t *p, uint32_t *n) {
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER s; GetFileSizeEx(f, &s);
    uint8_t *b = (uint8_t *)malloc((size_t)s.QuadPart);
    DWORD got = 0;
    if (b && !ReadFile(f, b, (DWORD)s.QuadPart, &got, NULL)) { free(b); b = NULL; }
    CloseHandle(f);
    *n = got;
    return b;
}

#define RD16(p) (*(uint16_t *)(p))
#define RD32(p) (*(uint32_t *)(p))

static int relocate_prx(const wchar_t *in, const wchar_t *out_path) {
    uint32_t n;
    uint8_t *d = read_all(in, &n);
    if (!d || n < 52 || memcmp(d, "\x7f" "ELF", 4)) { free(d); return 0; }
    const uint16_t e_type = RD16(d + 16);
    const uint32_t entry = RD32(d + 24), phoff = RD32(d + 28), shoff = RD32(d + 32);
    const uint16_t phentsize = RD16(d + 42), phnum = RD16(d + 44), shentsize = RD16(d + 46), shnum = RD16(d + 48);

    uint32_t seg_off[8], seg_va[8], seg_fs[8], seg_ms[8], modinfo = 0; int nseg = 0;
    uint32_t mem_end = 0, file_end = 0;
    for (int i = 0; i < phnum && nseg < 8; i++) {
        const uint8_t *ph = d + phoff + i * phentsize;
        if (i == 0) modinfo = RD32(ph + 12) & 0x7FFFFFFFu;
        if (RD32(ph) != 1) continue;
        seg_off[nseg] = RD32(ph + 4); seg_va[nseg] = RD32(ph + 8);
        seg_fs[nseg] = RD32(ph + 16); seg_ms[nseg] = RD32(ph + 20);
        uint32_t m = seg_va[nseg] + (seg_ms[nseg] > seg_fs[nseg] ? seg_ms[nseg] : seg_fs[nseg]);
        if (m > mem_end) mem_end = m;
        if (seg_va[nseg] + seg_fs[nseg] > file_end) file_end = seg_va[nseg] + seg_fs[nseg];
        nseg++;
    }
    if (!nseg) { free(d); return 0; }
    uint8_t *img = (uint8_t *)calloc(1, mem_end + 4), *orig;
    for (int i = 0; i < nseg; i++) memcpy(img + seg_va[i], d + seg_off[i], seg_fs[i]);
    orig = (uint8_t *)malloc(mem_end + 4); memcpy(orig, img, mem_end + 4);

    /* Reubicaciones de tipo A (0x700000A0): R_MIPS_32/26/HI16/LO16, como el cargador. */
    uint32_t nrel = 0, cap = 0, *rel_off = NULL, *rel_info = NULL;
    for (int i = 0; i < shnum; i++) {
        const uint8_t *sh = d + shoff + i * shentsize;
        if (RD32(sh + 4) != 0x700000A0u) continue;
        uint32_t o = RD32(sh + 16), sz = RD32(sh + 20);
        for (uint32_t r = 0; r + 8 <= sz; r += 8) {
            if (nrel == cap) { cap = cap ? cap * 2 : 4096; rel_off = realloc(rel_off, cap * 4); rel_info = realloc(rel_info, cap * 4); }
            rel_off[nrel] = RD32(d + o + r); rel_info[nrel] = RD32(d + o + r + 4); nrel++;
        }
    }
    uint32_t *abs_off = (uint32_t *)malloc((nrel + 1) * 4);
    for (uint32_t i = 0; i < nrel; i++) {
        const uint32_t type = rel_info[i] & 0xFF, ob = (rel_info[i] >> 8) & 0xFF, ab = (rel_info[i] >> 16) & 0xFF;
        if (ob >= (uint32_t)nseg || ab >= (uint32_t)nseg) continue;
        const uint32_t at = seg_va[ob] + rel_off[i], to = BASE_ADDR + seg_va[ab];
        uint32_t op = RD32(img + at);
        if (type == 2) op += to;
        else if (type == 4) op = (op & 0xFC000000u) | (((op & 0x03FFFFFFu) + (to >> 2)) & 0x03FFFFFFu);
        else if (type == 5) {
            int16_t lo = 0;
            for (uint32_t t = i + 1; t < nrel; t++)
                if ((rel_info[t] & 0xFF) == 6) {
                    lo = *(int16_t *)(orig + seg_va[(rel_info[t] >> 8) & 0xFF] + rel_off[t]);
                    break;
                }
            const uint32_t full = ((op & 0xFFFFu) << 16) + (uint32_t)(int32_t)lo + to;
            op = (op & 0xFFFF0000u) | (((full + 0x8000u) >> 16) & 0xFFFFu);
        } else if (type == 6) op = (op & 0xFFFF0000u) | ((op + to) & 0xFFFFu);
        *(uint32_t *)(img + at) = op;
        abs_off[i] = BASE_ADDR + at;
    }

    /* ELF de salida: un solo PT_LOAD contiguo en 0x100 y las reubicaciones ya absolutas. */
    const uint32_t IMG = 0x100, rel_at = (IMG + file_end + 3) & ~3u, sh_at = (rel_at + nrel * 8 + 3) & ~3u;
    const uint32_t total = sh_at + 3 * 40 + 1;
    uint8_t *o = (uint8_t *)calloc(1, total);
    memcpy(o, "\x7f" "ELF\x01\x01\x01", 7);
    *(uint16_t *)(o + 16) = e_type; *(uint16_t *)(o + 18) = 8; *(uint32_t *)(o + 20) = 1;
    *(uint32_t *)(o + 24) = BASE_ADDR + entry; *(uint32_t *)(o + 28) = 52; *(uint32_t *)(o + 32) = sh_at;
    *(uint32_t *)(o + 36) = 0x10A23001u; *(uint16_t *)(o + 40) = 52; *(uint16_t *)(o + 42) = 32;
    *(uint16_t *)(o + 44) = 1; *(uint16_t *)(o + 46) = 40; *(uint16_t *)(o + 48) = 3; *(uint16_t *)(o + 50) = 1;
    uint32_t *ph = (uint32_t *)(o + 52);
    ph[0] = 1; ph[1] = IMG; ph[2] = BASE_ADDR; ph[3] = IMG + (modinfo - seg_off[0]);
    ph[4] = file_end; ph[5] = mem_end; ph[6] = 7; ph[7] = 0x40;
    memcpy(o + IMG, img, file_end);
    for (uint32_t i = 0; i < nrel; i++) { *(uint32_t *)(o + rel_at + i * 8) = abs_off[i]; *(uint32_t *)(o + rel_at + i * 8 + 4) = rel_info[i] & 0xFF; }
    uint32_t *sh = (uint32_t *)(o + sh_at);
    sh[10 + 1] = 3; sh[10 + 4] = sh_at + 120; sh[10 + 5] = 1; sh[10 + 8] = 1;            /* .shstrtab vacía */
    sh[20 + 1] = 0x700000A0u; sh[20 + 4] = rel_at; sh[20 + 5] = nrel * 8; sh[20 + 8] = 4; sh[20 + 9] = 8;

    HANDLE f = CreateFileW(out_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD put = 0;
    int ok = f != INVALID_HANDLE_VALUE && WriteFile(f, o, total, &put, NULL) && put == total;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    logf_(L"  %u reubicaciones aplicadas, imagen de %u bytes", nrel, file_end);
    free(d); free(img); free(orig); free(rel_off); free(rel_info); free(abs_off); free(o);
    return ok;
}

/* ---- procesos externos -------------------------------------------------- */

/* Ejecuta una orden y vuelca su salida al registro. Devuelve el código de salida. */
static DWORD run_logged(const wchar_t *cmdline, const wchar_t *cwd) {
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return (DWORD)-1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { sizeof si };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi;
    wchar_t *cmd = _wcsdup(cmdline);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, cwd, &si, &pi);
    free(cmd);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); logf_(L"  no se pudo ejecutar: %s", cmdline); return (DWORD)-1; }
    char buf[4096], line[1024]; int ln = 0; DWORD got;
    while (ReadFile(rd, buf, sizeof buf, &got, NULL) && got) {
        for (DWORD i = 0; i < got; i++) {
            if (buf[i] == '\n' || ln == (int)sizeof line - 1) {
                line[ln] = 0;
                if (ln && line[ln - 1] == '\r') line[--ln] = 0;
                if (ln) { wchar_t w[1024]; MultiByteToWideChar(CP_UTF8, 0, line, -1, w, 1024); logf_(L"  %s", w); }
                ln = 0;
            } else line[ln++] = buf[i];
        }
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return code;
}

/* ---- modo paquete: preparar sin herramientas de desarrollo -------------------
 * El paquete trae el launcher, allegrexrecomp, el runtime ya compilado (sdk\lib) y los objetos
 * del host (sdk\host). Lo que no se distribuye se descarga de su sitio oficial la primera vez y
 * se comprueba su SHA256: pspdecrypt (GPL, lleva las claves de PSP) y el compilador Zig. */
#define PSPDECRYPT_URL    L"https://github.com/John-K/pspdecrypt/releases/download/1.0/pspdecrypt-1.0-windows.zip"
#define PSPDECRYPT_SHA256 "B915E4CE30F4E0309C71B7044584A466BE17A181F889F40BCC7F6FD82BA2D045"
#define ZIG_URL           L"https://ziglang.org/download/0.17.1/zig-x86_64-windows-0.17.1.zip"
#define ZIG_SHA256        "B03F477A1943673E02ACA0F570E8030DFFD536CE1F45CBC4D3326EC31159562E"
#define ZIG_DIR           L"tools\\zig\\zig-x86_64-windows-0.17.1"

static int package_mode(void) {
    wchar_t p[MAX_PATH];
    path_join(p, MAX_PATH, g_root, L"sdk\\lib\\libpsprecomp.a");
    return file_exists(p);
}

/* Descarga url a zip (si no está ya, con el hash correcto) y la descomprime en dir. */
static int fetch_tool(const wchar_t *url, const char *sha256, const wchar_t *dir, const wchar_t *zip_name) {
    wchar_t zip[MAX_PATH], sys[MAX_PATH], cmd[3 * MAX_PATH];
    char hex[65] = { 0 };
    mkdirs(dir);
    path_join(zip, MAX_PATH, dir, zip_name);
    if (!file_exists(zip) || !hash_file(zip, BCRYPT_SHA256_ALGORITHM, 32, hex, 0) || strcmp(hex, sha256)) {
        logf_(L"  descargando %s ...", url);
        if (FAILED(URLDownloadToFileW(NULL, url, zip, 0, NULL))) { logf_(L"ERROR: no se pudo descargar (¿hay internet?)."); return 0; }
        if (!hash_file(zip, BCRYPT_SHA256_ALGORITHM, 32, hex, 0) || strcmp(hex, sha256)) {
            logf_(L"ERROR: el archivo descargado no es el esperado (SHA256 distinto); no se usa.");
            DeleteFileW(zip);
            return 0;
        }
    }
    GetSystemDirectoryW(sys, MAX_PATH);
    _snwprintf(cmd, 3 * MAX_PATH, L"\"%s\\tar.exe\" -xf \"%s\" -C \"%s\"", sys, zip, dir);
    return run_logged(cmd, dir) == 0;
}

/* allegrexrecomp emit con los hooks de sdk\hooks.txt (los mismos que usa scripts\regen.ps1). */
static int emit_c(const wchar_t *elf) {
    wchar_t hooks[MAX_PATH], tool[MAX_PATH], out[MAX_PATH];
    static wchar_t cmd[8192];
    path_join(hooks, MAX_PATH, g_root, L"sdk\\hooks.txt");
    path_join(tool, MAX_PATH, g_root, L"bin\\allegrexrecomp.exe");
    path_join(out, MAX_PATH, g_root, L"build\\generated");
    mkdirs(out);
    int n = _snwprintf(cmd, 8192, L"\"%s\" emit \"%s\" \"%s\" divaex", tool, elf, out);
    FILE *f = _wfopen(hooks, L"r");
    if (!f) { logf_(L"ERROR: falta sdk\\hooks.txt."); return 0; }
    char line[256];
    while (fgets(line, sizeof line, f) && n < 8000) {
        char *c = strchr(line, '#'); if (c) *c = 0;
        char addr[16] = "";
        if (sscanf(line, " %15[0-9A-Fa-f]", addr) == 1) n += _snwprintf(cmd + n, 8192 - n, L" --hook %S", addr);
    }
    fclose(f);
    return run_logged(cmd, g_root) == 0;
}

/* Compila cada build\generated\*.c a build\obj\*.o con Zig, en paralelo (uno por núcleo), y
 * enlaza build\game\diva_extend.exe con el runtime y los objetos del host del paquete. */
static int compile_game(void) {
    wchar_t zig[MAX_PATH], gen[MAX_PATH], obj[MAX_PATH], inc[MAX_PATH], pat[MAX_PATH], exe_dir[MAX_PATH];
    path_join(zig, MAX_PATH, g_root, ZIG_DIR L"\\zig.exe");
    path_join(gen, MAX_PATH, g_root, L"build\\generated");
    path_join(obj, MAX_PATH, g_root, L"build\\obj");
    path_join(inc, MAX_PATH, g_root, L"sdk\\include");
    path_join(exe_dir, MAX_PATH, g_root, L"build\\game");
    mkdirs(obj); mkdirs(exe_dir);
    /* la lista de archivos */
    static wchar_t names[1024][64];
    int total = 0;
    path_join(pat, MAX_PATH, gen, L"*.c");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) { logf_(L"ERROR: no hay C generado en build\\generated."); return 0; }
    do { if (total < 1024) wcsncpy(names[total++], fd.cFileName, 63); } while (FindNextFileW(h, &fd));
    FindClose(h);

    SYSTEM_INFO si; GetSystemInfo(&si);
    int jobs = (int)si.dwNumberOfProcessors;
    if (jobs < 1) jobs = 1;
    if (jobs > 16) jobs = 16;
    HANDLE run[16]; int run_idx[16], nrun = 0, next = 0, done = 0, failed = -1, last_pct = -1;
    while ((next < total || nrun) && failed < 0) {
        while (nrun < jobs && next < total) {
            const int i = next++;
            wchar_t src[MAX_PATH], o[MAX_PATH], cmd[4 * MAX_PATH];
            path_join(src, MAX_PATH, gen, names[i]);
            path_join(o, MAX_PATH, obj, names[i]);
            wcscpy(o + wcslen(o) - 1, L"o");   /* .c -> .o */
            WIN32_FILE_ATTRIBUTE_DATA as, ao;   /* ya compilado y más nuevo que su .c: se salta */
            if (GetFileAttributesExW(o, GetFileExInfoStandard, &ao) && GetFileAttributesExW(src, GetFileExInfoStandard, &as) &&
                CompareFileTime(&ao.ftLastWriteTime, &as.ftLastWriteTime) > 0) { done++; continue; }
            _snwprintf(cmd, 4 * MAX_PATH,
                       L"\"%s\" cc -O2 -w -std=gnu11 -fno-sanitize=undefined -fwrapv -fno-strict-aliasing -DNDEBUG "
                       L"-DPSPRECOMP_REAL_THREADS=1 -DPSPRECOMP_FAST_MEMORY -I\"%s\" -I\"%s\" -c \"%s\" -o \"%s\"",
                       zig, gen, inc, src, o);
            STARTUPINFOW st = { sizeof st };
            PROCESS_INFORMATION pi;
            if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, NULL, g_root, &st, &pi)) {
                logf_(L"ERROR: no se pudo ejecutar Zig."); failed = i; break;
            }
            CloseHandle(pi.hThread);
            run[nrun] = pi.hProcess; run_idx[nrun] = i; nrun++;
        }
        if (!nrun) break;
        const DWORD w = WaitForMultipleObjects((DWORD)nrun, run, FALSE, INFINITE);
        const int k = (int)(w - WAIT_OBJECT_0);
        if (k < 0 || k >= nrun) { failed = 0; break; }
        DWORD code = 1;
        GetExitCodeProcess(run[k], &code);
        CloseHandle(run[k]);
        if (code) failed = run_idx[k];
        run[k] = run[nrun - 1]; run_idx[k] = run_idx[nrun - 1]; nrun--;
        done++;
        const int pct = done * 100 / total;
        if (pct / 10 != last_pct / 10) { last_pct = pct; logf_(L"  compilando... %d%% (%d de %d)", pct, done, total); }
    }
    for (int k = 0; k < nrun; k++) { WaitForSingleObject(run[k], INFINITE); CloseHandle(run[k]); }
    if (failed >= 0) {
        logf_(L"ERROR: falló la compilación de %s.", names[failed]);
        return 0;
    }

    /* enlace: la lista va en un archivo de respuesta (con / : clang trata \ como escape ahí) */
    wchar_t rsp[MAX_PATH], exe[MAX_PATH], cmd[4 * MAX_PATH];
    path_join(rsp, MAX_PATH, g_root, L"build\\link.rsp");
    path_join(exe, MAX_PATH, exe_dir, L"diva_extend.exe");
    FILE *r = _wfopen(rsp, L"w");
    if (!r) return 0;
    char u8[1024];
    #define RSP_PATH(w) do { WideCharToMultiByte(CP_UTF8, 0, (w), -1, u8, sizeof u8, NULL, NULL); \
        for (char *c = u8; *c; c++) if (*c == '\\') *c = '/'; fprintf(r, "\"%s\"\n", u8); } while (0)
    for (int i = 0; i < total; i++) { wchar_t o[MAX_PATH]; path_join(o, MAX_PATH, obj, names[i]); wcscpy(o + wcslen(o) - 1, L"o"); RSP_PATH(o); }
    wchar_t host[MAX_PATH];
    path_join(pat, MAX_PATH, g_root, L"sdk\\host\\*.obj");
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do { path_join(host, MAX_PATH, g_root, L"sdk\\host"); path_join(host, MAX_PATH, host, fd.cFileName); RSP_PATH(host); } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    path_join(host, MAX_PATH, g_root, L"sdk\\host\\icono.res");   /* el ícono del juego */
    if (file_exists(host)) RSP_PATH(host);
    path_join(host, MAX_PATH, g_root, L"sdk\\lib\\libpsprecomp.a"); RSP_PATH(host);
    #undef RSP_PATH
    fputs("-lwinmm -lgdi32 -luser32 -ldbghelp -lxinput9_1_0 -lws2_32 -liphlpapi -lopengl32 -lkernel32 -lwinspool "
          "-lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32\n", r);
    fclose(r);
    logf_(L"  enlazando...");
    _snwprintf(cmd, 4 * MAX_PATH, L"\"%s\" cc -O2 -Wl,--stack,67108864 @\"%s\" -o \"%s\"", zig, rsp, exe);
    return run_logged(cmd, g_root) == 0 && file_exists(exe);
}

/* ---- preparar el juego (hilo de trabajo) -------------------------------- */

static int build_builtin_langs(int only_stale);

static DWORD WINAPI prepare_thread(LPVOID arg) {
    (void)arg;
    wchar_t jp[MAX_PATH], sysdir[MAX_PATH], eboot[MAX_PATH], dec[MAX_PATH], rel[MAX_PATH], tool[MAX_PATH], cmd[2048];
    int ok = 0;
    path_join(jp, MAX_PATH, g_root, L"game\\jp");
    path_join(sysdir, MAX_PATH, jp, L"PSP_GAME\\SYSDIR");
    path_join(eboot, MAX_PATH, sysdir, L"EBOOT.BIN");
    path_join(dec, MAX_PATH, sysdir, L"NPJH50465_EBOOT.BIN");
    path_join(rel, MAX_PATH, sysdir, L"NPJH50465_EBOOT.reloc.elf");
    const int first_time = !file_exists(rel);

    logf_(L"[1/6] Verificando la ISO (SHA1)...");
    char hex[41] = { 0 };
    if (!sha1_file(g_iso_path, hex)) { logf_(L"ERROR: no se pudo leer la ISO."); goto done; }
    if (strcmp(hex, EXPECTED_SHA1)) {
        wchar_t wh[41]; MultiByteToWideChar(CP_ACP, 0, hex, -1, wh, 41);
        logf_(L"ERROR: esta ISO no es NPJH50465 v1.01 (SHA1 %s). El port solo admite esa versión.", wh);
        goto done;
    }
    logf_(L"  ISO correcta (NPJH50465 v1.01).");

    logf_(L"[2/6] Extrayendo la ISO en game\\jp...");
    if (!extract_iso(g_iso_path, jp)) { logf_(L"ERROR: falló la extracción."); goto done; }

    logf_(L"[3/6] Descifrando el EBOOT...");
    const int pkg = package_mode();
    path_join(tool, MAX_PATH, g_root, L"build\\prxdec\\prxdec.exe");
    if (!pkg && file_exists(tool)) {   /* prxdec compilado a mano (solo en el equipo de desarrollo) */
        _snwprintf(cmd, 2048, L"\"%s\" \"%s\" \"%s\"", tool, eboot, dec);
    } else {   /* pspdecrypt oficial (GitHub de John-K), descargado y verificado */
        wchar_t dir[MAX_PATH];
        path_join(dir, MAX_PATH, g_root, L"tools\\pspdecrypt");
        path_join(tool, MAX_PATH, dir, L"pspdecrypt.exe");
        if (!file_exists(tool) && !fetch_tool(PSPDECRYPT_URL, PSPDECRYPT_SHA256, dir, L"pspdecrypt-1.0-windows.zip")) goto done;
        _snwprintf(cmd, 2048, L"\"%s\" \"%s\" -o \"%s\"", tool, eboot, dec);
    }
    if (run_logged(cmd, g_root) != 0 || !file_exists(dec)) { logf_(L"ERROR: no se pudo descifrar el EBOOT."); goto done; }

    logf_(L"[4/6] Reubicando el EBOOT en 0x08804000...");
    if (!relocate_prx(dec, rel)) { logf_(L"ERROR: falló la reubicación."); goto done; }

    logf_(L"[5/6] Generando el C del juego...");
    if (pkg) { if (!emit_c(rel)) { logf_(L"ERROR: falló la generación de C."); goto done; } }
    else {
        _snwprintf(cmd, 2048, L"powershell -NoProfile -ExecutionPolicy Bypass -File \"%s\\scripts\\regen.ps1\"", g_root);
        if (run_logged(cmd, g_root) != 0) { logf_(L"ERROR: falló la generación de C."); goto done; }
    }

    logf_(L"[6/6] Compilando el port (varios minutos la primera vez)...");
    if (pkg) {
        wchar_t zdir[MAX_PATH], zexe[MAX_PATH];
        path_join(zdir, MAX_PATH, g_root, L"tools\\zig");
        path_join(zexe, MAX_PATH, g_root, ZIG_DIR L"\\zig.exe");
        if (!file_exists(zexe)) {
            logf_(L"  primera vez: el compilador Zig (100 MB) se descarga de ziglang.org.");
            if (!fetch_tool(ZIG_URL, ZIG_SHA256, zdir, L"zig-x86_64-windows-0.17.1.zip")) goto done;
            wchar_t zzip[MAX_PATH]; path_join(zzip, MAX_PATH, zdir, L"zig-x86_64-windows-0.17.1.zip"); DeleteFileW(zzip);
        }
        if (!compile_game()) goto done;
    } else {
        _snwprintf(cmd, 2048, L"powershell -NoProfile -ExecutionPolicy Bypass -File \"%s\\scripts\\build.ps1\"", g_root);
        if (run_logged(cmd, g_root) != 0) { logf_(L"ERROR: falló la compilación."); goto done; }
    }

    logf_(L"Idiomas incluidos (español e inglés)...");
    build_builtin_langs(0);
    if (first_time && !g_settings.lang[0]) {   /* la primera vez, el idioma de Windows (el japonés sigue en «Idioma») */
        const LANGID ui = PRIMARYLANGID(GetUserDefaultUILanguage());
        if (ui != LANG_JAPANESE) strcpy(g_settings.lang, ui == LANG_SPANISH ? "es-MX" : "en");
    }
    logf_(L"Listo: el juego está preparado. Pulsa «Jugar».");
    ok = 1;
done:
    PostMessageW(g_wnd, WM_APP_DONE, ok, 0);
    return 0;
}


/* ---- idiomas: traducciones instaladas desde un parche .xdelta -------------------- */

/* La ISO elegida se recuerda (game\data\launcher\iso.txt, UTF-16): instalar una traducción la necesita. */
static void iso_path_file(wchar_t *out) { path_join(out, MAX_PATH, g_root, L"game\\data\\launcher\\iso.txt"); }
static void remember_iso(void) {
    wchar_t p[MAX_PATH], d[MAX_PATH];
    path_join(d, MAX_PATH, g_root, L"game\\data\\launcher"); mkdirs(d);
    iso_path_file(p);
    FILE *f = _wfopen(p, L"wb");
    if (f) { fwrite(g_iso_path, sizeof(wchar_t), wcslen(g_iso_path), f); fclose(f); }
}
static void recall_iso(void) {
    wchar_t p[MAX_PATH];
    iso_path_file(p);
    FILE *f = _wfopen(p, L"rb");
    if (!f) return;
    const size_t n = fread(g_iso_path, sizeof(wchar_t), MAX_PATH - 1, f);
    fclose(f);
    g_iso_path[n] = 0;
    if (!file_exists(g_iso_path)) g_iso_path[0] = 0;
}

/* Idiomas instalados: game\lang\<id>\ con lang.ini ("nombre = ..."), eboot.reloc.elf y disc\. */
#define MAX_LANGS 8
static char g_lang_id[MAX_LANGS][32];
static wchar_t g_lang_name[MAX_LANGS][64];
static int g_nlangs;

static void scan_langs(void) {
    g_nlangs = 0;
    wchar_t pat[MAX_PATH];
    path_join(pat, MAX_PATH, g_root, L"game\\lang\\*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.' || !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || g_nlangs == MAX_LANGS) continue;
        wchar_t dir[MAX_PATH], ini[MAX_PATH], elf[MAX_PATH];
        path_join(dir, MAX_PATH, g_root, L"game\\lang");
        path_join(dir, MAX_PATH, dir, fd.cFileName);
        path_join(ini, MAX_PATH, dir, L"lang.ini");
        path_join(elf, MAX_PATH, dir, L"eboot.reloc.elf");
        if (!file_exists(elf) || WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, g_lang_id[g_nlangs], 32, NULL, NULL) <= 0) continue;
        wcsncpy(g_lang_name[g_nlangs], fd.cFileName, 63);
        FILE *f = _wfopen(ini, L"rb");
        if (f) {
            char line[256];
            while (fgets(line, sizeof line, f))
                if (!strncmp(line, "nombre = ", 9)) {
                    line[strcspn(line, "\r\n")] = 0;
                    MultiByteToWideChar(CP_UTF8, 0, line + 9, -1, g_lang_name[g_nlangs], 64);
                }
            fclose(f);
        }
        g_nlangs++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* Posición del idioma elegido en la lista (0 = japonés original). */
static int lang_index(void) {
    for (int i = 0; i < g_nlangs; i++) if (!strcmp(g_lang_id[i], g_settings.lang)) return i + 1;
    return 0;
}

/* Si dos archivos tienen los mismos bytes. */
static int same_bytes(const wchar_t *a, const wchar_t *b) {
    HANDLE fa = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    HANDLE fb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    int same = fa != INVALID_HANDLE_VALUE && fb != INVALID_HANDLE_VALUE;
    LARGE_INTEGER sa, sb;
    if (same) same = GetFileSizeEx(fa, &sa) && GetFileSizeEx(fb, &sb) && sa.QuadPart == sb.QuadPart;
    static uint8_t ba[1 << 20], bb[1 << 20];
    while (same) {
        DWORD ga = 0, gb = 0;
        if (!ReadFile(fa, ba, sizeof ba, &ga, NULL) || !ReadFile(fb, bb, sizeof bb, &gb, NULL) || ga != gb) { same = 0; break; }
        if (!ga) break;
        same = !memcmp(ba, bb, ga);
    }
    if (fa != INVALID_HANDLE_VALUE) CloseHandle(fa);
    if (fb != INVALID_HANDLE_VALUE) CloseHandle(fb);
    return same;
}

/* Disco del idioma: cada archivo de game\jp como enlace duro, salvo los que trae la traducción,
 * que ya están copiados en disc\. Así no se duplican los 1,7 GB. */
static void link_tree(const wchar_t *from, const wchar_t *to) {
    wchar_t pat[MAX_PATH];
    path_join(pat, MAX_PATH, from, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    mkdirs(to);
    do {
        if (fd.cFileName[0] == L'.') continue;
        wchar_t a[MAX_PATH], b[MAX_PATH];
        path_join(a, MAX_PATH, from, fd.cFileName);
        path_join(b, MAX_PATH, to, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) link_tree(a, b);
        else if (!file_exists(b) && !CreateHardLinkW(b, a, NULL)) CopyFileW(a, b, TRUE);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* ---- verificar un parche xdelta (VCDIFF, RFC 3284) ----------------------------------
 * Cada ventana del parche trae la suma adler32 de lo que debe producir. Aplicado con -n sobre una
 * ISO que no es exactamente la del autor, lo que sale de una ventana que no cuadra puede tener
 * bytes mal (con la española 3.01 y una ISO de PSN: la zona del sistema, EBOOT incluido; los datos
 * del juego cuadran todos). Esos tramos se apuntan para no instalar lo que caiga en ellos. */
#define MAX_BAD 256
static uint64_t g_bad_from[MAX_BAD], g_bad_to[MAX_BAD];
static int g_nbad;

static int vc_varint(FILE *f, uint64_t *v) {
    *v = 0;
    for (int i = 0; i < 10; i++) {
        const int c = fgetc(f);
        if (c < 0) return -1;
        *v = *v << 7 | (uint64_t)(c & 0x7F);
        if (!(c & 0x80)) return 0;
    }
    return -1;
}

/* Devuelve cuántas ventanas no cuadran, o -1 si no pudo leer el parche o el resultado. */
static int xdelta_verify(const wchar_t *patch, const wchar_t *out) {
    FILE *p = _wfopen(patch, L"rb"), *o = _wfopen(out, L"rb");
    static uint8_t buf[1 << 20];
    uint8_t h[5];
    uint64_t n, at = 0;
    int bad = -1;
    g_nbad = 0;
    if (!p || !o || fread(h, 1, 5, p) != 5 || h[0] != 0xD6 || h[1] != 0xC3 || h[2] != 0xC4) goto end;
    if (h[4] & 1) fgetc(p);                                                          /* compresor secundario */
    if ((h[4] & 2) && (vc_varint(p, &n) || _fseeki64(p, (long long)n, SEEK_CUR))) goto end;   /* tabla de códigos */
    if ((h[4] & 4) && (vc_varint(p, &n) || _fseeki64(p, (long long)n, SEEK_CUR))) goto end;   /* cabecera de la aplicación */
    bad = 0;
    for (;;) {
        const int wi = fgetc(p);
        if (wi < 0) break;
        uint64_t seg, pos, dlen, tlen, dsz, isz, asz;
        if ((wi & 3) && (vc_varint(p, &seg) || vc_varint(p, &pos))) { bad = -1; break; }
        if (vc_varint(p, &dlen)) { bad = -1; break; }
        const long long start = _ftelli64(p);
        if (vc_varint(p, &tlen) || fgetc(p) < 0 || vc_varint(p, &dsz) || vc_varint(p, &isz) || vc_varint(p, &asz)) { bad = -1; break; }
        uint8_t a[4];
        const int has = (wi & 4) != 0;   /* VCD_ADLER32, extensión de xdelta3 */
        if (has && fread(a, 1, 4, p) != 4) { bad = -1; break; }
        _fseeki64(p, start + (long long)dlen, SEEK_SET);
        if (has) {
            uint32_t s1 = 1, s2 = 0;
            uint64_t left = tlen;
            _fseeki64(o, (long long)at, SEEK_SET);
            while (left) {
                size_t k = fread(buf, 1, left < sizeof buf ? (size_t)left : sizeof buf, o);
                if (!k) break;
                left -= k;
                for (const uint8_t *q = buf; k;) {   /* adler32 en tramos de 5552 (el de zlib) */
                    size_t c = k < 5552 ? k : 5552;
                    k -= c;
                    while (c--) { s1 += *q++; s2 += s1; }
                    s1 %= 65521; s2 %= 65521;
                }
            }
            const uint32_t want = (uint32_t)a[0] << 24 | (uint32_t)a[1] << 16 | (uint32_t)a[2] << 8 | a[3];
            if (left || (s2 << 16 | s1) != want) {
                bad++;
                if (g_nbad < MAX_BAD) { g_bad_from[g_nbad] = at; g_bad_to[g_nbad] = at + tlen; g_nbad++; }
            }
        }
        at += tlen;
    }
end:
    if (p) fclose(p);
    if (o) fclose(o);
    return bad;
}

static int in_bad_range(uint64_t from, uint64_t size) {
    for (int i = 0; i < g_nbad; i++) if (from < g_bad_to[i] && from + size > g_bad_from[i]) return 1;
    return 0;
}

/* Archivos de la ISO traducida que no son iguales a los de game\jp: se copian a disc\. */
static wchar_t g_lang_disc[MAX_PATH], g_lang_jp[MAX_PATH];
static int g_lang_changed, g_lang_doubtful, g_eboot_doubtful, g_lang_ok;
static int iso_walk_changed(uint32_t lba, uint32_t size, const wchar_t *rel, int depth) {
    if (depth > 8) return 1;
    uint8_t *d = (uint8_t *)malloc(size);
    if (!d || !iso_read(lba, size, d)) { free(d); return 0; }
    for (uint32_t pos = 0; pos + 34 <= size;) {
        const uint8_t len = d[pos];
        if (!len) { pos = (pos / 2048 + 1) * 2048; continue; }
        const uint32_t elba = *(uint32_t *)(d + pos + 2), esize = *(uint32_t *)(d + pos + 10);
        const uint8_t flags = d[pos + 25], nlen = d[pos + 32];
        const char *name = (const char *)(d + pos + 33);
        if (!(nlen == 1 && (name[0] == 0 || name[0] == 1)) && pos + 33 + nlen <= size) {
            wchar_t wname[256], child[MAX_PATH], jp[MAX_PATH], out[MAX_PATH];
            int k = 0;
            for (int i = 0; i < nlen && name[i] != ';' && k < 255; i++) wname[k++] = (wchar_t)(unsigned char)name[i];
            wname[k] = 0;
            if (rel[0]) path_join(child, MAX_PATH, rel, wname); else wcscpy(child, wname);
            if (flags & 2) {
                /* la actualización de firmware de la PSP no la usa el port (y pesa 100 MB) */
                if (!_wcsicmp(child, L"PSP_GAME\\SYSDIR\\UPDATE")) { pos += len; continue; }
                if (!iso_walk_changed(elba, esize, child, depth + 1)) { free(d); return 0; }
            }
            else {
                path_join(out, MAX_PATH, g_lang_disc, child);
                path_join(jp, MAX_PATH, g_lang_jp, child);
                wchar_t dir[MAX_PATH]; wcscpy(dir, out); *wcsrchr(dir, L'\\') = 0; mkdirs(dir);
                if (!iso_copy(elba, esize, out)) { free(d); return 0; }
                if (file_exists(jp) && same_bytes(out, jp)) DeleteFileW(out);
                else if (in_bad_range((uint64_t)elba * 2048, esize)) {
                    /* el parche no cuadra en este tramo: mejor el original que uno dañado */
                    DeleteFileW(out);
                    g_lang_doubtful++;
                    if (!_wcsicmp(child, L"PSP_GAME\\SYSDIR\\EBOOT.BIN")) g_eboot_doubtful = 1;
                    logf_(L"  dudoso (se deja el original): %s", child);
                }
                else { logf_(L"  cambia: %s", child); g_lang_changed++; }
            }
        }
        pos += len;
    }
    free(d);
    return 1;
}

static wchar_t g_patch_path[MAX_PATH];

static DWORD WINAPI lang_thread(LPVOID arg) {
    (void)arg;
    int ok = 0;
    /* id y nombre: los del archivo del parche */
    const wchar_t *base = wcsrchr(g_patch_path, L'\\');
    base = base ? base + 1 : g_patch_path;
    wchar_t name[64], id[32];
    wcsncpy(name, base, 63); name[63] = 0;
    wchar_t *dot = wcsrchr(name, L'.'); if (dot) *dot = 0;
    int k = 0;
    for (const wchar_t *c = name; *c && k < 31; c++)
        id[k++] = (*c >= L'a' && *c <= L'z') || (*c >= L'A' && *c <= L'Z') || (*c >= L'0' && *c <= L'9') || *c == L'.' || *c == L'-' ? *c : L'_';
    id[k] = 0;
    wchar_t langs[MAX_PATH], dir[MAX_PATH], tmp[MAX_PATH], tool[MAX_PATH], cmd[4 * MAX_PATH], ini[MAX_PATH], eboot[MAX_PATH], elf[MAX_PATH];
    path_join(langs, MAX_PATH, g_root, L"game\\lang");
    path_join(dir, MAX_PATH, langs, id);
    path_join(tmp, MAX_PATH, langs, L".tmp.iso");
    path_join(g_lang_disc, MAX_PATH, dir, L"disc");
    path_join(g_lang_jp, MAX_PATH, g_root, L"game\\jp");
    path_join(tool, MAX_PATH, g_root, L"tools\\xdelta3\\xdelta3-3.2.2-windows-x86_64\\xdelta3.exe");
    mkdirs(langs);

    const size_t bl = wcslen(base);
    const int from_iso = bl > 4 && !_wcsicmp(base + bl - 4, L".iso");
    g_nbad = 0;
    if (from_iso) {   /* una ISO ya traducida: se usa tal cual */
        logf_(L"[1/4] Usando la ISO traducida %s...", base);
        wcsncpy(tmp, g_patch_path, MAX_PATH - 1);
        goto applied;
    }
    logf_(L"[1/4] Aplicando el parche %s a tu ISO japonesa...", base);
    if (!file_exists(tool)) { logf_(L"ERROR: falta xdelta3 en tools\\xdelta3."); goto done; }
    if (!g_iso_path[0]) { logf_(L"ERROR: elige primero tu ISO japonesa («Elegir ISO»)."); goto done; }
    /* -n: sin comprobar cada bloque. La ISO de cada quien puede diferir de la del autor del parche
     * en archivos que la traducción no toca (comprobado con la española 3.01); el resultado se
     * valida después, archivo por archivo. */
    _snwprintf(cmd, 4 * MAX_PATH, L"\"%s\" -d -n -f -s \"%s\" \"%s\" \"%s\"", tool, g_iso_path, g_patch_path, tmp);
    if (run_logged(cmd, g_root) != 0 || !file_exists(tmp)) { logf_(L"ERROR: xdelta3 no pudo aplicar el parche."); goto done; }
    {
        const int bad = xdelta_verify(g_patch_path, tmp);
        if (bad < 0) { logf_(L"ERROR: no se pudo verificar el resultado del parche."); goto done; }
        if (bad) logf_(L"  Aviso: %d bloques no cuadran: tu ISO no es exactamente la del autor del parche.", bad);
    }
applied:

    logf_(L"[2/4] Buscando qué archivos cambia la traducción...");
    g_lang_changed = g_lang_doubtful = g_eboot_doubtful = 0;
    g_isof = CreateFileW(tmp, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (g_isof == INVALID_HANDLE_VALUE) { logf_(L"ERROR: no se pudo leer la ISO parcheada."); goto done; }
    uint8_t pvd[2048];
    int walked = iso_read(16, 2048, pvd) && !memcmp(pvd + 1, "CD001", 5) &&
                 iso_walk_changed(*(uint32_t *)(pvd + 156 + 2), *(uint32_t *)(pvd + 156 + 10), L"", 0);
    CloseHandle(g_isof);
    if (!from_iso) DeleteFileW(tmp);
    if (!walked || !g_lang_changed) { logf_(L"ERROR: el resultado no es una ISO válida o no cambia nada."); goto done; }
    if (g_eboot_doubtful) {
        logf_(L"ERROR: el EBOOT de la traducción sale dañado con tu ISO (el parche se hizo sobre otra copia).");
        logf_(L"  Usa la ISO traducida completa (arrástrala aquí) o el parche hecho para tu versión.");
        goto done;
    }

    logf_(L"[3/4] Preparando su EBOOT...");
    path_join(eboot, MAX_PATH, g_lang_disc, L"PSP_GAME\\SYSDIR\\EBOOT.BIN");
    path_join(elf, MAX_PATH, dir, L"eboot.reloc.elf");
    if (!file_exists(eboot)) {
        /* La traducción no toca el EBOOT: sirve el japonés. */
        wchar_t jp_elf[MAX_PATH];
        path_join(jp_elf, MAX_PATH, g_root, L"game\\jp\\PSP_GAME\\SYSDIR\\NPJH50465_EBOOT.reloc.elf");
        if (!CopyFileW(jp_elf, elf, FALSE)) { logf_(L"ERROR: falta el EBOOT japonés reubicado."); goto done; }
    } else {
        uint8_t magic[4] = { 0 };
        FILE *f = _wfopen(eboot, L"rb");
        if (f) { fread(magic, 1, 4, f); fclose(f); }
        if (memcmp(magic, "\x7f" "ELF", 4)) { logf_(L"ERROR: el EBOOT de la traducción va cifrado; todavía no se admite."); goto done; }
        if (!relocate_prx(eboot, elf)) { logf_(L"ERROR: no se pudo reubicar el EBOOT de la traducción."); goto done; }
    }

    logf_(L"[4/4] Enlazando el resto del disco (sin copiar)...");
    link_tree(g_lang_jp, g_lang_disc);
    path_join(ini, MAX_PATH, dir, L"lang.ini");
    FILE *f = _wfopen(ini, L"wb");
    if (f) {
        char u8[256];
        WideCharToMultiByte(CP_UTF8, 0, name, -1, u8, sizeof u8, NULL, NULL);
        fprintf(f, "# Traducción instalada desde un parche del usuario. No se comparte ni se sube.\nnombre = %s\n", u8);
        fclose(f);
    }
    WideCharToMultiByte(CP_UTF8, 0, id, -1, g_settings.lang, sizeof g_settings.lang, NULL, NULL);
    logf_(L"Listo: %d archivos traducidos. Idioma elegido: %s.", g_lang_changed, name);
    ok = 1;
done:
    if (!from_iso) DeleteFileW(tmp);
    if (!ok) {   /* nada a medias: fuera lo que se hubiera copiado (cientos de MB) */
        wchar_t from[MAX_PATH + 2] = { 0 };
        wcsncpy(from, dir, MAX_PATH);
        SHFILEOPSTRUCTW op = { 0 };
        op.wFunc = FO_DELETE;
        op.pFrom = from;
        op.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        SHFileOperationW(&op);
    }
    g_lang_ok = ok;
    PostMessageW(g_wnd, WM_APP_DONE, ok ? 2 : 3, 0);
    return 0;
}

/* ---- idiomas propios: lang\<código>.txt aplicado a una copia del EBOOT japonés -------- */

/* Un archivo entero en memoria, terminado en cero (NULL si no se puede leer). */
static char *slurp(const wchar_t *path, size_t *size) {
    FILE *f = _wfopen(path, L"rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (b) { b[n] = 0; if (size) *size = (size_t)n; }
    return b;
}

static void lang_problem(void *ctx, int line, uint32_t addr, enum lang_problem p, uint32_t a, uint32_t b) {
    (void)ctx;
    switch (p) {
    case LANG_BAD_LINE:    logf_(L"  línea %d: no es «dirección = texto».", line); break;
    case LANG_BAD_ADDRESS: logf_(L"  línea %d: %08X no es el comienzo de una frase del EBOOT.", line, addr); break;
    case LANG_REPEATED:    logf_(L"  línea %d: %08X repetida.", line, addr); break;
    case LANG_BAD_CHAR:    logf_(L"  línea %d: la letra U+%04X no está en letras.txt ni en Shift-JIS.", line, a); break;
    case LANG_TOO_LONG:    logf_(L"  línea %d: %08X no cabe (%u bytes en un hueco de %u).", line, addr, a, b); break;
    }
}

/* Rasteriza un texto con GDI y la fuente del estilo (fonts\, cargada como privada): cobertura 0–255,
 * `*cw` × `*ch`, con la línea base en la fila `*base`. NULL si no se pudo.
 * shortcut: GDI solo existe en Windows; en Android hará falta otro rasterizador (stb_truetype o FreeType). */
static uint8_t *gdi_text(const lang_image_style *s, const char *utf8, int *cw, int *ch, int *base) {
    static wchar_t loaded[4][64];
    int known = 0;
    wchar_t font_file[64], path[MAX_PATH], text[256];
    MultiByteToWideChar(CP_UTF8, 0, s->font, -1, font_file, 64);
    for (int i = 0; i < 4; i++) known |= !wcscmp(loaded[i], font_file);
    if (!known) {
        path_join(path, MAX_PATH, g_root, L"fonts");
        path_join(path, MAX_PATH, path, font_file);
        if (!AddFontResourceExW(path, FR_PRIVATE, 0)) { logf_(L"ERROR: no se pudo cargar %s.", path); return NULL; }
        for (int i = 0; i < 4; i++) if (!loaded[i][0]) { wcscpy(loaded[i], font_file); break; }
    }
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, text, 256) - 1;
    wchar_t face[64], got[64] = L"";
    MultiByteToWideChar(CP_UTF8, 0, s->face, -1, face, 64);
    if (len <= 0) return NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HFONT f = CreateFontW(-s->px, 0, 0, 0, s->weight, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS,
                          s->sharp ? NONANTIALIASED_QUALITY : ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
    HGDIOBJ old_f = SelectObject(dc, f);
    GetTextFaceW(dc, 64, got);
    if (wcscmp(got, face)) {   /* GDI pone otra fuente sin avisar si el nombre no cuadra */
        logf_(L"ERROR: la fuente «%s» no está (GDI eligió «%s»).", face, got);
        SelectObject(dc, old_f); DeleteObject(f); DeleteDC(dc);
        return NULL;
    }
    TEXTMETRICW tm;
    SIZE sz;
    GetTextMetricsW(dc, &tm);
    GetTextExtentPoint32W(dc, text, len, &sz);
    const int W = sz.cx + 4, H = tm.tmHeight + 2;
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB } };
    uint32_t *bits = NULL;
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    uint8_t *cov = bm ? malloc((size_t)W * H) : NULL;
    if (cov) {
        HGDIOBJ old_b = SelectObject(dc, bm);
        memset(bits, 0, (size_t)W * H * 4);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        TextOutW(dc, 1, 1, text, len);
        GdiFlush();
        for (int i = 0; i < W * H; i++) cov[i] = (uint8_t)(bits[i] >> 8);   /* el verde: gris sin ClearType */
        SelectObject(dc, old_b);
        *cw = W; *ch = H; *base = 1 + tm.tmAscent;
    }
    if (bm) DeleteObject(bm);
    SelectObject(dc, old_f);
    DeleteObject(f);
    DeleteDC(dc);
    return cov;
}

static void image_bad_line(void *ctx, int line) { logf_(L"  %s_imagenes.txt, línea %d: no es «archivo | x,y,ancho,alto | x,base | estilo | texto».", (const wchar_t *)ctx, line); }

/* Una imagen del CPK con sus textos redibujados: PNG RGBA nuevo, o NULL. */
static uint8_t *build_image(FILE *f, const cpk *c, const lang_image_item *items, int n, size_t *out_n, int (*texts)[3]) {
    cpk_entry e;
    uint8_t *orig = cpk_find(c, items[0].file, &e) && e.size == e.extract ? cpk_read(f, &e) : NULL, *png = NULL;
    int w = 0, h = 0;
    uint8_t *rgba = orig ? png_read_rgba(orig, e.size, &w, &h) : NULL;
    free(orig);
    if (!rgba) { logf_(L"  línea %d: no se pudo leer %hs del CPK.", items[0].line, items[0].file); return NULL; }
    for (int i = 0; i < n; i++) {
        const lang_image_style *s = lang_image_style_find(items[i].style);
        int cw, ch, base;
        lang_image_erase(rgba, w, h, items[i].ex, items[i].ey, items[i].ew, items[i].eh);
        uint8_t *raw = gdi_text(s, items[i].text, &cw, &ch, &base);
        if (!raw) continue;
        /* recortado a su tinta, que empieza en x, y estrechado si no cabe hasta el borde de lo borrado
         * (menos el borde del estilo) */
        int fw;
        uint8_t *cov = lang_image_fit(raw, cw, ch, items[i].ex + items[i].ew - items[i].x - s->edge_w, &fw);
        free(raw);
        if (!cov) continue;
        lang_image_draw(rgba, w, h, cov, fw, ch, items[i].x, items[i].base - base, base, s);
        free(cov);
        texts[i][0] = items[i].x; texts[i][1] = items[i].base - 1; texts[i][2] = items[i].x + fw + s->edge_w;   /* para el índice de la hoja */
    }
    *out_n = png_write_rgba(rgba, w, h, &png);
    free(rgba);
    return png;
}

/* Diva2ExData.cpk del idioma: una copia del japonés con la fuente (font01.png y font12dot_01.png)
 * redibujada con las letras de letras.txt y las imágenes de lang\<código>_imagenes.txt con su texto,
 * añadidas al final y apuntadas desde el TOC. Si `out` era un enlace duro al japonés, se borra el
 * enlace, nunca el original. */
static int build_lang_cpk(const wchar_t *jp_cpk, const wchar_t *out, const lang_letters *letters, const wchar_t *code) {
    static const struct { const char *name; int cw, ch; } FONTS[] = { { "font01.png", 8, 16 }, { "font12dot_01.png", 6, 12 } };
    enum { NF = sizeof FONTS / sizeof FONTS[0], MAX_ITEMS = 512, MAX_FILES = 128 };
    static lang_image_item items[MAX_ITEMS];
    const char *name[NF + MAX_FILES];
    uint8_t *png[NF + MAX_FILES] = { 0 };
    size_t png_n[NF + MAX_FILES] = { 0 };
    int nrep = 0, ok = 0, nitems = 0;
    wchar_t desc[MAX_PATH];
    path_join(desc, MAX_PATH, g_root, L"lang");
    path_join(desc, MAX_PATH, desc, code);
    wcsncat(desc, L"_imagenes.txt", MAX_PATH - wcslen(desc) - 1);
    char *desc_text = slurp(desc, NULL);
    if (desc_text) nitems = lang_images_parse(desc_text, items, MAX_ITEMS, image_bad_line, (void *)code);
    free(desc_text);

    FILE *f = _wfopen(jp_cpk, L"rb");
    cpk c = { 0 };
    if (!f || !cpk_open(f, &c)) { logf_(L"ERROR: no se pudo leer %s.", jp_cpk); goto done; }
    for (int i = 0; i < NF; i++) {
        cpk_entry e;
        png_indexed p;
        uint8_t *orig = cpk_find(&c, FONTS[i].name, &e) && e.size == e.extract ? cpk_read(f, &e) : NULL;
        if (!orig || !png_read(orig, e.size, &p)) { free(orig); logf_(L"ERROR: no se pudo leer %hs del CPK.", FONTS[i].name); goto done; }
        const int n = lang_font_compose(p.px, p.w, p.h, FONTS[i].cw, FONTS[i].ch, p.alpha, p.gray, letters);
        if (n < 0) logf_(L"ERROR: no sé dibujar la letra U+%04X de letras.txt.", letters->cp[-n - 1]);
        if (n > 0) png_n[nrep] = png_rewrite(orig, e.size, &p, &png[nrep]);
        name[nrep++] = FONTS[i].name;
        png_free(&p);
        free(orig);
        if (n <= 0 || !png_n[nrep - 1]) goto done;
    }
    /* las imágenes, cada archivo una vez con todos sus textos (las líneas de un archivo, juntas) */
    static char log_name[MAX_FILES][72];
    for (int i = 0; i < nitems && nrep + 1 < NF + MAX_FILES;) {
        int j = i + 1;
        while (j < nitems && !strcmp(items[j].file, items[i].file)) j++;
        static int texts[MAX_ITEMS][3];
        memset(texts, 0, sizeof texts);
        png[nrep] = build_image(f, &c, items + i, j - i, &png_n[nrep], texts);
        if (png[nrep]) {
            name[nrep++] = items[i].file;
            /* su índice (<imagen>_log.txt o <imagen>.txt), con las piezas ensanchadas para el texto nuevo */
            char *lg = log_name[nrep - NF - 1];
            cpk_entry e;
            for (int k = 0; k < 2; k++) {
                snprintf(lg, 72, "%.*s%s", (int)strlen(items[i].file) - 4, items[i].file, k ? ".txt" : "_log.txt");
                if (cpk_find(&c, lg, &e)) break;
                lg[0] = 0;
            }
            uint8_t *t = lg[0] && e.size == e.extract ? cpk_read(f, &e) : NULL;
            if (t) png[nrep] = (uint8_t *)lang_layout_widen((const char *)t, e.size, (const int (*)[3])texts, j - i, &png_n[nrep]);
            free(t);
            if (png[nrep]) name[nrep++] = lg;
        }
        i = j;
    }
    if (nitems) logf_(L"  imágenes: %d archivos con texto redibujado.", nrep - NF);
    cpk_close(&c);
    fclose(f);
    f = NULL;

    DeleteFileW(out);
    if (!CopyFileW(jp_cpk, out, FALSE)) { logf_(L"ERROR: no se pudo copiar %s.", jp_cpk); goto done; }
    f = _wfopen(out, L"r+b");
    if (!f || !cpk_open(f, &c)) goto done;
    for (int i = 0; i < nrep; i++)
        if (!cpk_replace(f, &c, name[i], png[i], (uint32_t)png_n[i])) { logf_(L"ERROR: no se pudo escribir %hs.", name[i]); goto done; }
    ok = cpk_write_toc(f, &c);
done:
    cpk_close(&c);
    if (f) fclose(f);
    for (int i = 0; i < nrep; i++) free(png[i]);
    if (!ok) DeleteFileW(out);   /* link_tree volverá a enlazar el japonés */
    return ok;
}

/* Arma game\lang\<código>\ desde lang\<código>.txt: el EBOOT japonés con las frases traducidas,
 * el disco como enlaces duros y lang.ini. Devuelve 1 si salió bien. Las frases con problemas se
 * informan y se dejan en japonés. */
static int build_lang(const wchar_t *code) {
    wchar_t table_path[MAX_PATH], letters_path[MAX_PATH], jp_elf[MAX_PATH], dir[MAX_PATH], elf[MAX_PATH], disc[MAX_PATH], jp[MAX_PATH], ini[MAX_PATH];
    path_join(table_path, MAX_PATH, g_root, L"lang");
    path_join(letters_path, MAX_PATH, table_path, L"letras.txt");
    path_join(table_path, MAX_PATH, table_path, code);
    wcsncat(table_path, L".txt", MAX_PATH - wcslen(table_path) - 1);
    path_join(jp_elf, MAX_PATH, g_root, L"game\\jp\\PSP_GAME\\SYSDIR\\NPJH50465_EBOOT.reloc.elf");
    path_join(dir, MAX_PATH, g_root, L"game\\lang");
    path_join(dir, MAX_PATH, dir, code);
    path_join(elf, MAX_PATH, dir, L"eboot.reloc.elf");
    path_join(disc, MAX_PATH, dir, L"disc");
    path_join(jp, MAX_PATH, g_root, L"game\\jp");
    path_join(ini, MAX_PATH, dir, L"lang.ini");

    int ok = 0;
    size_t elf_size = 0;
    char *table = slurp(table_path, NULL), *letters_text = slurp(letters_path, NULL);
    uint8_t *img = (uint8_t *)slurp(jp_elf, &elf_size);
    lang_letters letters;
    if (!table || !letters_text) { logf_(L"ERROR: falta %s o lang\\letras.txt.", table_path); goto done; }
    if (!img) { logf_(L"ERROR: falta el EBOOT japonés reubicado: prepara el juego primero."); goto done; }
    if (lang_letters_parse(letters_text, &letters) < 0) { logf_(L"ERROR: lang\\letras.txt está mal escrito."); goto done; }

    /* el segmento cargable del ELF: ahí están las frases, en p_vaddr */
    uint32_t seg_off = 0, seg_size = 0, seg_addr = 0;
    if (elf_size >= 52 && !memcmp(img, "\x7f" "ELF", 4)) {
        const uint32_t phoff = *(uint32_t *)(img + 28);
        const uint16_t phnum = *(uint16_t *)(img + 44);
        for (int i = 0; i < phnum && phoff + (i + 1) * 32u <= elf_size; i++) {
            const uint32_t *ph = (const uint32_t *)(img + phoff + i * 32);
            if (ph[0] == 1) { seg_off = ph[1]; seg_addr = ph[2]; seg_size = ph[4]; break; }
        }
    }
    if (!seg_size || seg_off + (size_t)seg_size > elf_size) { logf_(L"ERROR: el EBOOT reubicado no es válido."); goto done; }

    char name_u8[128];
    const int n = lang_apply(table, &letters, img + seg_off, seg_size, seg_addr, name_u8, sizeof name_u8, lang_problem, NULL);
    mkdirs(dir);
    FILE *f = _wfopen(elf, L"wb");
    if (!f || fwrite(img, 1, elf_size, f) != elf_size) { if (f) fclose(f); logf_(L"ERROR: no se pudo escribir %s.", elf); goto done; }
    fclose(f);
    {   /* la fuente con las letras nuevas, en una copia de Diva2ExData.cpk */
        wchar_t jp_cpk[MAX_PATH], out_cpk[MAX_PATH], afs[MAX_PATH];
        path_join(jp_cpk, MAX_PATH, jp, L"PSP_GAME\\USRDIR\\media\\afs\\Diva2ExData.cpk");
        path_join(afs, MAX_PATH, disc, L"PSP_GAME\\USRDIR\\media\\afs");
        path_join(out_cpk, MAX_PATH, afs, L"Diva2ExData.cpk");
        mkdirs(afs);
        logf_(L"  fuente: %d letras nuevas en Diva2ExData.cpk...", letters.n);
        if (!build_lang_cpk(jp_cpk, out_cpk, &letters, code)) logf_(L"  Aviso: sin la fuente nueva, los acentos se verán como kana.");
    }
    link_tree(jp, disc);
    f = _wfopen(ini, L"wb");
    if (f) {
        fprintf(f, "# Generado por el launcher desde lang\\%ls.txt. Se rehace al cambiar la traducción.\nnombre = %s\n", code, name_u8[0] ? name_u8 : "?");
        fclose(f);
    }
    logf_(L"Idioma %s: %d frases traducidas.", code, n);
    ok = 1;
done:
    free(table); free(letters_text); free(img);
    return ok;
}

/* ---- arte del juego: buscar un archivo dentro de la ISO --------------------- */

/* Busca "PSP_GAME/PIC1.PNG" (por ejemplo) en la ISO y lo copia a dst. */
static int iso_lookup_dir(uint32_t lba, uint32_t size, const char *path, uint32_t *out_lba, uint32_t *out_size) {
    const char *slash = strchr(path, '/');
    const size_t want = slash ? (size_t)(slash - path) : strlen(path);
    uint8_t *d = (uint8_t *)malloc(size);
    if (!d || !iso_read(lba, size, d)) { free(d); return 0; }
    int found = 0;
    for (uint32_t pos = 0; pos < size && !found;) {
        uint8_t len = d[pos];
        if (!len) { pos = (pos / 2048 + 1) * 2048; continue; }
        uint32_t elba = *(uint32_t *)(d + pos + 2), esize = *(uint32_t *)(d + pos + 10);
        uint8_t flags = d[pos + 25], nlen = d[pos + 32];
        const char *name = (const char *)(d + pos + 33);
        size_t n = 0; while (n < nlen && name[n] != ';') n++;
        if (n == want && !_strnicmp(name, path, want)) {
            if (slash && (flags & 2)) found = iso_lookup_dir(elba, esize, slash + 1, out_lba, out_size);
            else if (!slash && !(flags & 2)) { *out_lba = elba; *out_size = esize; found = 1; }
        }
        pos += len;
    }
    free(d);
    return found;
}

static int iso_extract_file(const wchar_t *iso, const char *path, const wchar_t *dst) {
    g_isof = CreateFileW(iso, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (g_isof == INVALID_HANDLE_VALUE) return 0;
    uint8_t pvd[2048];
    uint32_t lba, size;
    int ok = iso_read(16, 2048, pvd) && !memcmp(pvd + 1, "CD001", 5) &&
             iso_lookup_dir(*(uint32_t *)(pvd + 156 + 2), *(uint32_t *)(pvd + 156 + 10), path, &lba, &size) &&
             iso_copy(lba, size, dst);
    CloseHandle(g_isof);
    return ok;
}

/* ---- opciones -------------------------------------------------------------- */

/* El lector y el escritor de settings.ini son los del juego (src/host/settings.c):
 * así una opción nueva no puede perderse al guardar desde el launcher. */
static char g_data_dir_a[MAX_PATH * 2];

static void load_options(void) {
    wchar_t d[MAX_PATH]; path_join(d, MAX_PATH, g_root, L"game\\data");
    mkdirs(d);
    WideCharToMultiByte(CP_ACP, 0, d, -1, g_data_dir_a, sizeof g_data_dir_a, NULL, NULL);
    settings_load(g_data_dir_a);
    ui_lang_update();
}

/* Todo cambio de idioma pasa por aquí: la interfaz lo sigue. */
static void save_options(void) { settings_save(g_data_dir_a); ui_lang_update(); }

/* ---- jugar ----------------------------------------------------------------- */

static wchar_t g_status_text[256] = L"";
static void set_status(const wchar_t *s) { wcsncpy(g_status_text, s, 255); g_status_text[255] = 0; InvalidateRect(g_wnd, NULL, FALSE); }

/* ---- idiomas incluidos: lang\<código>.txt, armados en game\lang\<código>\ --------------- */

static uint64_t mtime(const wchar_t *p) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    return GetFileAttributesExW(p, GetFileExInfoStandard, &a) ? (uint64_t)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime : 0;
}

/* Si un idioma incluido no está armado, o algo de lo que sale es más nuevo: sus tablas, letras.txt, la
 * fuente o el propio launcher (que puede componer distinto tras una actualización). */
static int lang_stale(const wchar_t *code) {
    wchar_t p[MAX_PATH], lang[MAX_PATH];
    path_join(p, MAX_PATH, g_root, L"game\\lang");
    path_join(p, MAX_PATH, p, code);
    path_join(p, MAX_PATH, p, L"lang.ini");
    const uint64_t built = mtime(p);
    if (!built) return 1;
    path_join(lang, MAX_PATH, g_root, L"lang");
    const wchar_t *const deps[] = { L".txt", L"_imagenes.txt" };
    for (int i = 0; i < 2; i++) {
        path_join(p, MAX_PATH, lang, code);
        wcsncat(p, deps[i], MAX_PATH - wcslen(p) - 1);
        if (mtime(p) > built) return 1;
    }
    path_join(p, MAX_PATH, lang, L"letras.txt");
    if (mtime(p) > built) return 1;
    path_join(p, MAX_PATH, g_root, L"fonts\\MPLUSRounded1c-Bold.ttf");
    if (mtime(p) > built) return 1;
    GetModuleFileNameW(NULL, p, MAX_PATH);
    return mtime(p) > built;
}

/* Arma los idiomas incluidos (todos, o solo los desactualizados). Devuelve cuántos armó. */
static int build_builtin_langs(int only_stale) {
    wchar_t pat[MAX_PATH];
    path_join(pat, MAX_PATH, g_root, L"lang\\*.txt");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    int n = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        wchar_t code[64];
        wcsncpy(code, fd.cFileName, 63); code[63] = 0;
        wchar_t *dot = wcsrchr(code, L'.');
        if (dot) *dot = 0;
        if (!_wcsicmp(code, L"letras") || wcschr(code, L'_')) continue;   /* letras.txt y <código>_imagenes.txt */
        if (only_stale && !lang_stale(code)) continue;
        logf_(L"  idioma %s...", code);
        n += build_lang(code);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

static int game_ready(void) {
    wchar_t a[MAX_PATH], b[MAX_PATH];
    path_join(a, MAX_PATH, g_root, L"build\\game\\diva_extend.exe");
    path_join(b, MAX_PATH, g_root, L"game\\jp\\PSP_GAME\\SYSDIR\\NPJH50465_EBOOT.reloc.elf");
    return file_exists(a) && file_exists(b);
}

static void play(void) {
    /* una traducción incluida que falte o haya cambiado (actualización del port) se rehace aquí: ~1 s */
    if (build_builtin_langs(1)) scan_langs();
    save_options();
    wchar_t exe[MAX_PATH], cwd[MAX_PATH], cmd[2048], logp[MAX_PATH];
    path_join(exe, MAX_PATH, g_root, L"build\\game\\diva_extend.exe");
    path_join(cwd, MAX_PATH, g_root, L"build\\game");
    path_join(logp, MAX_PATH, cwd, L"run.txt");
    wchar_t elf[MAX_PATH], disc[MAX_PATH];
    path_join(elf, MAX_PATH, g_root, L"game\\jp\\PSP_GAME\\SYSDIR\\NPJH50465_EBOOT.reloc.elf");
    path_join(disc, MAX_PATH, g_root, L"game\\jp");
    const int li = lang_index();
    if (li) {   /* traducción: su EBOOT (textos) y su disco (enlaces a game\jp + sus archivos) */
        wchar_t dir[MAX_PATH], wid[32];
        MultiByteToWideChar(CP_UTF8, 0, g_lang_id[li - 1], -1, wid, 32);
        path_join(dir, MAX_PATH, g_root, L"game\\lang");
        path_join(dir, MAX_PATH, dir, wid);
        path_join(elf, MAX_PATH, dir, L"eboot.reloc.elf");
        path_join(disc, MAX_PATH, dir, L"disc");
    }
    _snwprintf(cmd, 2048, L"\"%s\" \"%s\" \"%s\" \"%s\\game\\data\"", exe, elf, disc, g_root);
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE lf = CreateFileW(logp, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, NULL);
    STARTUPINFOW si = { sizeof si };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdError = lf; si.hStdOutput = lf; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    SetEnvironmentVariableW(L"DIVAEX_MUTE", L"0");
    SetEnvironmentVariableW(L"DIVAEX_AUTO", L"0");
    PROCESS_INFORMATION pi;
    /* el juego es de consola (escribe su registro en run.txt): sin CREATE_NO_WINDOW abriría una terminal */
    if (CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, cwd, &si, &pi)) {
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        set_status(T(L"¡A cantar! El juego está en marcha."));
    } else set_status(T(L"No se pudo iniciar el juego."));
    if (lf != INVALID_HANDLE_VALUE) CloseHandle(lf);
}

/* ---- dibujo: superficies de 32 bits, mezcla y formas ------------------------ */

#define WIN_W 960
#define WIN_H 540
#define C_TEAL  0x39C5BBu
#define C_TEAL2 0x86CECBu
#define C_PINK  0xE4007Fu
#define C_NAVY  0x0B1220u
#define C_WHITE 0xFFFFFFu
#define C_GREY  0xAAB4C8u

typedef struct { int w, h; uint32_t *px; HBITMAP bmp; HDC dc; } surf;

static int surf_make(surf *s, int w, int h) {
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    s->dc = CreateCompatibleDC(NULL);
    s->bmp = CreateDIBSection(s->dc, &bi, DIB_RGB_COLORS, (void **)&s->px, NULL, 0);
    if (!s->bmp) return 0;
    SelectObject(s->dc, s->bmp);
    s->w = w; s->h = h;
    return 1;
}

static inline uint32_t mix(uint32_t dst, uint32_t rgb, int a /* 0..255 */) {
    const int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    const int dr = (dst >> 16) & 255, dg = (dst >> 8) & 255, db = dst & 255;
    return ((uint32_t)(dr + ((r - dr) * a >> 8)) << 16) | ((uint32_t)(dg + ((g - dg) * a >> 8)) << 8) | (uint32_t)(db + ((b - db) * a >> 8));
}

/* Rectángulo redondeado con borde suavizado y transparencia. */
static void fill_rrect(surf *s, int x, int y, int w, int h, int r, uint32_t rgb, int alpha) {
    for (int j = 0; j < h; j++) {
        const int py = y + j;
        if (py < 0 || py >= s->h) continue;
        for (int i = 0; i < w; i++) {
            const int px = x + i;
            if (px < 0 || px >= s->w) continue;
            int cov = 256;
            const int cx = i < r ? r : i >= w - r ? w - r - 1 : -1, cy = j < r ? r : j >= h - r ? h - r - 1 : -1;
            if (cx >= 0 && cy >= 0) {
                const float dx = (float)(i - cx), dy = (float)(j - cy);
                const float d = sqrtf(dx * dx + dy * dy) - (float)r + 0.5f;
                if (d >= 1.0f) continue;
                if (d > 0.0f) cov = (int)((1.0f - d) * 256.0f);
            }
            uint32_t *p = &s->px[py * s->w + px];
            *p = mix(*p, rgb, alpha * cov >> 8);
        }
    }
}

/* Contorno redondeado (aproximado como anillo entre dos rellenos). */
static void stroke_rrect(surf *s, int x, int y, int w, int h, int r, uint32_t rgb, int alpha, int thick) {
    for (int j = 0; j < h; j++) {
        const int py = y + j;
        if (py < 0 || py >= s->h) continue;
        for (int i = 0; i < w; i++) {
            const int px = x + i;
            if (px < 0 || px >= s->w) continue;
            const int cx = i < r ? r : i >= w - r ? w - r - 1 : i, cy = j < r ? r : j >= h - r ? h - r - 1 : j;
            float d;
            if ((i < r || i >= w - r) && (j < r || j >= h - r)) {
                const float dx = (float)(i - cx), dy = (float)(j - cy);
                d = (float)r - sqrtf(dx * dx + dy * dy);
            } else {
                const int e = i < j ? i : j, e2 = (w - 1 - i) < (h - 1 - j) ? (w - 1 - i) : (h - 1 - j);
                d = (float)(e < e2 ? e : e2);
            }
            (void)cx; (void)cy;
            if (d < -0.5f || d > (float)thick + 0.5f) continue;
            float cov = 1.0f;
            if (d < 0.5f) cov = d + 0.5f;
            else if (d > (float)thick - 0.5f) cov = (float)thick + 0.5f - d;
            if (cov <= 0.0f) continue;
            uint32_t *p = &s->px[py * s->w + px];
            *p = mix(*p, rgb, (int)(alpha * cov));
        }
    }
}

static HFONT g_f_title, g_f_sub, g_f_btn, g_f_big, g_f_txt, g_f_small, g_f_note;

static HFONT font(const wchar_t *face, int px, int weight) {
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

static void text(surf *s, HFONT f, uint32_t rgb, int x, int y, int w, int h, UINT fmt, const wchar_t *t) {
    SelectObject(s->dc, f);
    SetBkMode(s->dc, TRANSPARENT);
    SetTextColor(s->dc, RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255));
    RECT r = { x, y, x + w, y + h };
    DrawTextW(s->dc, t, -1, &r, fmt | DT_NOPREFIX);
}

/* ---- imágenes con WIC ---------------------------------------------------------- */

static IWICImagingFactory *g_wic;

static uint32_t *load_image(const wchar_t *path, int *w, int *h) {
    if (!g_wic || !file_exists(path)) return NULL;
    IWICBitmapDecoder *dec = NULL; IWICBitmapFrameDecode *fr = NULL; IWICFormatConverter *cv = NULL;
    uint32_t *px = NULL; UINT uw = 0, uh = 0;
    if (SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(g_wic, path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) &&
        SUCCEEDED(IWICImagingFactory_CreateFormatConverter(g_wic, &cv)) &&
        SUCCEEDED(IWICFormatConverter_Initialize(cv, (IWICBitmapSource *)fr, &GUID_WICPixelFormat32bppBGRA,
                                                 WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(IWICBitmapSource_GetSize((IWICBitmapSource *)cv, &uw, &uh))) {
        px = (uint32_t *)malloc((size_t)uw * uh * 4);
        if (px && FAILED(IWICBitmapSource_CopyPixels((IWICBitmapSource *)cv, NULL, uw * 4, uw * uh * 4, (BYTE *)px))) { free(px); px = NULL; }
    }
    if (cv) IWICFormatConverter_Release(cv);
    if (fr) IWICBitmapFrameDecode_Release(fr);
    if (dec) IWICBitmapDecoder_Release(dec);
    *w = (int)uw; *h = (int)uh;
    return px;
}

/* Muestreo bilineal de una imagen BGRA (sin premultiplicar). */
static uint32_t sample(const uint32_t *img, int iw, int ih, float u, float v, int *alpha) {
    float x = u * iw - 0.5f, y = v * ih - 0.5f;
    if (x < 0) x = 0; if (y < 0) y = 0;
    int x0 = (int)x, y0 = (int)y, x1 = x0 + 1 < iw ? x0 + 1 : x0, y1 = y0 + 1 < ih ? y0 + 1 : y0;
    const float fx = x - x0, fy = y - y0;
    float acc[4] = { 0 };
    const uint32_t q[4] = { img[y0 * iw + x0], img[y0 * iw + x1], img[y1 * iw + x0], img[y1 * iw + x1] };
    const float wq[4] = { (1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy };
    for (int k = 0; k < 4; k++)
        for (int c = 0; c < 4; c++) acc[c] += (float)((q[k] >> (c * 8)) & 255) * wq[k];
    *alpha = (int)acc[3];
    return ((uint32_t)acc[2] << 16) | ((uint32_t)acc[1] << 8) | (uint32_t)acc[0];
}

/* ---- escena ----------------------------------------------------------------- */

static surf g_back, g_bg, g_glyph;
static uint32_t *g_icon; static int g_icon_w, g_icon_h;
static int g_has_art;

/* Fondo: el arte del juego (PIC1.PNG de tu ISO) a pantalla completa, con un velo
 * oscuro a la izquierda para leer; sin ISO, un degradado turquesa. */
static void build_background(void) {
    wchar_t pic[MAX_PATH], ico[MAX_PATH];
    path_join(pic, MAX_PATH, g_root, L"game\\data\\launcher\\PIC1.PNG");
    path_join(ico, MAX_PATH, g_root, L"game\\data\\launcher\\ICON0.PNG");
    if (!file_exists(pic)) path_join(pic, MAX_PATH, g_root, L"game\\jp\\PSP_GAME\\PIC1.PNG");   /* ya extraída */
    if (!file_exists(ico)) path_join(ico, MAX_PATH, g_root, L"game\\jp\\PSP_GAME\\ICON0.PNG");
    int iw = 0, ih = 0;
    uint32_t *img = load_image(pic, &iw, &ih);
    g_has_art = img != NULL;
    free(g_icon);
    g_icon = load_image(ico, &g_icon_w, &g_icon_h);
    for (int y = 0; y < WIN_H; y++)
        for (int x = 0; x < WIN_W; x++) {
            uint32_t c;
            if (img) {
                /* "cover": llena la ventana conservando la proporción */
                const float sx = (float)WIN_W / iw, sy = (float)WIN_H / ih, sc = sx > sy ? sx : sy;
                const float u = ((x - (WIN_W - iw * sc) / 2) / sc) / iw, v = ((y - (WIN_H - ih * sc) / 2) / sc) / ih;
                int a;
                c = sample(img, iw, ih, u < 0 ? 0 : u > 1 ? 1 : u, v < 0 ? 0 : v > 1 ? 1 : v, &a);
            } else {
                const float t = (float)(x + y) / (WIN_W + WIN_H);
                c = mix(0x0E3B4Au, C_NAVY, (int)(t * 255));
            }
            /* velo: oscuro a la izquierda y abajo */
            const float lx = (float)x / WIN_W, ly = (float)y / WIN_H;
            int veil = (int)(200 * (1.0f - lx * 1.4f));
            if (veil < 40) veil = 40;
            veil += (int)(70 * ly * ly);
            if (veil > 235) veil = 235;
            g_bg.px[y * WIN_W + x] = mix(c, C_NAVY, img ? veil : veil / 3);
        }
    free(img);
}

/* Notas musicales flotando. */
typedef struct { float x, y, vy, phase, size; int glyph; uint32_t color; } note;
#define NOTES 18
static note g_notes[NOTES];
static float g_time;

static void note_reset(note *n, int anywhere) {
    n->x = (float)(rand() % WIN_W);
    n->y = anywhere ? (float)(rand() % WIN_H) : (float)(WIN_H + 20 + rand() % 60);
    n->vy = 0.25f + (rand() % 100) / 160.0f;
    n->phase = (rand() % 628) / 100.0f;
    n->size = 0.6f + (rand() % 100) / 120.0f;
    n->glyph = rand() % 3;
    n->color = (rand() % 3) ? C_TEAL : C_PINK;
}

/* Dibuja un glifo como máscara (texto blanco sobre negro) y lo mezcla con color. */
static void draw_glyph(surf *s, int cx, int cy, int glyph, float size, uint32_t rgb, int alpha) {
    static const wchar_t *const G[3] = { L"\x266A", L"\x266B", L"\x2669" };
    const int box = 64;
    memset(g_glyph.px, 0, (size_t)g_glyph.w * g_glyph.h * 4);
    text(&g_glyph, g_f_note, C_WHITE, 0, 0, box, box, DT_CENTER | DT_VCENTER | DT_SINGLELINE, G[glyph]);
    const int d = (int)(box * size);
    for (int j = 0; j < d; j++)
        for (int i = 0; i < d; i++) {
            const int px = cx - d / 2 + i, py = cy - d / 2 + j;
            if (px < 0 || py < 0 || px >= s->w || py >= s->h) continue;
            const int gx = i * box / d, gy = j * box / d;
            const int cov = (int)(g_glyph.px[gy * box + gx] & 255);
            if (!cov) continue;
            uint32_t *p = &s->px[py * s->w + px];
            *p = mix(*p, rgb, alpha * cov / 255);
        }
}

/* ---- widgets ----------------------------------------------------------------- */

enum { W_BUTTON, W_SELECT, W_TOGGLE, W_SLIDER };
enum { A_PLAY = 1, A_PREPARE, A_PICK, A_SAVES, A_LOG, A_RENDER, A_SCALE, A_WINDOW, A_SMOOTH, A_FPS, A_FPS60, A_VSYNC, A_VOLUME, A_DLC, A_LANG };
typedef struct { int kind, id; RECT r; } widget;
static widget g_w[16]; static int g_nw;
static int g_hover = -1, g_press = -1, g_drag = -1;
static int g_show_log;

/* ---- pantalla de DLC ---------------------------------------------------------------- */

static int g_show_dlc, g_dlc_tab, g_dlc_scroll, g_dlc_hover = -1;
static volatile LONG g_dlc_busy;
static wchar_t g_dlc_msg[320];
enum { DH_TAB = 1, DH_TOGGLE, DH_REMOVE, DH_ADD_ZIP, DH_ADD_DIR };
typedef struct { RECT r; int action, arg; } dlc_hit;
static dlc_hit g_dh[160];
static int g_ndh;
static void draw_dlc(surf *s);

static void dlc_hit_add(int x, int y, int w, int h, int action, int arg) {
    if (g_ndh < (int)(sizeof g_dh / sizeof *g_dh)) { SetRect(&g_dh[g_ndh].r, x, y, x + w, y + h); g_dh[g_ndh].action = action; g_dh[g_ndh].arg = arg; g_ndh++; }
}

/* Pestañas: 0 canciones (B, y D sin canción), 1 módulos (C), 2 cuarto (E–H), 3 otros. */
static int dlc_tab_of(char c) { return c == 'B' || c == 'D' ? 0 : c == 'C' ? 1 : c >= 'E' && c <= 'H' ? 2 : 3; }

/* El audio (D) de una canción (B) del mismo paquete no se lista aparte: va con ella. */
static int dlc_hidden(const dlc_item *it, int n, int i) {
    if (it[i].category != 'D') return 0;
    for (int k = 0; k < n; k++)
        if (it[k].category == 'B' && it[k].number == it[i].number && !wcscmp(it[k].pack, it[i].pack)) return 1;
    return 0;
}

#define LOG_LINES 120
static wchar_t *g_lines[LOG_LINES]; static int g_nlines;
static int g_step;   /* paso actual de la preparación (0..6) */

static void log_push(wchar_t *s) {
    if (g_nlines == LOG_LINES) { free(g_lines[0]); memmove(g_lines, g_lines + 1, (LOG_LINES - 1) * sizeof *g_lines); g_nlines--; }
    g_lines[g_nlines++] = s;
}

/* Registro vacío: muestra el final de build\game\run.txt (la última partida) o una explicación. */
static void log_fill_idle(void) {
    if (g_nlines || g_busy) return;
    wchar_t p[MAX_PATH]; path_join(p, MAX_PATH, g_root, L"build\\game\\run.txt");
    FILE *f = _wfopen(p, L"rb");
    if (f) {
        static char tail[8192];
        _fseeki64(f, 0, SEEK_END);
        const long long size = _ftelli64(f), from = size > (long long)sizeof tail - 1 ? size - ((long long)sizeof tail - 1) : 0;
        _fseeki64(f, from, SEEK_SET);
        const size_t n = fread(tail, 1, sizeof tail - 1, f);
        fclose(f);
        tail[n] = 0;
        if (n) {
            log_push(_wcsdup(L"Última partida (build\\game\\run.txt):"));
            char *line = tail;
            if (from) { char *nl = strchr(line, '\n'); line = nl ? nl + 1 : line; }   /* línea incompleta */
            while (*line) {
                char *nl = strchr(line, '\n');
                if (nl) *nl = 0;
                const size_t len = strlen(line);
                if (len && line[len - 1] == '\r') line[len - 1] = 0;
                if (*line) {
                    wchar_t w[512]; MultiByteToWideChar(CP_UTF8, 0, line, -1, w, 512); w[511] = 0;
                    wchar_t *d = (wchar_t *)malloc((wcslen(w) + 3) * sizeof *d);
                    _snwprintf(d, wcslen(w) + 3, L"  %s", w);
                    log_push(d);
                }
                if (!nl) break;
                line = nl + 1;
            }
            while (g_nlines > 12) { free(g_lines[1]); memmove(g_lines + 1, g_lines + 2, (g_nlines - 2) * sizeof *g_lines); g_nlines--; }
            return;
        }
    }
    log_push(_wcsdup(T(L"Aquí verás el progreso al preparar el juego.")));
    log_push(_wcsdup(T(L"Después de jugar, aquí aparece lo que escribió el juego.")));
}

static void add_widget(int kind, int id, int x, int y, int w, int h) {
    g_w[g_nw].kind = kind; g_w[g_nw].id = id;
    SetRect(&g_w[g_nw].r, x, y, x + w, y + h);
    g_nw++;
}

static void layout(void) {
    g_nw = 0;
    add_widget(W_BUTTON, A_PLAY, 52, 262, 332, 62);
    add_widget(W_BUTTON, A_PREPARE, 52, 336, 332, 42);
    add_widget(W_BUTTON, A_PICK, 52, 388, 162, 38);
    add_widget(W_BUTTON, A_SAVES, 222, 388, 162, 38);
    add_widget(W_SELECT, A_LANG, 600, 258, 316, 30);
    add_widget(W_SELECT, A_RENDER, 600, 294, 316, 30);
    add_widget(W_SELECT, A_SCALE, 600, 328, 316, 30);
    add_widget(W_SELECT, A_WINDOW, 600, 362, 316, 30);
    add_widget(W_TOGGLE, A_SMOOTH, 600, 398, 152, 28);
    add_widget(W_TOGGLE, A_FPS, 764, 398, 152, 28);
    add_widget(W_TOGGLE, A_FPS60, 600, 432, 152, 28);
    add_widget(W_TOGGLE, A_VSYNC, 764, 432, 152, 28);
    add_widget(W_SLIDER, A_VOLUME, 600, 472, 316, 28);
    add_widget(W_BUTTON, A_LOG, 846, 24, 90, 30);
    add_widget(W_BUTTON, A_DLC, 748, 24, 90, 30);
}

static int enabled(int id) {
    if (g_busy && (id == A_PLAY || id == A_PREPARE || id == A_PICK)) return 0;
    if (id == A_PLAY) return game_ready();
    if (id == A_PREPARE) return g_iso_path[0] != 0;
    return 1;
}

static void select_text(int id, wchar_t *out) {
    const wchar_t *const WIN[] = { T(L"Ventana"), T(L"Sin bordes"), T(L"Pantalla completa") };
    switch (id) {
    case A_RENDER: wcscpy(out, g_settings.software ? T(L"Software (sin GPU)") : L"OpenGL 3.3"); break;
    case A_SCALE: _snwprintf(out, 64, L"%dx  ·  %d×%d", g_settings.scale, 480 * g_settings.scale, 272 * g_settings.scale); break;
    case A_WINDOW: wcscpy(out, WIN[g_settings.window_mode]); break;
    case A_LANG: { const int li = lang_index(); wcsncpy(out, li ? g_lang_name[li - 1] : T(L"Japonés (original)"), 63); out[63] = 0; break; }
    default: out[0] = 0;
    }
}

static const wchar_t *select_label(int id) {
    return id == A_RENDER ? T(L"Gráficos") : id == A_SCALE ? T(L"Resolución") : id == A_LANG ? T(L"Idioma") : T(L"Pantalla");
}

static void draw_button(surf *s, const widget *w, int i) {
    const int x = w->r.left, y = w->r.top, bw = w->r.right - x, bh = w->r.bottom - y;
    const int on = enabled(w->id), hov = on && g_hover == i, prs = on && g_press == i;
    const wchar_t *label = w->id == A_PLAY ? T(L"\x25B6  JUGAR") : w->id == A_PREPARE ? T(L"Preparar juego")
                         : w->id == A_PICK ? T(L"Elegir ISO") : w->id == A_SAVES ? T(L"Partidas")
                         : w->id == A_DLC ? (g_show_dlc ? T(L"Cerrar") : L"DLC")
                         : g_show_log ? T(L"Ocultar") : T(L"Registro");
    if (w->id == A_PLAY) {
        /* botón principal: turquesa con brillo que late */
        const float pulse = 0.5f + 0.5f * sinf(g_time * 2.6f);
        if (on) for (int k = 6; k >= 1; k--) stroke_rrect(s, x - k, y - k, bw + 2 * k, bh + 2 * k, 16 + k, C_TEAL, (int)((40 - k * 6) * (0.4f + 0.6f * pulse)), 1);
        fill_rrect(s, x, y + (prs ? 2 : 0), bw, bh, 16, on ? (hov ? C_TEAL2 : C_TEAL) : 0x3A4558u, 255);
        fill_rrect(s, x, y + (prs ? 2 : 0), bw, bh / 2, 16, C_WHITE, on ? 28 : 8);
        text(s, g_f_big, on ? C_NAVY : C_GREY, x, y + (prs ? 2 : 0), bw, bh, DT_CENTER | DT_VCENTER | DT_SINGLELINE, label);
        return;
    }
    const uint32_t accent = w->id == A_PREPARE ? C_PINK : C_TEAL;
    fill_rrect(s, x, y + (prs ? 1 : 0), bw, bh, 12, hov ? accent : C_NAVY, hov ? 200 : 150);
    stroke_rrect(s, x, y + (prs ? 1 : 0), bw, bh, 12, on ? accent : 0x3A4558u, on ? 230 : 160, 2);
    text(s, g_f_btn, on ? C_WHITE : C_GREY, x, y + (prs ? 1 : 0), bw, bh, DT_CENTER | DT_VCENTER | DT_SINGLELINE, label);
}

static void draw_select(surf *s, const widget *w, int i) {
    const int x = w->r.left, y = w->r.top, bw = w->r.right - x, bh = w->r.bottom - y;
    wchar_t v[64]; select_text(w->id, v);
    text(s, g_f_txt, C_GREY, x, y, 96, bh, DT_LEFT | DT_VCENTER | DT_SINGLELINE, select_label(w->id));
    const int bx = x + 100, bwid = bw - 100;
    fill_rrect(s, bx, y, bwid, bh, bh / 2, C_NAVY, g_hover == i ? 230 : 170);
    stroke_rrect(s, bx, y, bwid, bh, bh / 2, C_TEAL, g_hover == i ? 220 : 110, 1);
    text(s, g_f_btn, C_TEAL, bx + 6, y, 24, bh, DT_CENTER | DT_VCENTER | DT_SINGLELINE, L"\x25C0");
    text(s, g_f_btn, C_TEAL, bx + bwid - 30, y, 24, bh, DT_CENTER | DT_VCENTER | DT_SINGLELINE, L"\x25B6");
    text(s, g_f_txt, C_WHITE, bx + 28, y, bwid - 56, bh, DT_CENTER | DT_VCENTER | DT_SINGLELINE, v);
}

/* La opción que cambia cada interruptor. */
static int *toggle_value(int id) {
    switch (id) {
    case A_SMOOTH: return &g_settings.smooth;
    case A_FPS:    return &g_settings.show_fps;
    case A_FPS60:  return &g_settings.fps60;
    default:       return &g_settings.vsync;
    }
}

static void draw_toggle(surf *s, const widget *w, int i) {
    const int x = w->r.left, y = w->r.top, bh = w->r.bottom - y;
    const int on = *toggle_value(w->id);
    const int px = x, pw = 46, ph = 24, py = y + (bh - ph) / 2;
    fill_rrect(s, px, py, pw, ph, ph / 2, on ? C_TEAL : 0x3A4558u, g_hover == i ? 255 : 220);
    fill_rrect(s, px + (on ? pw - ph + 2 : 2), py + 2, ph - 4, ph - 4, (ph - 4) / 2, C_WHITE, 255);
    text(s, g_f_txt, C_WHITE, x + pw + 10, y, 110, bh, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
         w->id == A_SMOOTH ? T(L"Suavizado") : w->id == A_FPS ? T(L"Mostrar FPS") : w->id == A_FPS60 ? L"60 FPS" : L"VSync");
}

static void draw_slider(surf *s, const widget *w, int i) {
    const int x = w->r.left, y = w->r.top, bw = w->r.right - x, bh = w->r.bottom - y;
    text(s, g_f_txt, C_GREY, x, y, 96, bh, DT_LEFT | DT_VCENTER | DT_SINGLELINE, T(L"Volumen"));
    const int tx = x + 100, tw = bw - 100 - 50, ty = y + bh / 2 - 3;
    fill_rrect(s, tx, ty, tw, 6, 3, 0x3A4558u, 255);
    const int fill = tw * g_settings.volume / 100;
    fill_rrect(s, tx, ty, fill, 6, 3, C_PINK, 255);
    fill_rrect(s, tx + fill - 9, y + bh / 2 - 9, 18, 18, 9, C_WHITE, g_hover == i || g_drag == i ? 255 : 230);
    wchar_t t[16]; _snwprintf(t, 16, L"%d%%", g_settings.volume);
    text(s, g_f_txt, C_WHITE, tx + tw + 10, y, 44, bh, DT_LEFT | DT_VCENTER | DT_SINGLELINE, t);
}

static void paint(HDC out) {
    surf *s = &g_back;
    memcpy(s->px, g_bg.px, (size_t)WIN_W * WIN_H * 4);

    for (int k = 0; k < NOTES; k++) {
        const note *n = &g_notes[k];
        const float x = n->x + sinf(g_time * 0.9f + n->phase) * 18.0f;
        const float fade = n->y < 80 ? n->y / 80.0f : 1.0f;
        draw_glyph(s, (int)x, (int)n->y, n->glyph, n->size, n->color, (int)(95 * fade));
    }

    /* panel izquierdo */
    fill_rrect(s, 28, 24, 380, 492, 22, C_NAVY, 165);
    stroke_rrect(s, 28, 24, 380, 492, 22, C_TEAL, 70, 1);
    text(s, g_f_small, C_TEAL, 52, 44, 330, 18, DT_LEFT | DT_SINGLELINE, L"HATSUNE MIKU");
    text(s, g_f_title, C_WHITE, 52, 60, 340, 44, DT_LEFT | DT_SINGLELINE | DT_NOCLIP, L"Project DIVA");
    text(s, g_f_title, C_PINK, 52, 100, 340, 44, DT_LEFT | DT_SINGLELINE, L"extend");
    text(s, g_f_sub, C_GREY, 52, 148, 340, 20, DT_LEFT | DT_SINGLELINE, T(L"Port nativo para PC  ·  DivaExtendRecomp"));
    if (g_icon) {   /* ICON0.PNG de tu copia, en una tarjeta */
        const int iw = 144, ih = 80, ix = 52, iy = 176;
        fill_rrect(s, ix - 4, iy - 4, iw + 8, ih + 8, 10, C_TEAL, 120);
        for (int j = 0; j < ih; j++)
            for (int i = 0; i < iw; i++) {
                int a; const uint32_t c = sample(g_icon, g_icon_w, g_icon_h, (i + 0.5f) / iw, (j + 0.5f) / ih, &a);
                uint32_t *p = &s->px[(iy + j) * WIN_W + ix + i];
                *p = mix(*p, c, a);
            }
    }
    {
        const wchar_t *fn = g_iso_path[0] ? wcsrchr(g_iso_path, L'\\') : NULL;
        text(s, g_f_small, C_GREY, g_icon ? 210 : 52, 186, g_icon ? 180 : 330, 18, DT_LEFT | DT_SINGLELINE, T(L"TU COPIA DEL JUEGO"));
        text(s, g_f_txt, fn ? C_WHITE : C_GREY, g_icon ? 210 : 52, 206, g_icon ? 180 : 330, 38,
             DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS, fn ? fn + 1 : game_ready() ? T(L"Preparada") : T(L"Elige tu ISO para empezar"));
    }

    for (int i = 0; i < g_nw; i++) {
        const widget *w = &g_w[i];
        if (w->kind == W_BUTTON) draw_button(s, w, i);
    }

    /* progreso */
    if (g_busy || g_step) {
        const int px = 52, py = 442, pw = 332;
        fill_rrect(s, px, py, pw, 8, 4, 0x3A4558u, 255);
        const int done = g_busy ? g_step - 1 : g_step;
        fill_rrect(s, px, py, pw * (done < 0 ? 0 : done) / 6 + (g_busy ? (int)(pw / 6 * (0.5f + 0.5f * sinf(g_time * 4))) : 0), 8, 4, C_PINK, 255);
    }
    text(s, g_f_txt, C_WHITE, 52, 456, 332, 48, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS, g_status_text);

    /* panel de opciones */
    fill_rrect(s, 580, 218, 356, 298, 22, C_NAVY, 175);
    stroke_rrect(s, 580, 218, 356, 298, 22, C_TEAL, 70, 1);
    text(s, g_f_btn, C_WHITE, 600, 226, 300, 26, DT_LEFT | DT_SINGLELINE, T(L"Opciones"));
    for (int i = 0; i < g_nw; i++) {
        const widget *w = &g_w[i];
        if (w->kind == W_SELECT) draw_select(s, w, i);
        else if (w->kind == W_TOGGLE) draw_toggle(s, w, i);
        else if (w->kind == W_SLIDER) draw_slider(s, w, i);
    }

    /* registro */
    if (g_show_log) {
        fill_rrect(s, 580, 64, 356, 216, 18, 0x05080Fu, 215);
        stroke_rrect(s, 580, 64, 356, 216, 18, C_PINK, 90, 1);
        const int first = g_nlines > 12 ? g_nlines - 12 : 0;
        for (int i = first, row = 0; i < g_nlines; i++, row++)
            text(s, g_f_small, C_GREY, 594, 74 + row * 17, 330, 17, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS, g_lines[i]);
    }
    if (!g_has_art && !g_show_dlc)
        text(s, g_f_small, C_GREY, 580, 196, 356, 18, DT_RIGHT | DT_SINGLELINE, T(L"Al elegir tu ISO se mostrará su arte"));
    if (g_show_dlc) draw_dlc(s);

    BitBlt(out, 0, 0, WIN_W, WIN_H, s->dc, 0, 0, SRCCOPY);
}

static void dlc_button(surf *s, int x, int y, int w, int h, const wchar_t *label, int action) {
    const int hov = g_dlc_hover >= 0 && g_dh[g_dlc_hover].action == action && !g_dlc_busy;
    fill_rrect(s, x, y, w, h, 12, hov ? C_TEAL : C_NAVY, hov ? 200 : 150);
    stroke_rrect(s, x, y, w, h, 12, g_dlc_busy ? 0x3A4558u : C_TEAL, 230, 2);
    text(s, g_f_btn, g_dlc_busy ? C_GREY : C_WHITE, x, y, w, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE, label);
    dlc_hit_add(x, y, w, h, action, 0);
}

static void draw_dlc(surf *s) {
    g_ndh = 0;
    fill_rrect(s, 28, 64, 904, 452, 22, 0x05080Fu, 252);
    stroke_rrect(s, 28, 64, 904, 452, 22, C_TEAL, 110, 1);
    text(s, g_f_btn, C_WHITE, 52, 76, 300, 26, DT_LEFT | DT_SINGLELINE, T(L"DLC y contenido extra"));
    text(s, g_f_small, C_GREY, 52, 100, 480, 16, DT_LEFT | DT_SINGLELINE,
         T(L"Arrastra aquí carpetas o .zip con archivos .EDAT. Nada se descarga ni se sube."));
    dlc_button(s, 584, 76, 150, 32, T(L"Añadir .zip…"), DH_ADD_ZIP);
    dlc_button(s, 744, 76, 164, 32, T(L"Añadir carpeta…"), DH_ADD_DIR);
    if (g_dlc_busy) {
        text(s, g_f_txt, C_WHITE, 52, 260, 856, 30, DT_CENTER | DT_SINGLELINE, T(L"Añadiendo el paquete… (copia los archivos a tu biblioteca)"));
        return;
    }
    int n;
    const dlc_item *it = dlc_lib_items(&n);
    const wchar_t *const TABS[4] = { T(L"Canciones"), T(L"Módulos"), T(L"Cuarto"), T(L"Otros") };
    for (int t = 0; t < 4; t++) {
        int on = 0, all = 0;
        for (int i = 0; i < n; i++)
            if (dlc_tab_of(it[i].category) == t && !dlc_hidden(it, n, i)) { all++; on += it[i].enabled; }
        wchar_t label[48];
        _snwprintf(label, 48, L"%s  %d/%d", TABS[t], on, all);
        const int x = 52 + t * 150, sel = t == g_dlc_tab;
        fill_rrect(s, x, 122, 140, 28, 14, sel ? C_TEAL : C_NAVY, sel ? 230 : 150);
        text(s, g_f_txt, sel ? C_NAVY : C_WHITE, x, 122, 140, 28, DT_CENTER | DT_VCENTER | DT_SINGLELINE, label);
        dlc_hit_add(x, 122, 140, 28, DH_TAB, t);
    }
    /* filas: cabecera por paquete y sus elementos */
    const int top = 160, rows = 11, rh = 26;
    int row = 0, shown = 0;
    const wchar_t *pack = NULL;
    for (int i = 0; i < n; i++) {
        if (dlc_tab_of(it[i].category) != g_dlc_tab || dlc_hidden(it, n, i)) continue;
        if (!pack || wcscmp(pack, it[i].pack)) {
            pack = it[i].pack;
            const int r = row++ - g_dlc_scroll;
            if (r >= 0 && r < rows) {
                const int y = top + r * rh;
                text(s, g_f_small, C_PINK, 52, y + 6, 700, 18, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS, pack);
                const int hov = g_dlc_hover >= 0 && g_dh[g_dlc_hover].action == DH_REMOVE && g_dh[g_dlc_hover].arg == i;
                text(s, g_f_small, hov ? C_WHITE : C_GREY, 808, y + 6, 100, 18, DT_RIGHT | DT_SINGLELINE, T(L"Quitar paquete"));
                dlc_hit_add(808, y + 4, 100, 20, DH_REMOVE, i);
            }
        }
        const int r = row++ - g_dlc_scroll;
        shown++;
        if (r < 0 || r >= rows) continue;
        const int y = top + r * rh, on = it[i].enabled;
        const int hov = g_dlc_hover >= 0 && g_dh[g_dlc_hover].action == DH_TOGGLE && g_dh[g_dlc_hover].arg == i;
        fill_rrect(s, 64, y + 4, 40, 20, 10, on ? C_TEAL : 0x3A4558u, hov ? 255 : 220);
        fill_rrect(s, 64 + (on ? 22 : 2), y + 6, 16, 16, 8, C_WHITE, 255);
        text(s, g_f_txt, on ? C_WHITE : C_GREY, 116, y, 640, rh, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, it[i].name);
        wchar_t slot[24];
        _snwprintf(slot, 24, L"%c/%03d", it[i].category, it[i].number);
        text(s, g_f_small, C_GREY, 780, y, 128, rh, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, slot);
        dlc_hit_add(52, y, 720, rh, DH_TOGGLE, i);
    }
    if (!shown)
        text(s, g_f_txt, C_GREY, 52, top + 40, 856, 30, DT_CENTER | DT_SINGLELINE, T(L"Nada aquí todavía."));
    if (row > rows) {   /* barra de desplazamiento */
        const int track = rows * rh, bar = track * rows / row, pos = (track - bar) * g_dlc_scroll / (row - rows);
        fill_rrect(s, 916, top + pos, 6, bar, 3, C_TEAL, 160);
    }
    text(s, g_f_small, g_dlc_msg[0] ? C_WHITE : C_GREY, 52, 454, 856, 50, DT_LEFT | DT_WORDBREAK,
         g_dlc_msg[0] ? g_dlc_msg : T(L"Después de activar o desactivar algo, en el juego: Opciones → Importar cont. adic. (en japonés, 追加データインポート). "
                                      L"Lo que el juego no encuentre al jugarlo te devuelve a la lista sin colgarse."));
}

static int dlc_rows_total(void) {
    int n, rows = 0;
    const dlc_item *it = dlc_lib_items(&n);
    const wchar_t *pack = NULL;
    for (int i = 0; i < n; i++) {
        if (dlc_tab_of(it[i].category) != g_dlc_tab || dlc_hidden(it, n, i)) continue;
        if (!pack || wcscmp(pack, it[i].pack)) { pack = it[i].pack; rows++; }
        rows++;
    }
    return rows;
}

static DWORD WINAPI dlc_add_thread(LPVOID arg) {
    wchar_t *src = (wchar_t *)arg;
    wchar_t *msg = (wchar_t *)calloc(320, sizeof *msg);
    if (msg && dlc_lib_add(src, msg, 320) < 0 && !msg[0]) wcscpy(msg, T(L"No se pudo añadir."));
    free(src);
    PostMessageW(g_wnd, WM_APP_DLC, 0, (LPARAM)msg);
    return 0;
}

static void dlc_add(const wchar_t *src) {
    if (InterlockedCompareExchange(&g_dlc_busy, 1, 0) != 0) return;
    g_dlc_msg[0] = 0;
    CloseHandle(CreateThread(NULL, 0, dlc_add_thread, _wcsdup(src), 0, NULL));
}

static void dlc_pick(int folder) {
    wchar_t path[MAX_PATH] = L"";
    if (!folder) {
        OPENFILENAMEW of = { sizeof of };
        of.hwndOwner = g_wnd; of.lpstrFilter = L"Paquete de DLC (*.zip)\0*.zip\0";
        of.lpstrFile = path; of.nMaxFile = MAX_PATH; of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        of.lpstrTitle = T(L"Elige un paquete de DLC");
        if (!GetOpenFileNameW(&of)) return;
    } else {
        IFileOpenDialog *d = NULL;
        IShellItem *item = NULL;
        PWSTR got = NULL;
        if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) {
            IFileOpenDialog_SetOptions(d, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
            IFileOpenDialog_SetTitle(d, T(L"Elige una carpeta con archivos .EDAT"));
            if (SUCCEEDED(IFileOpenDialog_Show(d, g_wnd)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &item)) &&
                SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &got))) {
                wcsncpy(path, got, MAX_PATH - 1);
                CoTaskMemFree(got);
            }
            if (item) IShellItem_Release(item);
            IFileOpenDialog_Release(d);
        }
        if (!path[0]) return;
    }
    dlc_add(path);
}

static void dlc_click(int x, int y) {
    POINT p = { x, y };
    int n;
    const dlc_item *it = dlc_lib_items(&n);
    for (int k = 0; k < g_ndh && !g_dlc_busy; k++) {
        if (!PtInRect(&g_dh[k].r, p)) continue;
        const int a = g_dh[k].arg;
        switch (g_dh[k].action) {
        case DH_TAB: g_dlc_tab = a; g_dlc_scroll = 0; break;
        case DH_ADD_ZIP: dlc_pick(0); break;
        case DH_ADD_DIR: dlc_pick(1); break;
        case DH_TOGGLE: {
            const int was = it[a].enabled;
            if (dlc_lib_enable(a, !was, g_dlc_msg, 320) == 0)
                _snwprintf(g_dlc_msg, 320, T(L"%s %s (%c/%03d). Para que el juego lo note: Opciones → Importar cont. adic. (en japonés, 追加データインポート)."),
                           was ? T(L"Desactivado:") : T(L"Activado:"), it[a].name, it[a].category, it[a].number);
            break;
        }
        case DH_REMOVE: {
            wchar_t q[200];
            _snwprintf(q, 200, T(L"¿Quitar el paquete «%s»? Sus archivos van a la papelera."), it[a].pack);
            if (MessageBoxW(g_wnd, q, APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES) {
                wchar_t pack[80];
                wcscpy(pack, it[a].pack);
                dlc_lib_remove_pack(pack);
                _snwprintf(g_dlc_msg, 320, T(L"Paquete «%s» quitado."), pack);
                g_dlc_scroll = 0;
            }
            break;
        }
        }
        return;
    }
}

/* ---- acciones ------------------------------------------------------------------ */

static void load_art_from_iso(void) {
    wchar_t dir[MAX_PATH], pic[MAX_PATH], ico[MAX_PATH];
    path_join(dir, MAX_PATH, g_root, L"game\\data\\launcher"); mkdirs(dir);
    path_join(pic, MAX_PATH, dir, L"PIC1.PNG");
    path_join(ico, MAX_PATH, dir, L"ICON0.PNG");
    iso_extract_file(g_iso_path, "PSP_GAME/PIC1.PNG", pic);
    iso_extract_file(g_iso_path, "PSP_GAME/ICON0.PNG", ico);
    build_background();
}

static void install_lang(const wchar_t *patch) {
    if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) return;
    wcsncpy(g_patch_path, patch, MAX_PATH - 1);
    for (int k = 0; k < g_nlines; k++) free(g_lines[k]);
    g_nlines = 0; g_step = 0; g_show_log = 1; g_show_dlc = 0;
    set_status(T(L"Instalando la traducción... (unos minutos, no cierres el launcher)"));
    CloseHandle(CreateThread(NULL, 0, lang_thread, NULL, 0, NULL));
}

static void pick_iso(void) {
    OPENFILENAMEW of = { sizeof of };
    wchar_t file[MAX_PATH] = L"";
    of.hwndOwner = g_wnd; of.lpstrFilter = L"Imagen ISO de PSP (*.iso)\0*.iso\0Todos\0*.*\0";
    of.lpstrFile = file; of.nMaxFile = MAX_PATH; of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    of.lpstrTitle = T(L"Elige tu ISO de Project DIVA extend");
    if (!GetOpenFileNameW(&of)) return;
    wcscpy(g_iso_path, file);
    remember_iso();
    load_art_from_iso();
    set_status(T(L"ISO elegida. Pulsa «Preparar juego» (unos minutos, solo la primera vez)."));
}

static void click(int i, int mx) {
    const widget *w = &g_w[i];
    if (!enabled(w->id)) return;
    const int left_half = mx < w->r.left + 100 + (w->r.right - w->r.left - 100) / 2;
    switch (w->id) {
    case A_PLAY: play(); break;
    case A_PICK: pick_iso(); break;
    case A_SAVES: {
        wchar_t p[MAX_PATH]; path_join(p, MAX_PATH, g_root, L"game\\data\\ms\\PSP\\SAVEDATA"); mkdirs(p);
        ShellExecuteW(g_wnd, L"open", p, NULL, NULL, SW_SHOWNORMAL);
        break;
    }
    case A_LOG: g_show_log = !g_show_log; g_show_dlc = 0; if (g_show_log) log_fill_idle(); break;
    case A_DLC:
        g_show_dlc = !g_show_dlc;
        g_show_log = 0;
        if (g_show_dlc && !g_dlc_busy) { dlc_lib_scan(); g_dlc_scroll = 0; }
        break;
    case A_PREPARE:
        if (InterlockedCompareExchange(&g_busy, 1, 0) == 0) {
            for (int k = 0; k < g_nlines; k++) free(g_lines[k]);
            g_nlines = 0; g_step = 1; g_show_log = 1;
            set_status(T(L"Preparando... no cierres el launcher."));
            CloseHandle(CreateThread(NULL, 0, prepare_thread, NULL, 0, NULL));
        }
        break;
    case A_LANG: {
        /* da la vuelta (japonés → … → último → japonés); instalar otra traducción es arrastrarla a la ventana */
        const int li = (lang_index() + (left_half ? g_nlangs : 1)) % (g_nlangs + 1);
        if (li == 0) g_settings.lang[0] = 0;
        else strcpy(g_settings.lang, g_lang_id[li - 1]);
        save_options();
        break;
    }
    case A_RENDER: g_settings.software = !g_settings.software; save_options(); break;
    case A_SCALE: g_settings.scale += left_half ? -1 : 1; if (g_settings.scale < 1) g_settings.scale = 1; if (g_settings.scale > 8) g_settings.scale = 8; save_options(); break;
    case A_WINDOW: g_settings.window_mode = (g_settings.window_mode + (left_half ? 2 : 1)) % 3; save_options(); break;
    case A_SMOOTH: case A_FPS: case A_FPS60: case A_VSYNC: {
        int *v = toggle_value(w->id);
        *v = !*v;
        save_options();
        break;
    }
    }
}

static void slide(int i, int mx) {
    const widget *w = &g_w[i];
    const int tx = w->r.left + 100, tw = w->r.right - w->r.left - 150;
    int v = (mx - tx) * 100 / tw;
    g_settings.volume = v < 0 ? 0 : v > 100 ? 100 : v;
}

static int hit(int x, int y) {
    POINT p = { x, y };
    for (int i = 0; i < g_nw; i++)
        if (PtInRect(&g_w[i].r, p) && (!g_show_dlc || g_w[i].id == A_DLC || g_w[i].id == A_LOG)) return i;
    return -1;
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_TIMER:
        g_time += 1.0f / 30.0f;
        for (int k = 0; k < NOTES; k++) { g_notes[k].y -= g_notes[k].vy; if (g_notes[k].y < -40) note_reset(&g_notes[k], 0); }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); paint(dc); EndPaint(h, &ps); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: {
        const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        if (g_drag >= 0) { slide(g_drag, x); return 0; }
        g_hover = hit(x, y);
        g_dlc_hover = -1;
        if (g_show_dlc) {
            POINT p = { x, y };
            for (int k = 0; k < g_ndh; k++) if (PtInRect(&g_dh[k].r, p)) { g_dlc_hover = k; break; }
        }
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 }; TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: g_hover = -1; return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && ((g_hover >= 0 && enabled(g_w[g_hover].id)) || g_dlc_hover >= 0)) { SetCursor(LoadCursor(NULL, IDC_HAND)); return TRUE; }
        break;
    case WM_LBUTTONDOWN: {
        const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        g_press = hit(x, y);
        if (g_press >= 0 && g_w[g_press].kind == W_SLIDER) { g_drag = g_press; SetCapture(h); slide(g_drag, x); }
        return 0;
    }
    case WM_LBUTTONUP: {
        const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        if (g_drag >= 0) { ReleaseCapture(); g_drag = -1; save_options(); g_press = -1; return 0; }
        const int i = hit(x, y);
        if (i >= 0 && i == g_press) click(i, x);
        else if (i < 0 && g_show_dlc) dlc_click(x, y);
        g_press = -1;
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (g_show_dlc) {
            g_dlc_scroll -= GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA * 3;
            const int max = dlc_rows_total() - 11;
            if (g_dlc_scroll > max) g_dlc_scroll = max;
            if (g_dlc_scroll < 0) g_dlc_scroll = 0;
        }
        return 0;
    case WM_DROPFILES: {
        HDROP d = (HDROP)w;
        wchar_t path[MAX_PATH];
        if (DragQueryFileW(d, 0, path, MAX_PATH)) {
            const size_t pl = wcslen(path);
            if ((pl > 7 && !_wcsicmp(path + pl - 7, L".xdelta")) || (pl > 4 && !_wcsicmp(path + pl - 4, L".iso"))) install_lang(path);
            else { g_show_dlc = 1; g_show_log = 0; dlc_add(path); }
        }
        DragFinish(d);
        return 0;
    }
    case WM_APP_DLC: {
        wchar_t *msg = (wchar_t *)l;
        if (msg) { wcsncpy(g_dlc_msg, msg, 319); free(msg); }
        g_dlc_busy = 0;
        g_dlc_tab = 0;
        g_dlc_scroll = 0;
        return 0;
    }
    case WM_APP_LOG: {
        wchar_t *s = (wchar_t *)l;
        if (s[0] == L'[' && s[2] == L'/') g_step = s[1] - L'0';
        log_push(s);
        if (g_busy) set_status(s[0] == L' ' ? s + 2 : s);
        return 0;
    }
    case WM_APP_DONE:
        if (w >= 2) {   /* instalación de una traducción: 2 bien, 3 falló */
            g_busy = 0;
            scan_langs();
            save_options();
            set_status(w == 2 ? T(L"Traducción instalada y elegida en «Idioma». ¡Pulsa JUGAR!") : T(L"No se pudo instalar la traducción: mira el registro."));
            return 0;
        }
        g_busy = 0; g_step = w ? 6 : 0;
        scan_langs();   /* los idiomas incluidos recién armados */
        save_options();
        set_status(w ? T(L"¡Listo! Tu juego está preparado. Pulsa JUGAR.") : T(L"La preparación falló: mira el registro."));
        return 0;
    case WM_CLOSE:
        if (g_busy && MessageBoxW(h, T(L"Se está preparando el juego. ¿Salir de todos modos?"), APP_TITLE, MB_YESNO | MB_ICONWARNING) != IDYES) return 0;
        break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show) {
    (void)prev;
    /* Modo de prueba: launcher --reloc <entrada> <salida> (compara con scripts/prxreloc.py). */
    if (args && !wcsncmp(args, L"--reloc ", 8)) {
        int argc; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        g_root[0] = 0;
        return argc == 4 && relocate_prx(argv[2], argv[3]) ? 0 : 1;
    }
    /* Modo de prueba: launcher --extract <iso> <carpeta> (SHA1 + extracción). Código 2 = SHA1 distinto. */
    if (args && !wcsncmp(args, L"--extract ", 10)) {
        int argc; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argc != 4) return 1;
        char hex[41] = { 0 };
        if (!sha1_file(argv[2], hex) || strcmp(hex, EXPECTED_SHA1)) return 2;
        wcscpy(g_root, argv[3]);
        return extract_iso(argv[2], argv[3]) ? 0 : 1;
    }
    if (!find_root()) {
        MessageBoxW(NULL, L"No encuentro la carpeta del proyecto (CMakeLists.txt y scripts\\build.ps1).", APP_TITLE, MB_ICONERROR);
        return 1;
    }
    dlc_lib_init(g_root);
    /* Modo de prueba de la biblioteca de DLC, sobre la carpeta de proyecto que se indique:
     *   launcher --dlc-list <raíz> | --dlc-add <raíz> <carpeta o zip> | --dlc-set <raíz> <n> <0|1>
     * Escribe en stdout (UTF-8). */
    if (args && !wcsncmp(args, L"--dlc-", 6)) {
        int argc; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argc < 3) return 1;
        dlc_lib_init(argv[2]);
        wchar_t msg[320] = L"";
        int rc = 0;
        if (!wcscmp(argv[1], L"--dlc-add") && argc == 4) rc = dlc_lib_add(argv[3], msg, 320) < 0;
        else if (!wcscmp(argv[1], L"--dlc-set") && argc == 5) { dlc_lib_scan(); rc = dlc_lib_enable(_wtoi(argv[3]), _wtoi(argv[4]), msg, 320) != 0; }
        else dlc_lib_scan();
        int n;
        const dlc_item *it = dlc_lib_items(&n);
        HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        for (int i = -1; i < n; i++) {
            wchar_t line[400];
            if (i < 0) _snwprintf(line, 400, L"%s\n", msg);
            else _snwprintf(line, 400, L"%d %c/%03d %s %s | %s\n", i, it[i].category, it[i].number, it[i].enabled ? L"ON " : L"off", it[i].name, it[i].pack);
            char u8[1200];
            const int len = WideCharToMultiByte(CP_UTF8, 0, line, -1, u8, sizeof u8, NULL, NULL);
            DWORD put;
            if (len > 1) WriteFile(out, u8, (DWORD)len - 1, &put, NULL);
        }
        return rc;
    }
    /* Modo de prueba: launcher --prepare <iso> hace «Preparar juego» sin ventana (registro en stdout). */
    if (args && !wcsncmp(args, L"--prepare ", 10)) {
        int argc; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argc != 3) return 1;
        wcsncpy(g_iso_path, argv[2], MAX_PATH - 1);
        prepare_thread(NULL);
        return game_ready() ? 0 : 1;
    }
    /* Modo de prueba: launcher --lang-install <parche.xdelta> instala una traducción sin ventana
     * (usa la ISO recordada en game\data\launcher\iso.txt). */
    if (args && !wcsncmp(args, L"--lang-install ", 15)) {
        int argc; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argc != 3) return 1;
        load_options();
        recall_iso();
        wcsncpy(g_patch_path, argv[2], MAX_PATH - 1);
        lang_thread(NULL);
        return g_lang_ok ? 0 : 1;
    }
    /* Modo de prueba: launcher --lang-update rehace los idiomas incluidos desactualizados (lo que hace JUGAR). */
    if (args && !wcscmp(args, L"--lang-update")) { load_options(); logf_(L"%d idiomas rehechos.", build_builtin_langs(1)); return 0; }
    /* Modo de prueba: launcher --lang-build <código> arma game\lang\<código>\ desde lang\<código>.txt. */
    if (args && !wcsncmp(args, L"--lang-build ", 13)) {
        int argc; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argc != 3) return 1;
        return build_lang(argv[2]) ? 0 : 1;
    }
    /* Modo de prueba: launcher --shot <archivo.png> dibuja un frame y lo guarda (sin ventana). */
    const int shot = args && !wcsncmp(args, L"--shot ", 7);

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&g_wic);
    srand(GetTickCount());
    g_f_title = font(L"Segoe UI Light", 40, FW_LIGHT);
    g_f_sub = font(L"Segoe UI", 14, FW_NORMAL);
    g_f_btn = font(L"Segoe UI Semibold", 16, FW_SEMIBOLD);
    g_f_big = font(L"Segoe UI Black", 24, FW_BLACK);
    g_f_txt = font(L"Segoe UI", 14, FW_NORMAL);
    g_f_small = font(L"Segoe UI Semibold", 11, FW_SEMIBOLD);
    g_f_note = font(L"Segoe UI Symbol", 44, FW_NORMAL);
    surf_make(&g_back, WIN_W, WIN_H); surf_make(&g_bg, WIN_W, WIN_H); surf_make(&g_glyph, 64, 64);
    for (int k = 0; k < NOTES; k++) note_reset(&g_notes[k], 1);
    load_options();
    recall_iso();
    scan_langs();
    layout();
    build_background();
    set_status(game_ready() ? T(L"Tu juego está preparado. ¡Pulsa JUGAR!") : T(L"Elige tu ISO para empezar."));

    if (shot) {
        int argc; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        g_time = 0.6f;
        if (argc == 4 && !wcscmp(argv[3], L"registro")) { g_show_log = 1; log_fill_idle(); }
        if (argc == 4 && !wcscmp(argv[3], L"dlc")) { g_show_dlc = 1; dlc_lib_scan(); }
        HDC scr = GetDC(NULL); paint(scr); ReleaseDC(NULL, scr);   /* dibuja en g_back */
        /* guardar g_back como PNG con WIC */
        IWICStream *st = NULL; IWICBitmapEncoder *enc = NULL; IWICBitmapFrameEncode *fe = NULL;
        if (argc >= 3 && g_wic && SUCCEEDED(IWICImagingFactory_CreateStream(g_wic, &st)) &&
            SUCCEEDED(IWICStream_InitializeFromFilename(st, argv[2], GENERIC_WRITE)) &&
            SUCCEEDED(IWICImagingFactory_CreateEncoder(g_wic, &GUID_ContainerFormatPng, NULL, &enc)) &&
            SUCCEEDED(IWICBitmapEncoder_Initialize(enc, (IStream *)st, WICBitmapEncoderNoCache)) &&
            SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(enc, &fe, NULL)) && SUCCEEDED(IWICBitmapFrameEncode_Initialize(fe, NULL))) {
            WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
            for (int k = 0; k < WIN_W * WIN_H; k++) g_back.px[k] |= 0xFF000000u;
            IWICBitmapFrameEncode_SetSize(fe, WIN_W, WIN_H);
            IWICBitmapFrameEncode_SetPixelFormat(fe, &pf);
            IWICBitmapFrameEncode_WritePixels(fe, WIN_H, WIN_W * 4, WIN_W * WIN_H * 4, (BYTE *)g_back.px);
            IWICBitmapFrameEncode_Commit(fe); IWICBitmapEncoder_Commit(enc);
        }
        if (fe) IWICBitmapFrameEncode_Release(fe);
        if (enc) IWICBitmapEncoder_Release(enc);
        if (st) IWICStream_Release(st);
        return 0;
    }

    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = L"DivaExtendLauncher";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));   /* src/recursos/icono.rc */
    RegisterClassW(&wc);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = { 0, 0, WIN_W, WIN_H };
    AdjustWindowRect(&r, style, FALSE);
    g_wnd = CreateWindowExW(0, wc.lpszClassName, APP_TITLE, style, CW_USEDEFAULT, CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    DragAcceptFiles(g_wnd, TRUE);
    ShowWindow(g_wnd, show);
    SetTimer(g_wnd, 1, 33, NULL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
