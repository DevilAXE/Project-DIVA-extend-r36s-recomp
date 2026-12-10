/* Contenido descargable (DLC) que importa DIVA extend: ms0:/PSP/GAME/ULJM05681/<A–L>/<NNN>.EDAT.
 *
 * Los .EDAT que circulan son CPK de CRIWARE sin cifrar. Cada uno lleva dentro su categoría y
 * número en "00_attest.txt" ("C\r\n019") y su nombre en "01_name.txt" (Shift-JIS). El juego
 * acepta un archivo movido a otro número si se reescribe ese número (comprobado: docs/progreso.md).
 *
 * Sin dependencias de Windows: lo usan el launcher y, más adelante, Android. */
#ifndef DIVAEX_DLC_H
#define DIVAEX_DLC_H

#include <stddef.h>
#include <stdint.h>

/* Lee n bytes desde la posición at del archivo; devuelve cuántos leyó. */
typedef size_t (*dlc_reader)(void *ctx, uint64_t at, void *buf, size_t n);

typedef struct {
    char category;        /* 'A'..'L' (B canciones, C módulos, D audio de canciones, E–H cuarto) */
    int number;           /* el que lleva escrito; extend solo lee 0..dlc_capacity(category)-1 */
    char name[64];        /* 01_name.txt tal cual (Shift-JIS), sin saltos de línea finales */
    uint64_t number_at;   /* posición de sus 3 dígitos en el archivo, para renumerarlo */
} dlc_info;

/* Lee la información de un .EDAT. Devuelve 0 si es un CPK con un 00_attest válido; -1 si no.
 * La tabla del CPK puede estar al final del archivo: por eso lee con `read`, no de un búfer. */
int dlc_read(dlc_reader read, void *ctx, dlc_info *out);

/* Cuántos números revisa el juego en esa carpeta (tabla del EBOOT en 0x08C03F46); 0 si no existe. */
int dlc_capacity(char category);

/* Los 3 dígitos que hay que escribir en number_at para mover el archivo a `number`.
 * Devuelve 0, o -1 si ese número no cabe en la carpeta. */
int dlc_digits(char category, int number, char out[3]);

#endif
