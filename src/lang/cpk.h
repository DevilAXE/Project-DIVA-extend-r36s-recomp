/* CPK de CRIWARE: leer un archivo por su nombre y escribir una copia con archivos sustituidos.
 *
 * Los sustitutos se añaden al final (alineados como el resto) y se corrige su fila de la tabla TOC
 * (FileOffset, FileSize, ExtractSize). El juego busca los archivos por el TOC, así que el ITOC y lo
 * demás se dejan como están (probado con Diva2ExData.cpk). C puro, con stdio. */
#ifndef DIVAEX_LANG_CPK_H
#define DIVAEX_LANG_CPK_H

#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint64_t toc_off;     /* la tabla TOC empieza en toc_off + 0x10 */
    uint64_t base;        /* FileOffset cuenta desde aquí */
    uint32_t align;
    uint8_t *toc;         /* la tabla, ya descifrada */
    uint32_t toc_len;
    int encrypted;
} cpk;

typedef struct {
    uint64_t offset;      /* en el archivo */
    uint32_t size, extract;
    uint32_t at[3];       /* dónde están FileOffset, FileSize y ExtractSize dentro de la tabla */
    uint8_t type[3];
} cpk_entry;

/* Lee la cabecera y el TOC. Devuelve 1 si es un CPK con TOC. */
int cpk_open(FILE *f, cpk *c);
void cpk_close(cpk *c);
/* Busca un archivo («dir/nombre» o «nombre»). Devuelve 1 si está. */
int cpk_find(const cpk *c, const char *name, cpk_entry *e);
/* Lee el archivo tal cual está guardado (`e->size` bytes; comprimido si size != extract). */
uint8_t *cpk_read(FILE *f, const cpk_entry *e);
/* En `f` (una copia del CPK abierta en lectura y escritura): añade `data` al final y apunta su fila del
 * TOC en memoria hacia allí. Después, cpk_write_toc. */
int cpk_replace(FILE *f, cpk *c, const char *name, const uint8_t *data, uint32_t len);
int cpk_write_toc(FILE *f, const cpk *c);

#endif
