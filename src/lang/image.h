/* Imágenes con texto del juego (B3.5): se borra el texto japonés de un rectángulo y se escribe el
 * traducido con una fuente libre (fonts/, M PLUS Rounded 1c, OFL).
 *
 * lang/<código>_imagenes.txt, en UTF-8, una línea por texto:
 *
 *   menu_title_home.png | 56,24,200,18 | 57,39 | cabecera | Inicio
 *
 * archivo en Diva2ExData.cpk | rectángulo que se deja transparente (x,y,ancho,alto) | dónde empieza el
 * texto y su línea base (x,y) | estilo (ver lang_image_style) | texto.
 *
 * Quien llama rasteriza el texto (en Windows, GDI): este módulo solo compone, así sirve en Android. */
#ifndef DIVAEX_LANG_IMAGE_H
#define DIVAEX_LANG_IMAGE_H

#include <stdint.h>

typedef struct {
    const char *name;
    const char *font;          /* archivo en fonts/ */
    const char *face;          /* su nombre de familia (el de dentro del .ttf, no el del archivo) */
    int weight, px;            /* peso (400 normal, 700 negrita) y tamaño del em en píxeles */
    uint32_t top, bottom;      /* color (0xRRGGBB) arriba y abajo: degradado vertical sobre la letra */
    uint32_t edge;             /* color del borde */
    int edge_w;                /* grosor del borde en píxeles (0: sin borde) */
    int sharp;                 /* 1: sin suavizado, para las letras de píxeles diminutas (POINT) */
} lang_image_style;

typedef struct {
    char file[64];
    int ex, ey, ew, eh;        /* lo que se borra */
    int x, base;               /* inicio del texto y su línea base */
    char style[24];
    char text[256];
    int line;
} lang_image_item;

const lang_image_style *lang_image_style_find(const char *name);

/* Lee la descripción. Devuelve cuántas líneas leyó (hasta `max`); las mal escritas se informan con
 * `bad(ctx, línea)` y se saltan. */
int lang_images_parse(const char *text, lang_image_item *out, int max, void (*bad)(void *ctx, int line), void *ctx);

/* El texto rasterizado recortado a su tinta y, si es más ancho que `max_w`, estrechado en horizontal
 * hasta caber. Devuelve un búfer nuevo de `*out_w` × `ch` (libera con free). */
uint8_t *lang_image_fit(const uint8_t *cov, int cw, int ch, int max_w, int *out_w);

/* Borra un rectángulo de una imagen RGBA: cada fila toma el píxel de justo a su derecha (transparente
 * fuera de la imagen), así se conserva un fondo de franjas horizontales. */
void lang_image_erase(uint8_t *rgba, int w, int h, int x, int y, int ew, int eh);

/* Pone un texto ya rasterizado (`cov`: cobertura 0–255, `cw` × `ch`) con su esquina en (x, y) y
 * su línea base en la fila `base_row` de `cov`, con el degradado y el borde del estilo. */
void lang_image_draw(uint8_t *rgba, int w, int h, const uint8_t *cov, int cw, int ch, int x, int y, int base_row,
                     const lang_image_style *s);

/* El índice de una hoja (<imagen>_log.txt: líneas «pieza x y ancho alto») con las piezas ensanchadas
 * para que quepan los textos dibujados: una pieza que contiene el punto (x, y) de un texto crece hasta
 * su borde derecho `right` (cada texto: x, y, right). El juego recorta cada pieza a su rectángulo, así
 * que sin esto el texto traducido sale cortado. Devuelve un búfer nuevo de `*out_n` bytes. */
char *lang_layout_widen(const char *txt, size_t n, const int (*texts)[3], int ntexts, size_t *out_n);

#endif
