/* Lectura de los .EDAT de DLC (CPK): ver dlc.h. Port mínimo de scripts/cpk.py: solo la
 * cabecera y la tabla TOC, que dan el nombre y la posición de cada archivo. */
#include "dlc.h"

#include <stdlib.h>
#include <string.h>

#define HEAD_BYTES 0x800          /* la tabla de cabecera cabe de sobra */
#define TOC_MAX    (1u << 20)     /* una TOC de .EDAT ocupa unos pocos KB */

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* Tabla @UTF de CRIWARE, sin copiar. Las que van cifradas con XOR no aparecen en estos .EDAT,
 * así que no se descifran: un CPK así se rechaza. */
typedef struct {
    const uint8_t *t;     /* empieza en "@UTF" */
    size_t size;          /* 8 + tamaño declarado, ya comprobado contra el búfer */
    uint32_t rows, strings, ncols, row_w, nrows;
} utf;

static int utf_open(const uint8_t *buf, size_t len, size_t at, utf *u) {
    if (at + 32 > len || memcmp(buf + at, "@UTF", 4)) return -1;
    u->t = buf + at;
    u->size = 8 + (size_t)be32(u->t + 4);
    if (u->size > len - at) return -1;
    u->rows = 8u + be16(u->t + 10);
    u->strings = 8u + be32(u->t + 12);
    u->ncols = be16(u->t + 24);
    u->row_w = be16(u->t + 26);
    u->nrows = be32(u->t + 28);
    return u->strings < u->size ? 0 : -1;
}

static const int TYPE_SIZE[13] = { 1, 1, 2, 2, 4, 4, 8, 8, 4, 8, 4, 8, 16 };

/* Valor de la columna `name` en la fila `row`: un número (tipos 0–7) o, si es una cadena
 * (tipo 0xA), su posición dentro de la tabla. Devuelve 0 si la encontró. */
static int utf_get(const utf *u, uint32_t row, const char *name, uint64_t *num, size_t *str) {
    size_t col = 0x20, field = u->rows + (size_t)row * u->row_w;
    for (uint32_t c = 0; c < u->ncols; c++) {
        if (col + 5 > u->size) return -1;
        const int flags = u->t[col] & 0xF0, type = u->t[col] & 0x0F;
        const size_t name_at = u->strings + be32(u->t + col + 1);
        col += 5;
        if (type > 0xC) return -1;
        const uint8_t *v = NULL;
        if (flags & 0x20) { v = u->t + col; col += (size_t)TYPE_SIZE[type]; }       /* valor por defecto */
        if (flags & 0x40) { v = u->t + field; field += (size_t)TYPE_SIZE[type]; }   /* valor por fila */
        if (name_at >= u->size || strncmp((const char *)u->t + name_at, name, u->size - name_at)) continue;
        if (!v || v + TYPE_SIZE[type] > u->t + u->size) return -1;
        if (type == 0xA) { *str = u->strings + be32(v); return *str < u->size ? 0 : -1; }
        if (type > 7) return -1;
        uint64_t x = 0;
        for (int i = 0; i < TYPE_SIZE[type]; i++) x = x << 8 | v[i];
        *num = x;
        return 0;
    }
    return -1;
}

int dlc_capacity(char category) {
    static const uint8_t CAP[12] = { 1, 25, 51, 25, 26, 26, 26, 26, 91, 31, 31, 31 };
    return category >= 'A' && category <= 'L' ? CAP[category - 'A'] : 0;
}

int dlc_digits(char category, int number, char out[3]) {
    if (number < 0 || number >= dlc_capacity(category)) return -1;
    out[0] = (char)('0' + number / 100);
    out[1] = (char)('0' + number / 10 % 10);
    out[2] = (char)('0' + number % 10);
    return 0;
}

/* Posición y tamaño de `file` según la TOC ya leída. */
static int find_file(const utf *toc, uint64_t base, const char *file, uint64_t *at, uint64_t *size) {
    uint64_t off;
    size_t name;
    for (uint32_t r = 0; r < toc->nrows; r++) {
        if (utf_get(toc, r, "FileName", &off, &name) || strcmp((const char *)toc->t + name, file)) continue;
        if (utf_get(toc, r, "FileOffset", &off, &name) || utf_get(toc, r, "FileSize", size, &name)) return -1;
        *at = base + off;
        return 0;
    }
    return -1;
}

int dlc_read(dlc_reader read, void *ctx, dlc_info *out) {
    uint8_t head[HEAD_BYTES];
    uint64_t toc_off, toc_size, content = 0, at, size;
    size_t str;
    utf h, toc;
    memset(out, 0, sizeof *out);
    const size_t got = read(ctx, 0, head, sizeof head);
    if (got < 0x20 || memcmp(head, "CPK ", 4) || utf_open(head, got, 0x10, &h) ||
        utf_get(&h, 0, "TocOffset", &toc_off, &str) || utf_get(&h, 0, "TocSize", &toc_size, &str) ||
        toc_size < 0x30 || toc_size > TOC_MAX)
        return -1;
    if (utf_get(&h, 0, "ContentOffset", &content, &str)) content = 0;

    uint8_t *t = (uint8_t *)malloc((size_t)toc_size);
    if (!t) return -1;
    int ok = read(ctx, toc_off, t, (size_t)toc_size) == toc_size && !memcmp(t, "TOC ", 4) &&
             !utf_open(t, (size_t)toc_size, 0x10, &toc);
    const uint64_t base = content && content < toc_off ? content : toc_off;

    /* "C\r\n019", a veces con otro "\r\n" al final. */
    uint8_t a[6];
    ok = ok && !find_file(&toc, base, "00_attest.txt", &at, &size) && size >= 6 && read(ctx, at, a, 6) == 6 &&
         a[0] >= 'A' && a[0] <= 'L' && a[1] == '\r' && a[2] == '\n';
    for (int i = 3; ok && i < 6; i++) ok = a[i] >= '0' && a[i] <= '9';
    if (ok) {
        out->category = (char)a[0];
        out->number = (a[3] - '0') * 100 + (a[4] - '0') * 10 + (a[5] - '0');
        out->number_at = at + 3;
        if (!find_file(&toc, base, "01_name.txt", &at, &size)) {
            size_t n = size < sizeof out->name - 1 ? (size_t)size : sizeof out->name - 1;
            n = read(ctx, at, out->name, n);
            while (n && (out->name[n - 1] == '\r' || out->name[n - 1] == '\n' || out->name[n - 1] == ' ' ||
                         out->name[n - 1] == 0))
                n--;
            out->name[n] = 0;
        }
    }
    free(t);
    return ok ? 0 : -1;
}
