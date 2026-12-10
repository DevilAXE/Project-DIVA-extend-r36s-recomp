#include "cpk.h"

#include <stdlib.h>
#include <string.h>

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static void put_be(uint8_t *p, uint64_t v, int n) { for (int i = n - 1; i >= 0; i--, v >>= 8) p[i] = (uint8_t)v; }

/* Quita (o pone: es un XOR) el cifrado de las tablas @UTF. */
static void utf_xor(uint8_t *b, uint32_t n) {
    uint32_t m = 0x655F;
    for (uint32_t i = 0; i < n; i++) { b[i] ^= (uint8_t)m; m *= 0x4115; }
}

static const uint8_t TYPE_SIZE[16] = { 1, 1, 2, 2, 4, 4, 8, 8, 4, 8, 4, 8, 16, 0, 0, 0 };
enum { F_DEFAULT = 0x20, F_ROW = 0x40, T_STRING = 0xA };

/* Una tabla @UTF ya descifrada. */
typedef struct {
    const uint8_t *b;
    uint32_t len, rows_off, str_off, ncols, row_w, nrows;
} utf;

static int utf_parse(const uint8_t *b, uint32_t len, utf *u) {
    if (len < 0x20 || memcmp(b, "@UTF", 4)) return 0;
    u->b = b;
    u->len = len;
    u->rows_off = 8u + be16(b + 10);
    u->str_off = 8u + be32(b + 12);
    u->ncols = be16(b + 24);
    u->row_w = be16(b + 26);
    u->nrows = be32(b + 28);
    return u->rows_off < len && u->str_off < len;
}

static const char *utf_str(const utf *u, uint32_t off) {
    return u->str_off + off < u->len ? (const char *)u->b + u->str_off + off : "";
}

/* Recorre las columnas de una fila: para cada una, su nombre, tipo y dónde está su valor (en la fila
 * o, si es constante, en la definición de la columna). Devuelve 0 si `fn` lo pide. */
typedef int (*col_fn)(void *ctx, const char *name, int type, uint32_t at, int in_row);
static void utf_row(const utf *u, uint32_t row, col_fn fn, void *ctx) {
    uint32_t def = 0x20, cell = u->rows_off + row * u->row_w;
    for (uint32_t i = 0; i < u->ncols && def + 5 <= u->len; i++) {
        const uint8_t flags = u->b[def];
        const int type = flags & 0xF;
        const char *name = utf_str(u, be32(u->b + def + 1));
        def += 5;
        int ok = 1;
        if (flags & F_DEFAULT) { ok = fn(ctx, name, type, def, 0); def += TYPE_SIZE[type]; }
        else if (flags & F_ROW) { ok = fn(ctx, name, type, cell, 1); cell += TYPE_SIZE[type]; }
        if (!ok) return;
    }
}

static uint64_t utf_num(const utf *u, int type, uint32_t at) {
    switch (TYPE_SIZE[type]) {
    case 1: return u->b[at];
    case 2: return be16(u->b + at);
    case 4: return be32(u->b + at);
    case 8: return be64(u->b + at);
    }
    return 0;
}

/* Una tabla @UTF del archivo en `off`, descifrada si hace falta. */
static uint8_t *read_utf(FILE *f, uint64_t off, uint32_t *len, int *encrypted) {
    uint8_t head[8];
    if (fseek(f, (long)off, SEEK_SET) || fread(head, 1, 8, f) != 8) return NULL;
    *encrypted = memcmp(head, "@UTF", 4) != 0;
    if (*encrypted) utf_xor(head, 8);
    if (memcmp(head, "@UTF", 4)) return NULL;
    *len = 8 + be32(head + 4);
    uint8_t *b = malloc(*len);
    if (!b || fseek(f, (long)off, SEEK_SET) || fread(b, 1, *len, f) != *len) { free(b); return NULL; }
    if (*encrypted) utf_xor(b, *len);
    return b;
}

typedef struct { const utf *u; uint64_t toc, content, align; } header_ctx;
static int header_col(void *ctx, const char *name, int type, uint32_t at, int in_row) {
    header_ctx *h = ctx;
    (void)in_row;
    if (!strcmp(name, "TocOffset")) h->toc = utf_num(h->u, type, at);
    else if (!strcmp(name, "ContentOffset")) h->content = utf_num(h->u, type, at);
    else if (!strcmp(name, "Align")) h->align = utf_num(h->u, type, at);
    return 1;
}

int cpk_open(FILE *f, cpk *c) {
    memset(c, 0, sizeof *c);
    char magic[4];
    if (fseek(f, 0, SEEK_SET) || fread(magic, 1, 4, f) != 4 || memcmp(magic, "CPK ", 4)) return 0;
    uint32_t len;
    int enc;
    uint8_t *hb = read_utf(f, 0x10, &len, &enc);
    utf hu;
    if (!hb || !utf_parse(hb, len, &hu) || !hu.nrows) { free(hb); return 0; }
    header_ctx h = { &hu, 0, 0, 1 };
    utf_row(&hu, 0, header_col, &h);
    free(hb);
    if (!h.toc) return 0;
    c->toc_off = h.toc;
    c->base = h.content && h.content < h.toc ? h.content : h.toc;
    c->align = h.align ? (uint32_t)h.align : 1;
    c->toc = read_utf(f, h.toc + 0x10, &c->toc_len, &c->encrypted);
    utf tu;
    if (!c->toc || !utf_parse(c->toc, c->toc_len, &tu)) { cpk_close(c); return 0; }
    return 1;
}

void cpk_close(cpk *c) { free(c->toc); c->toc = NULL; }

typedef struct {
    const utf *u;
    const char *dir, *file;
    uint64_t offset;
    uint32_t size, extract, at[3];
    uint8_t type[3], have;
} row_ctx;

static int row_col(void *ctx, const char *name, int type, uint32_t at, int in_row) {
    row_ctx *r = ctx;
    const char *const want[3] = { "FileOffset", "FileSize", "ExtractSize" };
    if (type == T_STRING && !strcmp(name, "DirName")) r->dir = utf_str(r->u, be32(r->u->b + at));
    if (type == T_STRING && !strcmp(name, "FileName")) r->file = utf_str(r->u, be32(r->u->b + at));
    for (int i = 0; i < 3; i++)
        if (!strcmp(name, want[i]) && in_row) { r->at[i] = at; r->type[i] = (uint8_t)type; r->have |= 1 << i; }
    if (!strcmp(name, "FileOffset")) r->offset = utf_num(r->u, type, at);
    if (!strcmp(name, "FileSize")) r->size = (uint32_t)utf_num(r->u, type, at);
    if (!strcmp(name, "ExtractSize")) r->extract = (uint32_t)utf_num(r->u, type, at);
    return 1;
}

int cpk_find(const cpk *c, const char *name, cpk_entry *e) {
    utf u;
    if (!c->toc || !utf_parse(c->toc, c->toc_len, &u)) return 0;
    for (uint32_t i = 0; i < u.nrows; i++) {
        row_ctx r = { &u, "", "", 0, 0, 0, { 0 }, { 0 }, 0 };
        utf_row(&u, i, row_col, &r);
        char full[512];
        snprintf(full, sizeof full, "%s%s%s", r.dir, *r.dir ? "/" : "", r.file);
        if (strcmp(full, name) && strcmp(r.file, name)) continue;
        if (r.have != 7) return 0;   /* hace falta que los tres valores estén en la fila para poder cambiarlos */
        e->offset = c->base + r.offset;
        e->size = r.size;
        e->extract = r.extract ? r.extract : r.size;
        memcpy(e->at, r.at, sizeof e->at);
        memcpy(e->type, r.type, sizeof e->type);
        return 1;
    }
    return 0;
}

uint8_t *cpk_read(FILE *f, const cpk_entry *e) {
    uint8_t *b = malloc(e->size ? e->size : 1);
    if (!b || fseek(f, (long)e->offset, SEEK_SET) || fread(b, 1, e->size, f) != e->size) { free(b); return NULL; }
    return b;
}

int cpk_replace(FILE *f, cpk *c, const char *name, const uint8_t *data, uint32_t len) {
    cpk_entry e;
    if (!cpk_find(c, name, &e) || fseek(f, 0, SEEK_END)) return 0;
    const uint64_t end = (uint64_t)ftell(f), off = (end + c->align - 1) / c->align * c->align;
    for (uint64_t i = end; i < off; i++) fputc(0, f);
    if (fwrite(data, 1, len, f) != len) return 0;
    const uint64_t value[3] = { off - c->base, len, len };
    for (int i = 0; i < 3; i++) put_be(c->toc + e.at[i], value[i], TYPE_SIZE[e.type[i]]);
    /* el archivo termina alineado, como el original */
    const uint64_t now = (uint64_t)ftell(f), pad = (now + c->align - 1) / c->align * c->align - now;
    for (uint64_t i = 0; i < pad; i++) fputc(0, f);
    return 1;
}

int cpk_write_toc(FILE *f, const cpk *c) {
    uint8_t *b = malloc(c->toc_len);
    if (!b) return 0;
    memcpy(b, c->toc, c->toc_len);
    if (c->encrypted) utf_xor(b, c->toc_len);
    const int ok = !fseek(f, (long)(c->toc_off + 0x10), SEEK_SET) && fwrite(b, 1, c->toc_len, f) == c->toc_len;
    free(b);
    return ok;
}
