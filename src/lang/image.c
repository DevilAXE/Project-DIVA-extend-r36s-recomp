#include "image.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Los estilos, medidos sobre las imágenes del juego. */
static const lang_image_style STYLES[] = {
    /* cabeceras de pantalla (menu_title_*): cian claro a gris azulado, sin borde, ~12 px de alto */
    { "cabecera", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 16, 0xDBFEFF, 0x9BB2B3, 0, 0 },
    /* ayudas de botones (menu_base_01: ○:決定 ×:戻る…): blanco a gris con borde oscuro de 1 px, ~11 px */
    { "boton", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 12, 0xF2FDFF, 0x909799, 0x3D3C48, 1, 0 },
    /* etiquetas diminutas de píxeles (POINT en las cabeceras): 5 px de alto, sin suavizado */
    { "mini", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 400, 8, 0xDBFEFF, 0xDBFEFF, 0, 0, 1 },
    /* las mismas letras de píxeles en blanco (SET de los botones), en azul oscuro (su copia apagada)
     * y en gris azulado (ACHIEVEMENT, que en el original es B9D5DA al 60 % de opacidad) */
    { "mini_blanco", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 400, 8, 0xFFFFFF, 0xFFFFFF, 0, 0, 1 },
    { "mini_sombra", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 400, 8, 0x040A3D, 0x040A3D, 0, 0, 1 },
    { "mini_gris", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 400, 8, 0x7E9099, 0x7E9099, 0, 0, 1 },
    /* objetos y ayudas pequeñas (【HELP】…, SET, menu_help_*): blanco arriba, gris abajo, borde gris oscuro, ~7 px */
    { "ayuda", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 10, 0xF8FAFC, 0xB4B3B4, 0x3F4749, 1, 0 },
    /* キャラチェンジ bajo los iconos de personaje: dorado o plateado con un borde muy oscuro */
    { "carta_oro", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 10, 0xFFF9BA, 0xCDB265, 0x2A2618, 1, 0 },
    { "carta_plata", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 10, 0xF8FAFC, 0xABADB0, 0x22262A, 1, 0 },
    /* las mismas en dos líneas más chicas (edit_base_04, donde abajo está el botón START) */
    { "carta_oro_c", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 9, 0xFFF9BA, 0xCDB265, 0x2A2618, 1, 0 },
    { "carta_plata_c", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 9, 0xF8FAFC, 0xABADB0, 0x22262A, 1, 0 },
    /* NO IMAGE de las miniaturas: blanco a gris claro con borde gris oscuro; 7 px (noimg), 10 px (grande), 6 px (chico) */
    { "noimg", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 10, 0xFFFFFF, 0xC9CCCD, 0x393939, 1, 0 },
    { "noimg_g", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 14, 0xFFFFFF, 0xC9CCCD, 0x393939, 1, 0 },
    { "noimg_c", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 8, 0xFFFFFF, 0xC9CCCD, 0x393939, 1, 0 },
    /* títulos de las pantallas de sistema (mtit_base_*): como «cabecera», un poco más chicos (~10 px) */
    { "titulo", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 14, 0xDFFAFC, 0x9BB2B3, 0, 0, 0 },
    /* cabecera de resultados (menu_result: リザルト): blanco verdoso arriba, azul claro abajo */
    { "titulo_res", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 14, 0xDCFBF8, 0x93B4F7, 0, 0, 0 },
    /* barras de botones de menu_result (✥:移動 ○:選択…): gris claro liso, letra fina, ~7 px */
    { "barra", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 400, 10, 0xDDDDDD, 0xDDDDDD, 0, 0, 0 },
    /* perfil del jugador (plst_base_01): etiquetas blancas, nombres de personaje blanco a celeste con
     * sombra azul oscura y «ユーザープロフィール / フレンド» verde con borde verde oscuro */
    { "etiqueta", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 12, 0xFFFFFF, 0xFFFFFF, 0, 0, 0 },
    { "nombre", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 13, 0xFFFFFF, 0xB4DBF5, 0x12193A, 1, 0 },
    { "verde", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 13, 0xB9E276, 0x9FCF4E, 0x0A5A10, 1, 0 },
    /* título grande de pv_rank_01 (クリアランク): blanco con la parte baja gris claro, sin borde, ~16 px */
    { "grande", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 22, 0xFFFFFF, 0xC2C2C3, 0, 0, 0 },
    /* modo edición (edit_base_04): lista blanca a celeste con borde azul, módulos A (dorado) y B (plateado),
     * pestañas blancas sobre azul marino, avisos grandes celestes con borde azul y pestañas grises chicas */
    { "lista", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 11, 0xFFFFFF, 0x75B1E3, 0x0066C4, 1, 0 },
    { "modulo_oro", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 10, 0xFFF8BE, 0xAF9225, 0x6B5501, 1, 0 },
    { "modulo_plata", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 10, 0xF2F3F5, 0x7A7D7F, 0x45484B, 1, 0 },
    { "pestana", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 11, 0xFFFFFF, 0xBDBCC2, 0, 0, 0 },
    { "aviso", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 16, 0xA5FAFF, 0x4DACE1, 0x0066C4, 1, 0 },
    { "gris_tab", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 10, 0xFFFFFF, 0x9EA0A2, 0, 0, 0 },
    /* listas de controles (menu_help_01/02: ○:選択 △:削除…): gris claro liso, ~8 px */
    { "ayuda_menu", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 11, 0xDDDDDD, 0xDDDDDD, 0, 0, 0 },
    /* gis sobre el pizarrón de rtmg_thum_02 (はちゅねのリズムゲーム講座) */
    { "gis", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 14, 0xB8C7BE, 0xB8C7BE, 0, 0, 0 },
    /* ventanas de resultados (result_win_*): etiquetas blancas, TOTAL SCORE rosa, TOTAL POINT naranja (~8 px) y el título EDIT PLAY */
    { "res_blanco", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 11, 0xFFFFFF, 0xE0E0E0, 0, 0, 0 },
    { "res_rosa", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 11, 0xE03D93, 0xFF8EC3, 0, 0, 0 },
    { "res_naranja", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 700, 11, 0xFFB709, 0xFFDE6E, 0, 0, 0 },
    { "res_titulo", "MPLUSRounded1c-Bold.ttf", "Rounded Mplus 1c", 400, 14, 0xFFFFFF, 0xFFFFFF, 0, 0, 0 },
};

uint8_t *lang_image_fit(const uint8_t *cov, int cw, int ch, int max_w, int *out_w) {
    int x0 = cw, x1 = -1;
    for (int j = 0; j < ch; j++)
        for (int k = 0; k < cw; k++)
            if (cov[j * cw + k]) { if (k < x0) x0 = k; if (k > x1) x1 = k; }
    const int ink = x1 >= x0 ? x1 - x0 + 1 : 1, w = max_w > 0 && ink > max_w ? max_w : ink;
    uint8_t *o = calloc((size_t)w * ch, 1);
    if (!o || x1 < x0) { *out_w = w; return o; }
    for (int j = 0; j < ch; j++)
        for (int k = 0; k < w; k++) {   /* cada columna nueva promedia las de la tinta que cubre */
            const int a = x0 + k * ink / w, b = x0 + ((k + 1) * ink + w - 1) / w;
            int sum = 0, n = 0;
            for (int s = a; s < b && s <= x1; s++, n++) sum += cov[j * cw + s];
            o[j * w + k] = (uint8_t)(n ? sum / n : 0);
        }
    *out_w = w;
    return o;
}

const lang_image_style *lang_image_style_find(const char *name) {
    for (size_t i = 0; i < sizeof STYLES / sizeof STYLES[0]; i++)
        if (!strcmp(STYLES[i].name, name)) return &STYLES[i];
    return NULL;
}

/* Copia el campo de `s` hasta `|` o fin de línea, sin espacios en los extremos. */
static const char *field(const char *s, const char *end, char *out, size_t cap) {
    while (s < end && *s == ' ') s++;
    const char *e = s;
    while (e < end && *e != '|') e++;
    const char *t = e;
    while (t > s && (t[-1] == ' ' || t[-1] == '\r')) t--;
    size_t n = (size_t)(t - s);
    if (n >= cap) n = cap - 1;
    memcpy(out, s, n);
    out[n] = 0;
    return e < end ? e + 1 : NULL;
}

int lang_images_parse(const char *text, lang_image_item *out, int max, void (*bad)(void *ctx, int line), void *ctx) {
    int n = 0, line = 0;
    for (const char *s = text; *s && n < max;) {
        const char *eol = strchr(s, '\n'), *end = eol ? eol : s + strlen(s);
        line++;
        if (*s != '#' && end > s && !(end - s == 1 && *s == '\r')) {
            lang_image_item *it = &out[n];
            char rect[64], at[32];
            const char *p = field(s, end, it->file, sizeof it->file);
            p = p ? field(p, end, rect, sizeof rect) : NULL;
            p = p ? field(p, end, at, sizeof at) : NULL;
            p = p ? field(p, end, it->style, sizeof it->style) : NULL;
            if (p) field(p, end, it->text, sizeof it->text);
            if (p && sscanf(rect, "%d,%d,%d,%d", &it->ex, &it->ey, &it->ew, &it->eh) == 4 &&
                sscanf(at, "%d,%d", &it->x, &it->base) == 2 && it->file[0] && lang_image_style_find(it->style)) {
                it->line = line;
                n++;
            } else if (bad) bad(ctx, line);
        }
        s = eol ? eol + 1 : end;
    }
    return n;
}

void lang_image_erase(uint8_t *rgba, int w, int h, int x, int y, int ew, int eh) {
    for (int r = y < 0 ? 0 : y; r < y + eh && r < h; r++) {
        /* cada fila se rellena con el píxel de justo a la derecha: transparente si el texto estaba sobre
         * nada, o el fondo (una franja horizontal, como la de «POINT») si no */
        uint8_t fill[4] = { 0 };
        if (x + ew < w) memcpy(fill, rgba + ((size_t)r * w + x + ew) * 4, 4);
        for (int k = x < 0 ? 0 : x; k < x + ew && k < w; k++) memcpy(rgba + ((size_t)r * w + k) * 4, fill, 4);
    }
}

/* Mezcla un color con alfa `a` (0–255) sobre el píxel (alfa premultiplicado no: RGBA normal). */
static void blend(uint8_t *p, uint32_t rgb, int a) {
    if (a <= 0) return;
    const int da = p[3], oa = a + da * (255 - a) / 255;
    if (!oa) return;
    const int c[3] = { (int)(rgb >> 16 & 255), (int)(rgb >> 8 & 255), (int)(rgb & 255) };
    for (int i = 0; i < 3; i++) p[i] = (uint8_t)((c[i] * a + p[i] * da * (255 - a) / 255) / oa);
    p[3] = (uint8_t)oa;
}

static uint32_t lerp(uint32_t a, uint32_t b, int t /* 0–256 */) {
    uint32_t o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        const int x = (int)(a >> sh & 255), y = (int)(b >> sh & 255);
        o |= (uint32_t)(x + (y - x) * t / 256) << sh;
    }
    return o;
}

void lang_image_draw(uint8_t *rgba, int w, int h, const uint8_t *cov, int cw, int ch, int x, int y, int base_row,
                     const lang_image_style *s) {
    /* el degradado va de la primera fila con tinta a la línea base */
    int top = -1;
    for (int j = 0; j < ch && top < 0; j++)
        for (int k = 0; k < cw; k++)
            if (cov[j * cw + k] > 64) { top = j; break; }
    if (top < 0) top = 0;
    const int span = base_row - top > 0 ? base_row - top : 1;
    const int r = s->edge_w;
    if (r > 0)   /* el borde: la cobertura más alta en un radio r, debajo de la letra */
        for (int j = -r; j < ch + r; j++)
            for (int k = -r; k < cw + r; k++) {
                int m = 0;
                for (int dj = -r; dj <= r; dj++)
                    for (int dk = -r; dk <= r; dk++) {
                        const int jj = j + dj, kk = k + dk;
                        if (jj >= 0 && jj < ch && kk >= 0 && kk < cw && dj * dj + dk * dk <= r * r + r && cov[jj * cw + kk] > m) m = cov[jj * cw + kk];
                    }
                const int X = x + k, Y = y + j;
                if (m && X >= 0 && X < w && Y >= 0 && Y < h) blend(rgba + ((size_t)Y * w + X) * 4, s->edge, m);
            }
    for (int j = 0; j < ch; j++) {
        const int t = j <= top ? 0 : j >= base_row ? 256 : (j - top) * 256 / span;
        const uint32_t c = lerp(s->top, s->bottom, t);
        for (int k = 0; k < cw; k++) {
            const int X = x + k, Y = y + j;
            if (cov[j * cw + k] && X >= 0 && X < w && Y >= 0 && Y < h) blend(rgba + ((size_t)Y * w + X) * 4, c, cov[j * cw + k]);
        }
    }
}

char *lang_layout_widen(const char *txt, size_t n, const int (*texts)[3], int ntexts, size_t *out_n) {
    char *o = malloc(n + 64 * (size_t)(n / 8 + 1)), *w = o;   /* cada línea crece como mucho unas cifras */
    if (!o) return NULL;
    for (size_t i = 0; i < n;) {
        size_t e = i;
        while (e < n && txt[e] != '\n') e++;
        size_t body = e;   /* sin el \r final */
        if (body > i && txt[body - 1] == '\r') body--;
        char line[256], name[128];
        int x, y, rw, rh, used = 0;
        const size_t len = body - i < sizeof line - 1 ? body - i : sizeof line - 1;
        memcpy(line, txt + i, len);
        line[len] = 0;
        if (sscanf(line, "%127s %d %d %d %d %n", name, &x, &y, &rw, &rh, &used) == 5 && used == (int)len) {
            int right = x + rw;
            for (int t = 0; t < ntexts; t++)
                if (texts[t][0] >= x && texts[t][0] < x + rw && texts[t][1] >= y && texts[t][1] < y + rh && texts[t][2] > right)
                    right = texts[t][2];
            w += sprintf(w, "%s %d %d %d %d", name, x, y, right - x, rh);
        } else {
            memcpy(w, txt + i, body - i);
            w += body - i;
        }
        memcpy(w, txt + body, e - body + (e < n));   /* el \r\n o \n original */
        w += e - body + (e < n);
        i = e + 1;
    }
    *out_n = (size_t)(w - o);
    return o;
}
