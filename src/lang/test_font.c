/* Prueba de src/lang/font.c.
 *
 *   test_font                      comprueba con una fuente inventada (ctest)
 *   test_font <in.raw> <out.raw>   compone una textura real volcada por scripts/fontraw.py
 *                                  (cabecera: ancho, alto en 2 bytes LE; 16 alfas; 16 grises; índices)
 */
#include "font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FALLA línea %d: %s\n", __LINE__, #c); fails++; } } while (0)

static int real(const char *in, const char *out) {
    FILE *f = fopen(in, "rb");
    if (!f) return 1;
    uint8_t hdr[36];
    if (fread(hdr, 1, 36, f) != 36) return 1;
    const int w = hdr[0] | hdr[1] << 8, h = hdr[2] | hdr[3] << 8;
    uint8_t *px = malloc((size_t)w * h);
    if (fread(px, 1, (size_t)w * h, f) != (size_t)w * h) return 1;
    fclose(f);
    lang_letters L;
    lang_letters_parse("A6 á\nA7 é\nA8 í\nA9 ó\nAA ú\nAB Á\nAC É\nAD Í\nAE Ó\nAF Ú\nB0 ñ\nB1 Ñ\nB2 ü\nB3 Ü\nB4 ¿\nB5 ¡\n", &L);
    const int small = strstr(in, "12dot") != NULL;   /* font12dot: casillas de 6 × 12 */
    const int n = lang_font_compose(px, w, h, small ? 6 : 8, small ? 12 : 16, hdr + 4, hdr + 20, &L);
    printf("letras compuestas: %d\n", n);
    f = fopen(out, "wb");
    fwrite(hdr, 1, 36, f);
    fwrite(px, 1, (size_t)w * h, f);
    fclose(f);
    return n != L.n;
}

int main(int argc, char **argv) {
    if (argc == 3) return real(argv[1], argv[2]);

    /* fuente inventada: fondo 14 (transparente), cuerpo 15 (blanco), borde 10 (casi negro) */
    uint8_t alpha[16] = { 0 }, gray[16] = { 0 };
    alpha[15] = 255; gray[15] = 255;
    alpha[10] = 236; gray[10] = 12;
    enum { W = 512, H = 48 };
    static uint8_t px[W * H];
    memset(px, 14, sizeof px);
    /* un bloque de 4×6 en filas 6–11 de cada casilla de las filas 0 y 1, y uno de 2×2 arriba para «`», «.» y «~» */
    for (int row = 0; row < 2; row++)
        for (int col = 0; col < 64; col++)
            for (int y = 6; y < 12; y++)
                for (int x = 2; x < 6; x++) px[(row * 16 + y) * W + col * 8 + x] = 15;
    lang_letters L;
    CHECK(lang_letters_parse("A6 á\nA7 ñ\nA8 ¿\n", &L) == 3);
    CHECK(lang_font_compose(px, W, H, 8, 16, alpha, gray, &L) == 3);
    /* la casilla de A6 (fila 2, columna 0) tiene la letra y algo encima */
    int above = 0, letter = 0;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 8; x++) {
            const uint8_t p = px[(32 + y) * W + x];
            if (p == 15 && y < 6) above++;
            if (p == 15 && y >= 6) letter++;
        }
    CHECK(letter > 0 && above > 0);
    CHECK(lang_letters_parse("A6 ß\n", &L) == 1 && lang_font_compose(px, W, H, 8, 16, alpha, gray, &L) == -1);   /* sin receta */
    printf(fails ? "test_font: %d fallos\n" : "test_font: bien\n", fails);
    return fails != 0;
}
