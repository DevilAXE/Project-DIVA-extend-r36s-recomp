/* Biblioteca de DLC del launcher: los paquetes que trae el usuario y cuáles están activos.
 *
 *   game\data\dlc\<paquete>\<cat>\<archivo>.EDAT        lo que trajo el usuario (intacto salvo el número)
 *   game\data\ms\PSP\GAME\ULJM05681\<cat>\<NNN>.EDAT    lo activo: enlaces duros a la biblioteca
 *
 * El número solo tiene que ser único entre lo activo. Al activar algo cuyo número está ocupado
 * o fuera del cupo de su carpeta, se reescribe a uno libre (src/dlc). Una canción (B) y su
 * audio (D) del mismo paquete se mueven juntos. */
#ifndef DIVAEX_DLC_LIB_H
#define DIVAEX_DLC_LIB_H

#include <wchar.h>

#define DLC_LIB_MAX 2048

typedef struct {
    wchar_t pack[80];       /* carpeta del paquete en la biblioteca */
    wchar_t path[300];      /* el archivo en la biblioteca */
    char category;          /* 'A'..'L' */
    int number;             /* el que lleva escrito ahora */
    wchar_t name[64];       /* 01_name.txt, de Shift-JIS a UTF-16 */
    int enabled;            /* hay un enlace en la carpeta activa que es este archivo */
} dlc_item;

/* root: la carpeta del proyecto (la de CMakeLists.txt). */
void dlc_lib_init(const wchar_t *root);

/* Relee la biblioteca. Lo que haya en la carpeta activa sin estar en la biblioteca se adopta
 * como el paquete «Instalado antes» (se mueve, no se copia). Devuelve cuántos elementos hay. */
int dlc_lib_scan(void);

const dlc_item *dlc_lib_items(int *count);

/* Añade un paquete desde una carpeta o un .zip y activa lo que quepa. Escribe un resumen en
 * `msg`. Devuelve cuántos elementos nuevos añadió, o -1 si no pudo leer el origen. Puede tardar
 * (copia cientos de MB): llamarla fuera del hilo de la ventana. */
int dlc_lib_add(const wchar_t *source, wchar_t *msg, size_t msg_len);

/* Activa o desactiva el elemento i (y su pareja B/D). Devuelve 0, o -1 con la razón en `msg`. */
int dlc_lib_enable(int i, int on, wchar_t *msg, size_t msg_len);

/* Manda a la papelera un paquete entero (desactivándolo antes). */
int dlc_lib_remove_pack(const wchar_t *pack);

#endif
