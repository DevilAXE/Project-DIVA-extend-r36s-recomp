/* Letras nuevas en la fuente del juego: font01.png y font12dot_01.png de Diva2ExData.cpk.
 *
 * Las dos texturas tienen la misma cuadrícula (la de font.txt), con los caracteres de medio ancho en
 * casillas de 8 × 16 px en font01 y de 6 × 12 en font12dot_01. Fila 0: «!» a «`»; fila 1: «a» a «~» y ｡｢｣､･; fila 2: los kana de
 * medio ancho ｦ (A6) a ﾟ (DF). Cada letra de letras.txt se compone a partir de las de la propia
 * fuente (vocal + acento sacado de «`», n + «~», u + ﾞ, «?» y «!» girados) y se dibuja en la
 * casilla de su byte, así conserva el estilo de cada textura.
 *
 * Trabaja con índices de la paleta (un byte por píxel), sin decodificar PNG: eso lo hace quien llama. */
#ifndef DIVAEX_LANG_FONT_H
#define DIVAEX_LANG_FONT_H

#include <stdint.h>

#include "lang.h"

/* `px`: la textura, `w` × `h` índices; `cw` × `ch`: su casilla de medio ancho. `alpha` y `gray`: alfa
 * y gris de cada índice de la paleta (16 entradas). Devuelve cuántas letras dibujó, 0 si la textura
 * no tiene esa forma, o -(1 + i) si no sabe componer la letra i. */
int lang_font_compose(uint8_t *px, int w, int h, int cw, int ch, const uint8_t alpha[16], const uint8_t gray[16],
                      const lang_letters *letters);

#endif
