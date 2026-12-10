/* Traducciones del juego: escribe cada frase traducida en el hueco de la japonesa, dentro de una
 * copia de la imagen del EBOOT. C puro (sin Win32), para el launcher de Windows y para Android.
 *
 * lang/<código>.txt, en UTF-8:
 *
 *   nombre = Español (México)
 *   08BF4918 = Módulo (Miku)
 *
 * La dirección es la de la frase original en el EBOOT japonés (NPJH50465 v1.01), así que el
 * repositorio no lleva ni una palabra del juego. «\n» es un salto de línea. Tras «=» se salta
 * un espacio; los demás se conservan.
 *
 * lang/letras.txt, común a todos los idiomas: «A1 á» por línea. Cada letra que la fuente japonesa
 * no tiene se escribe con el byte de un kana de medio ancho, que el juego no muestra, y la fuente
 * se redibuja con esa letra en su casilla (fase B3.2). Un byte que cambia de letra cambia la fuente:
 * añade letras solo al final. */
#ifndef DIVAEX_LANG_H
#define DIVAEX_LANG_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t cp[96];     /* letra (Unicode) */
    uint8_t byte[96];    /* su byte, de 0xA1 a 0xDF */
    int n;
} lang_letters;

enum lang_problem {
    LANG_BAD_LINE,       /* no es «dirección = texto» ni «nombre = …» */
    LANG_BAD_ADDRESS,    /* fuera de la imagen, o no es el comienzo de una frase (tras un cero o un byte < 0x20) */
    LANG_REPEATED,       /* la misma dirección dos veces */
    LANG_BAD_CHAR,       /* una letra sin byte: falta en letras.txt o en Shift-JIS */
    LANG_TOO_LONG,       /* no cabe en el hueco de la original */
};

/* Un problema en la línea `line` (desde 1). `a` y `b` dependen del tipo: la letra en LANG_BAD_CHAR,
 * los bytes que hacen falta y los que hay en LANG_TOO_LONG. */
typedef void (*lang_report)(void *ctx, int line, uint32_t addr, enum lang_problem p, uint32_t a, uint32_t b);

/* Lee letras.txt. Devuelve cuántas letras o -1 si una línea está mal. */
int lang_letters_parse(const char *text, lang_letters *out);

/* Pasa una frase de UTF-8 a los bytes del juego: ASCII tal cual, letras.txt y símbolos de
 * Shift-JIS (○ × △ □ ★ ♪ …). Devuelve los bytes, o -1 con *bad = la letra sin byte, o -2 si no
 * cabe en `cap`. No escribe el cero final. */
int lang_encode(const char *utf8, const lang_letters *letters, uint8_t *out, size_t cap, uint32_t *bad);

/* Aplica una tabla a la imagen `img` (`size` bytes, cargada en `base`). Las frases con problemas se
 * informan y se saltan. Devuelve cuántas se escribieron. Si `name` no es NULL, copia ahí el
 * «nombre = …» (hasta `name_cap` bytes). */
int lang_apply(const char *table, const lang_letters *letters, uint8_t *img, size_t size, uint32_t base,
               char *name, size_t name_cap, lang_report report, void *ctx);

/* El hueco de la frase en `off`: sus bytes más los ceros que la siguen, sin contar el cero final. */
size_t lang_slot(const uint8_t *img, size_t size, size_t off);

#endif
