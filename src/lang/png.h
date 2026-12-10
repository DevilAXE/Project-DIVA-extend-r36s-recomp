/* PNG indexados (los de la fuente y las imágenes del juego): leerlos a un índice por píxel y volver
 * a escribirlos con los mismos fragmentos (cabecera, paleta, transparencia) y los píxeles nuevos.
 * El nuevo va sin comprimir (bloques «stored» de zlib), que el juego acepta: así no hace falta un
 * compresor. C puro. */
#ifndef DIVAEX_LANG_PNG_H
#define DIVAEX_LANG_PNG_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int w, h, bits;           /* bits por píxel: 1, 2, 4 u 8 (tipo 3, indexado) */
    uint8_t alpha[256], gray[256];
    uint8_t *px;              /* w × h índices */
} png_indexed;

/* Lee un PNG indexado sin entrelazar. Devuelve 1 si salió bien (libera con png_free). */
int png_read(const uint8_t *png, size_t n, png_indexed *out);
void png_free(png_indexed *p);
/* El PNG `orig` con los píxeles de `p` (mismo tamaño y bits). Devuelve el tamaño, o 0. Libera con free. */
size_t png_rewrite(const uint8_t *orig, size_t n, const png_indexed *p, uint8_t **out);

/* Cualquier PNG de 8 bits por canal (o indexado) sin entrelazar, como RGBA (w × h × 4 bytes; libera con free). */
uint8_t *png_read_rgba(const uint8_t *png, size_t n, int *w, int *h);
/* Un PNG RGBA de 8 bits sin comprimir. Devuelve el tamaño, o 0. Libera con free. El juego lo acepta
 * en lugar de los indexados (probado con menu_title_home.png). */
size_t png_write_rgba(const uint8_t *rgba, int w, int h, uint8_t **out);

/* inflate de zlib (RFC 1950/1951). Devuelve los bytes escritos o -1. */
long zlib_inflate(const uint8_t *in, size_t n, uint8_t *out, size_t cap);

#endif
