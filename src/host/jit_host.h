/* Integración del JIT con el host. Si DIVAEX_JIT=1 y el anfitrión es aarch64,
 * las llamadas al invitado (hilos, callbacks, constructores, module_start) se
 * ejecutan en el JIT; si no, todo sigue por el recompilado estático. */
#ifndef DIVAEX_JIT_HOST_H
#define DIVAEX_JIT_HOST_H

#include <psprecomp/module.h>

void jit_host_init(const psp_module *m);

#endif
