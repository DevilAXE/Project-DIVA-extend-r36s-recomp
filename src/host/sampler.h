#pragma once
#include <stdio.h>
/* Perfilador por muestreo del host; solo se activa con DIVAEX_SAMPLE=1. */
void sampler_start(void);
void sampler_dump(const char *path);

/* Tiempo de CPU por hilo (con su nombre) entre cpu_mark() y cpu_report(). */
void cpu_mark(void);
void cpu_report(FILE *out);
