#include "font.h"

#include <stdlib.h>
#include <string.h>

enum { MW = 8, MH = 16 };          /* la casilla más grande (font01: 8 × 16; font12dot: 6 × 12) */
typedef uint8_t cell[MH][MW];

/* Estado de la textura que se está componiendo. */
typedef struct {
    uint8_t *px;
    int w, h, cw, ch;                /* textura y casilla de medio ancho */
    const uint8_t *alpha, *gray;
    uint8_t bg;                      /* el índice transparente del fondo de las casillas */
} tex;

/* Casilla de un byte de medio ancho en la cuadrícula de font.txt, o 0 si no tiene. */
static int cell_pos(const tex *t, int b, int *x, int *y) {
    int row, col;
    if (b >= 0x21 && b <= 0x60) { row = 0; col = b - 0x21; }
    else if (b >= 0x61 && b <= 0x7E) { row = 1; col = b - 0x61; }
    else if (b >= 0xA1 && b <= 0xA5) { row = 1; col = 30 + b - 0xA1; }
    else if (b >= 0xA6 && b <= 0xDF) { row = 2; col = b - 0xA6; }
    else return 0;
    *x = col * t->cw;
    *y = row * t->ch;
    return 1;
}

static void clear(const tex *t, cell c) { memset(c, t->bg, sizeof(cell)); }

static void get(const tex *t, int b, cell c) {
    int x, y;
    clear(t, c);
    cell_pos(t, b, &x, &y);
    for (int r = 0; r < t->ch; r++) memcpy(c[r], t->px + (size_t)(y + r) * t->w + x, (size_t)t->cw);
}

static void put(tex *t, int b, const cell c) {
    int x, y;
    cell_pos(t, b, &x, &y);
    for (int r = 0; r < t->ch; r++) memcpy(t->px + (size_t)(y + r) * t->w + x, c[r], (size_t)t->cw);
}

/* Cuánta «tinta» tiene un índice: primero el alfa, después el brillo (cuerpo blanco sobre borde negro). */
static int rank(const tex *t, uint8_t p) { return t->alpha[p] * 4 + t->gray[p] / 64; }
static int ink(const tex *t, uint8_t p) { return t->alpha[p] > 0; }
static int body(const tex *t, uint8_t p) { return t->alpha[p] >= 200 && t->gray[p] >= 128; }

static int bbox(const tex *t, const cell c, int *x0, int *y0, int *x1, int *y1) {
    *x0 = t->cw; *y0 = t->ch; *x1 = -1; *y1 = -1;
    for (int r = 0; r < t->ch; r++)
        for (int k = 0; k < t->cw; k++)
            if (ink(t, c[r][k])) {
                if (k < *x0) *x0 = k;
                if (k > *x1) *x1 = k;
                if (r < *y0) *y0 = r;
                if (r > *y1) *y1 = r;
            }
    return *x1 >= 0;
}

/* Pone `src` (w × h, filas de MW) en `dst` en (dx, dy), quedándose en cada píxel con el de más tinta. */
static void merge(const tex *t, cell dst, const uint8_t *src, int w, int h, int dx, int dy) {
    for (int r = 0; r < h; r++)
        for (int k = 0; k < w; k++) {
            const int y = dy + r, x = dx + k;
            const uint8_t p = src[r * MW + k];
            if (y < 0 || y >= t->ch || x < 0 || x >= t->cw || !ink(t, p)) continue;
            if (rank(t, p) > rank(t, dst[y][x])) dst[y][x] = p;
        }
}

static void rot180(const tex *t, cell c) {
    cell o;
    clear(t, o);
    for (int r = 0; r < t->ch; r++)
        for (int k = 0; k < t->cw; k++) o[t->ch - 1 - r][t->cw - 1 - k] = c[r][k];
    memcpy(c, o, sizeof(cell));
}

static int has_body(const tex *t, const uint8_t *row) {
    for (int k = 0; k < t->cw; k++) if (body(t, row[k])) return 1;
    return 0;
}

/* Quita `n` filas de la letra para hacer sitio arriba: cada vez, la fila del tramo central que más
 * se parece a la de encima (en las rectas verticales sobran filas iguales). */
static void squash(const tex *t, cell c, int n) {
    for (; n > 0; n--) {
        int x0, y0, x1, y1;
        if (!bbox(t, c, &x0, &y0, &x1, &y1) || y1 - y0 < t->ch / 2) return;
        int best = -1, best_d = MW + 1;
        for (int r = y0 + 3; r <= y1 - 3; r++) {
            int d = 0;
            for (int k = 0; k < t->cw; k++) d += c[r][k] != c[r - 1][k];
            if (d < best_d) { best_d = d; best = r; }
        }
        if (best < 0) return;
        memmove(c[1], c[0], (size_t)best * MW);   /* lo de encima de la fila quitada baja una */
        memset(c[0], t->bg, MW);
    }
}

/* La «i» sin su punto: se borra lo que hay encima del palo, y la fila de borde que queda encima del
 * palo se copia de la de debajo (el borde inferior). */
static void dotless(const tex *t, cell c) {
    int r = 0;
    while (r < t->ch && !has_body(t, c[r])) r++;              /* el punto */
    while (r < t->ch && has_body(t, c[r])) r++;
    while (r < t->ch && !has_body(t, c[r])) r++;              /* el palo empieza en r */
    int e = r;
    while (e + 1 < t->ch && has_body(t, c[e + 1])) e++;       /* y acaba en e */
    if (r >= t->ch || r < 2) return;
    for (int k = 0; k < r - 1; k++) memset(c[k], t->bg, MW);
    if (e + 1 < t->ch) memcpy(c[r - 1], c[e + 1], MW);
}

/* Una marca (acento, tilde, diéresis), recortada. */
typedef struct { uint8_t px[MH][MW]; int w, h; } mark;

static int cut(const tex *t, const cell c, mark *m) {
    int x0, y0, x1, y1;
    memset(m->px, t->bg, sizeof m->px);
    if (!bbox(t, c, &x0, &y0, &x1, &y1)) return 0;
    m->w = x1 - x0 + 1;
    m->h = y1 - y0 + 1;
    for (int r = 0; r < m->h; r++) memcpy(m->px[r], &c[y0 + r][x0], (size_t)m->w);
    return 1;
}

/* Una marca dibujada a mano: `rows` con «#» donde va el cuerpo; el borde se añade alrededor con los
 * índices de borde de la paleta (el oscuro opaco al lado del cuerpo, el semitransparente en diagonal),
 * como el de las letras de la fuente. */
static void drawn(const tex *t, const char *const rows[], int n, mark *m) {
    int fill = 0, edge = 0, soft = 0;
    for (int i = 1; i < 16; i++) {
        if (rank(t, (uint8_t)i) > rank(t, (uint8_t)fill)) fill = i;
        if (t->gray[i] < 64 && t->alpha[i] > t->alpha[edge]) edge = i;
    }
    for (int i = 1; i < 16; i++)   /* el borde suave: oscuro, con el alfa más cercano a la mitad */
        if (t->gray[i] < 64 && t->alpha[i] && (!soft || abs(t->alpha[i] - 128) < abs(t->alpha[soft] - 128))) soft = i;
    m->w = (int)strlen(rows[0]) + 2;
    m->h = n + 2;
    memset(m->px, t->bg, sizeof m->px);
    for (int r = 0; r < n; r++)
        for (int k = 0; rows[r][k]; k++) {
            if (rows[r][k] != '#') continue;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    uint8_t *p = &m->px[r + 1 + dy][k + 1 + dx];
                    const uint8_t want = (uint8_t)(dx && dy ? soft : edge);
                    if (*p == t->bg || (rank(t, want) > rank(t, *p) && *p != fill)) *p = want;
                }
        }
    for (int r = 0; r < n; r++)
        for (int k = 0; rows[r][k]; k++)
            if (rows[r][k] == '#') m->px[r + 1][k + 1] = (uint8_t)fill;
}

/* Pone la marca centrada sobre la letra: su última fila (el borde) sobre la primera de la letra.
 * Si no cabe, la letra se aplasta lo justo. */
static void accent(const tex *t, cell c, const mark *m) {
    int x0, y0, x1, y1;
    if (!bbox(t, c, &x0, &y0, &x1, &y1)) return;
    const int need = m->h - 1 - y0;
    if (need > 0) { squash(t, c, need); bbox(t, c, &x0, &y0, &x1, &y1); }
    const int dx = (x0 + x1 + 1 - m->w) / 2, dy = y0 - m->h + 1;
    merge(t, c, &m->px[0][0], m->w, m->h, dx, dy);
}

enum { ACUTE = 1, TILDE, DIAER, ROT, DOTLESS = 0x10 };
static const struct { uint32_t cp; char base; int how; } RECIPES[] = {
    { 0xE1, 'a', ACUTE }, { 0xE9, 'e', ACUTE }, { 0xED, 'i', ACUTE | DOTLESS }, { 0xF3, 'o', ACUTE }, { 0xFA, 'u', ACUTE },
    { 0xC1, 'A', ACUTE }, { 0xC9, 'E', ACUTE }, { 0xCD, 'I', ACUTE }, { 0xD3, 'O', ACUTE }, { 0xDA, 'U', ACUTE },
    { 0xF1, 'n', TILDE }, { 0xD1, 'N', TILDE }, { 0xFC, 'u', DIAER }, { 0xDC, 'U', DIAER },
    { 0xBF, '?', ROT }, { 0xA1, '!', ROT },
};

int lang_font_compose(uint8_t *px, int w, int h, int cw, int ch, const uint8_t alpha[16], const uint8_t gray[16],
                      const lang_letters *letters) {
    tex t = { px, w, h, cw, ch, alpha, gray, 0 };
    if (cw < 4 || cw > MW || ch < 8 || ch > MH || w < 64 * cw || h < 3 * ch) return 0;
    t.bg = px[(size_t)ch * w + 40 * cw];   /* la casilla 40 de la fila 1 está vacía (un espacio en font.txt) */

    /* las marcas: el acento, un trazo diagonal dibujado («`» es una raya en estas fuentes); la tilde,
     * «~»; la diéresis, dos «.» juntos */
    cell c;
    mark acute, tilde, dot, diaer;
    static const char *const ACUTE_ROWS[] = { ".#", "#." };
    static const char *const TILDE_ROWS[] = { ".#.#", "#.#." }, *const DIAER_ROWS[] = { "#.#" };
    drawn(&t, ACUTE_ROWS, 2, &acute);
    get(&t, '~', c); cut(&t, c, &tilde);
    get(&t, '.', c); cut(&t, c, &dot);
    if (cw < 8) {   /* en font12dot «~» también es una raya y el punto queda bajo: se dibujan */
        drawn(&t, TILDE_ROWS, 2, &tilde);
        drawn(&t, DIAER_ROWS, 1, &diaer);
    } else {
        cell d;
        clear(&t, d);
        const int w2 = dot.w * 2 - 1 > cw ? cw : dot.w * 2 - 1;
        merge(&t, d, &dot.px[0][0], dot.w, dot.h, 0, 0);
        merge(&t, d, &dot.px[0][0], dot.w, dot.h, w2 - dot.w, 0);
        memset(&diaer, t.bg, sizeof diaer);
        diaer.w = w2;
        diaer.h = dot.h;
        for (int r = 0; r < diaer.h; r++) memcpy(diaer.px[r], d[r], (size_t)w2);
    }

    int done = 0;
    for (int i = 0; i < letters->n; i++) {
        int k = 0;
        while (k < (int)(sizeof RECIPES / sizeof RECIPES[0]) && RECIPES[k].cp != letters->cp[i]) k++;
        if (k == (int)(sizeof RECIPES / sizeof RECIPES[0])) return -(1 + i);
        get(&t, RECIPES[k].base, c);
        if (RECIPES[k].how & DOTLESS) dotless(&t, c);
        switch (RECIPES[k].how & 0xF) {
        case ACUTE: accent(&t, c, &acute); break;
        case TILDE: accent(&t, c, &tilde); break;
        case DIAER: accent(&t, c, &diaer); break;
        case ROT: rot180(&t, c); break;
        }
        put(&t, letters->byte[i], c);
        done++;
    }
    return done;
}
