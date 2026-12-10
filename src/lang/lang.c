#include "lang.h"

#include <stdlib.h>
#include <string.h>

/* Símbolos que se escriben en Shift-JIS (tabla generada con Python, codec cp932).
 * shortcut: solo los habituales en la interfaz; si una traducción necesita otro, se añade aquí. */
static const struct { uint16_t cp, sjis; } SJIS[] = {
    { 0x3000, 0x8140 }, { 0x3001, 0x8141 }, { 0x3002, 0x8142 }, { 0x30FB, 0x8145 }, { 0x2026, 0x8163 },
    { 0xFF5E, 0x8160 }, { 0x30FC, 0x815B }, { 0x2015, 0x815C }, { 0x2010, 0x815D }, { 0x300C, 0x8175 },
    { 0x300D, 0x8176 }, { 0x300E, 0x8177 }, { 0x300F, 0x8178 }, { 0x3010, 0x8179 }, { 0x3011, 0x817A },
    { 0xFF08, 0x8169 }, { 0xFF09, 0x816A }, { 0xFF3B, 0x816D }, { 0xFF3D, 0x816E }, { 0x3008, 0x8171 },
    { 0x3009, 0x8172 }, { 0x300A, 0x8173 }, { 0x300B, 0x8174 }, { 0x201C, 0x8167 }, { 0x201D, 0x8168 },
    { 0x2018, 0x8165 }, { 0x2019, 0x8166 }, { 0x25CB, 0x819B }, { 0x25CF, 0x819C }, { 0x25CE, 0x819D },
    { 0x25B3, 0x81A2 }, { 0x25B2, 0x81A3 }, { 0x25BD, 0x81A4 }, { 0x25BC, 0x81A5 }, { 0x25A1, 0x81A0 },
    { 0x25A0, 0x81A1 }, { 0x25C7, 0x819E }, { 0x25C6, 0x819F }, { 0x2606, 0x8199 }, { 0x2605, 0x819A },
    { 0x266A, 0x81F4 }, { 0x266D, 0x81F3 }, { 0x266F, 0x81F2 }, { 0x203B, 0x81A6 }, { 0x2192, 0x81A8 },
    { 0x2190, 0x81A9 }, { 0x2191, 0x81AA }, { 0x2193, 0x81AB }, { 0x21D2, 0x81CB }, { 0x00D7, 0x817E },
    { 0x00F7, 0x8180 }, { 0x00B1, 0x817D }, { 0x2260, 0x8182 }, { 0x2266, 0x8185 }, { 0x2267, 0x8186 },
    { 0x221E, 0x8187 }, { 0x2642, 0x8189 }, { 0x2640, 0x818A }, { 0x00B0, 0x818B }, { 0x2032, 0x818C },
    { 0x2033, 0x818D }, { 0x2103, 0x818E }, { 0xFFE5, 0x818F }, { 0xFF04, 0x8190 }, { 0xFF05, 0x8193 },
    { 0xFF03, 0x8194 }, { 0xFF06, 0x8195 }, { 0xFF0A, 0x8196 }, { 0xFF20, 0x8197 }, { 0x00A7, 0x8198 },
};

/* Una letra UTF-8 desde *s (y avanza), o 0xFFFFFFFF si la secuencia no es válida. */
static uint32_t next_cp(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = p[0];
    int n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0) { (*s)++; return 0xFFFFFFFFu; }
    if (n) c &= 0x3F >> n;
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *s += i; return 0xFFFFFFFFu; }
        c = c << 6 | (p[i] & 0x3F);
    }
    *s += n + 1;
    return c;
}

int lang_letters_parse(const char *text, lang_letters *out) {
    out->n = 0;
    for (const char *s = text; *s;) {
        const char *eol = strchr(s, '\n');
        const char *end = eol ? eol : s + strlen(s);
        if (*s != '#' && *s != '\r' && *s != '\n') {
            char *after;
            const unsigned long b = strtoul(s, &after, 16);
            if (after == s || *after != ' ' || b < 0xA1 || b > 0xDF || out->n == 96) return -1;
            const char *l = after + 1;
            const uint32_t cp = next_cp(&l);
            if (cp == 0xFFFFFFFFu || cp < 0x80) return -1;
            out->cp[out->n] = cp;
            out->byte[out->n++] = (uint8_t)b;
        }
        s = eol ? eol + 1 : end;
    }
    return out->n;
}

int lang_encode(const char *utf8, const lang_letters *letters, uint8_t *out, size_t cap, uint32_t *bad) {
    size_t n = 0;
    for (const char *s = utf8; *s;) {
        uint32_t cp = next_cp(&s);
        uint8_t b[2];
        int k = 0;
        if (cp == '\\' && *s == 'n') { s++; cp = '\n'; }
        if (cp == '\n' || (cp >= 0x20 && cp < 0x7F)) b[k++] = (uint8_t)cp;
        for (int i = 0; !k && i < letters->n; i++)
            if (letters->cp[i] == cp) b[k++] = letters->byte[i];
        for (size_t i = 0; !k && i < sizeof SJIS / sizeof SJIS[0]; i++)
            if (SJIS[i].cp == cp) { b[k++] = (uint8_t)(SJIS[i].sjis >> 8); b[k++] = (uint8_t)SJIS[i].sjis; }
        if (!k) { if (bad) *bad = cp; return -1; }
        if (n + k > cap) return -2;
        memcpy(out + n, b, k);
        n += k;
    }
    return (int)n;
}

size_t lang_slot(const uint8_t *img, size_t size, size_t off) {
    size_t k = off;
    while (k < size && img[k]) k++;
    while (k < size && !img[k]) k++;
    return k - off - 1;
}

int lang_apply(const char *table, const lang_letters *letters, uint8_t *img, size_t size, uint32_t base,
               char *name, size_t name_cap, lang_report report, void *ctx) {
    enum { MAX_DONE = 8192 };
    static uint32_t done[MAX_DONE];   /* direcciones ya escritas, para avisar de repetidas */
    int ndone = 0, applied = 0, line = 0;
    uint8_t buf[1024];
    char text[1024];
    if (name && name_cap) name[0] = 0;
    for (const char *s = table; *s;) {
        const char *eol = strchr(s, '\n');
        const char *end = eol ? eol : s + strlen(s);
        line++;
        size_t len = (size_t)(end - s);
        if (len && s[len - 1] == '\r') len--;
        const char *next = eol ? eol + 1 : end;
        if (!len || *s == '#') { s = next; continue; }

        const char *eq = memchr(s, '=', len);
        if (!eq || eq == s || eq[-1] != ' ' || (size_t)(end - eq) > sizeof text) {
            report(ctx, line, 0, LANG_BAD_LINE, 0, 0); s = next; continue;
        }
        size_t tl = len - (size_t)(eq + 1 - s);
        const char *t = eq + 1;
        if (tl && *t == ' ') { t++; tl--; }
        memcpy(text, t, tl);
        text[tl] = 0;

        if (!strncmp(s, "nombre ", 7)) {
            if (name && name_cap) { strncpy(name, text, name_cap - 1); name[name_cap - 1] = 0; }
            s = next; continue;
        }
        char *after;
        const uint32_t addr = (uint32_t)strtoul(s, &after, 16);
        if (after != eq - 1) { report(ctx, line, 0, LANG_BAD_LINE, 0, 0); s = next; continue; }
        /* tiene que ser el comienzo de una frase: dentro de la imagen y tras un cero o un byte de control
         * de otro dato (p. ej. «01» justo antes de チュートリアル), que no se toca */
        const size_t off = addr - base;
        if (addr < base || off >= size || img[off] < 0x20 || (off && img[off - 1] >= 0x20)) {
            report(ctx, line, addr, LANG_BAD_ADDRESS, 0, 0); s = next; continue;
        }
        int repeated = 0;
        for (int i = 0; i < ndone; i++) repeated |= done[i] == addr;
        if (repeated) { report(ctx, line, addr, LANG_REPEATED, 0, 0); s = next; continue; }

        uint32_t bad = 0;
        const int n = lang_encode(text, letters, buf, sizeof buf, &bad);
        const size_t slot = lang_slot(img, size, off);
        if (n == -1) { report(ctx, line, addr, LANG_BAD_CHAR, bad, 0); s = next; continue; }
        if (n < 0 || (size_t)n > slot) {
            report(ctx, line, addr, LANG_TOO_LONG, n < 0 ? (uint32_t)sizeof buf : (uint32_t)n, (uint32_t)slot);
            s = next; continue;
        }
        /* la frase nueva, y ceros hasta donde acababa la original */
        size_t old = 0;
        while (img[off + old]) old++;
        memcpy(img + off, buf, (size_t)n);
        if ((size_t)n < old) memset(img + off + n, 0, old - (size_t)n);
        if (ndone < MAX_DONE) done[ndone++] = addr;
        applied++;
        s = next;
    }
    return applied;
}
