/* Prueba de src/lang/png.c y src/lang/cpk.c.
 *
 *   test_png                            PNG pequeño con los cinco filtros (ctest)
 *   test_png <in.png> <out.raw>         lee un PNG real y lo vuelca como scripts/fontraw.py, para comparar
 *   test_png --cpk <archivo.cpk> <nombre> <out>   saca un archivo de un CPK
 */
#include "cpk.h"
#include "image.h"
#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FALLA línea %d: %s\n", __LINE__, #c); fails++; } } while (0)

/* 9 × 5, 4 bits, filtro y % 5 en cada fila, zlib nivel 9 (hecho con Python); píxel (x, y) = (3x + 5y) % 16 */
static const unsigned char TINY[] = { 137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,9,0,0,0,5,4,3,0,0,0,101,125,219,88,0,0,0,48,80,76,84,69,0,0,0,17,17,17,34,34,34,51,51,51,68,68,68,85,85,85,102,102,102,119,119,119,136,136,136,153,153,153,170,170,170,187,187,187,204,204,204,221,221,221,238,238,238,255,255,255,123,16,24,10,0,0,0,16,116,82,78,83,0,16,32,48,64,80,96,112,128,144,160,176,192,208,224,240,84,224,168,200,0,0,0,38,73,68,65,84,120,218,99,96,206,60,175,218,192,24,145,22,150,22,198,20,234,26,26,26,192,60,231,94,156,95,24,75,104,154,107,90,0,0,140,222,9,129,229,7,113,150,0,0,0,0,73,69,78,68,174,66,96,130 };

static uint8_t *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*n);
    if (b && fread(b, 1, *n, f) != *n) { free(b); b = NULL; }
    fclose(f);
    return b;
}

int main(int argc, char **argv) {
    if (argc == 5 && !strcmp(argv[1], "--cpk")) {
        FILE *f = fopen(argv[2], "rb");
        cpk c;
        cpk_entry e;
        if (!f || !cpk_open(f, &c) || !cpk_find(&c, argv[3], &e)) { printf("no está\n"); return 1; }
        uint8_t *b = cpk_read(f, &e);
        FILE *o = fopen(argv[4], "wb");
        fwrite(b, 1, e.size, o);
        fclose(o);
        printf("%s: %u bytes en 0x%llX\n", argv[3], e.size, (unsigned long long)e.offset);
        return 0;
    }
    if (argc == 3) {
        size_t n;
        uint8_t *b = slurp(argv[1], &n);
        png_indexed p;
        if (!b || !png_read(b, n, &p)) { printf("no se pudo leer\n"); return 1; }
        FILE *o = fopen(argv[2], "wb");
        const uint8_t hdr[4] = { (uint8_t)p.w, (uint8_t)(p.w >> 8), (uint8_t)p.h, (uint8_t)(p.h >> 8) };
        fwrite(hdr, 1, 4, o);
        fwrite(p.alpha, 1, 16, o);
        fwrite(p.gray, 1, 16, o);
        fwrite(p.px, 1, (size_t)p.w * p.h, o);
        fclose(o);
        return 0;
    }

    png_indexed p;
    CHECK(png_read(TINY, sizeof TINY, &p));
    CHECK(p.w == 9 && p.h == 5 && p.bits == 4 && p.alpha[3] == 48 && p.gray[15] == 255);
    int good = 1;
    for (int y = 0; y < 5; y++)
        for (int x = 0; x < 9; x++) good &= p.px[y * 9 + x] == (3 * x + 5 * y) % 16;
    CHECK(good);

    /* reescrito sin comprimir, se vuelve a leer igual */
    p.px[0] = 7;
    uint8_t *out;
    const size_t n = png_rewrite(TINY, sizeof TINY, &p, &out);
    png_indexed q;
    CHECK(n > 0 && png_read(out, n, &q));
    CHECK(q.w == 9 && q.h == 5 && q.bits == 4 && !memcmp(q.px, p.px, 45) && q.alpha[3] == 48);
    CHECK(png_read(TINY, sizeof TINY - 30, &q) == 0);   /* cortado */

    /* como RGBA: el píxel (1, 0) es el índice 3 → gris 51, alfa 48; y RGBA ida y vuelta */
    int w, h;
    uint8_t *rgba = png_read_rgba(TINY, sizeof TINY, &w, &h);
    CHECK(rgba && w == 9 && h == 5 && rgba[4] == 51 && rgba[7] == 48);
    uint8_t *png2;
    const size_t n2 = png_write_rgba(rgba, w, h, &png2);
    int w2, h2;
    uint8_t *back = n2 ? png_read_rgba(png2, n2, &w2, &h2) : NULL;
    CHECK(back && w2 == 9 && h2 == 5 && !memcmp(back, rgba, 9 * 5 * 4));

    /* el índice de una hoja: crece la pieza que contiene el texto, las demás líneas quedan igual */
    const char *log = "menu/menu_help_01.png\r\n512 * 128\r\n2\r\nhp01_a.png 0 0 40 11\r\nhp01_b.png 94 0 38 11\r\n";
    const int texts[2][3] = { { 2, 9, 71 }, { 96, 9, 120 } };   /* el segundo cabe: no cambia */
    size_t ln;
    char *widened = lang_layout_widen(log, strlen(log), texts, 2, &ln);
    const char *want = "menu/menu_help_01.png\r\n512 * 128\r\n2\r\nhp01_a.png 0 0 71 11\r\nhp01_b.png 94 0 38 11\r\n";
    CHECK(widened && ln == strlen(want) && !memcmp(widened, want, ln));
    printf(fails ? "test_png: %d fallos\n" : "test_png: bien\n", fails);
    return fails != 0;
}
