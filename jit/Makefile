CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -g

test: test.c jit.c jit.h
	$(CC) $(CFLAGS) -o test test.c jit.c

# Backend aarch64: compilar con el cross-gcc + sysroot y ejecutar en QEMU.
#   make test-a64   (desde el distrobox, con SYSROOT apuntando al sysroot)
CROSS ?= aarch64-linux-gnu-gcc
SYSROOT ?= ../../toolchain
A64FLAGS = --sysroot=$(SYSROOT) -I$(SYSROOT)/usr/include/aarch64-linux-gnu \
           -B$(SYSROOT)/usr/lib/aarch64-linux-gnu -L$(SYSROOT)/usr/lib/aarch64-linux-gnu \
           -static -O2 -mcpu=cortex-a53

# Contraste del intérprete con los ayudantes del recompilado (recomp_rt.h),
# en el anfitrión. Necesita las cabeceras de psprecomp.
test-ref: test_ref.c jit_a64.c jit.h
	$(CC) $(CFLAGS) -I../../refs/Rhalekey_psprecomp-diva/include -I. \
		-o test-ref test_ref.c jit_a64.c -lm
	./test-ref

test-a64: test.c jit_a64.c jit.h
	$(CROSS) $(A64FLAGS) -o test-a64 test.c jit_a64.c -lm
	qemu-aarch64-static ./test-a64

# Puente con el runtime: usa solo las cabeceras de psprecomp y símbolos falsos
# en el banco; no enlaza el juego.
RUNTIME_INC ?= ../../refs/Rhalekey_psprecomp-diva/include
test-glue: test_glue.c jit_glue.c jit_a64.c jit.h jit_glue.h
	$(CROSS) $(A64FLAGS) -I$(RUNTIME_INC) -I. -o test-glue \
		test_glue.c jit_glue.c jit_a64.c -lm
	qemu-aarch64-static ./test-glue

test-hle-a64: test_hle.c jit_a64.c jit.h
	$(CROSS) $(A64FLAGS) -I. -o test-hle-a64 test_hle.c jit_a64.c -lm
	qemu-aarch64-static ./test-hle-a64

test-fallback-a64: test_fallback.c jit_a64.c jit.h
	$(CROSS) $(A64FLAGS) -I. -o test-fallback-a64 test_fallback.c jit_a64.c -lm
	qemu-aarch64-static ./test-fallback-a64

test-fpu-a64: test_fpu.c jit_a64.c jit.h
	$(CROSS) $(A64FLAGS) -I. -o test-fpu-a64 test_fpu.c jit_a64.c -lm
	qemu-aarch64-static ./test-fpu-a64

test-int-a64: test_int.c jit_a64.c jit.h
	$(CROSS) $(A64FLAGS) -I. -o test-int-a64 test_int.c jit_a64.c -lm
	qemu-aarch64-static ./test-int-a64

test-vfpu-a64: test_vfpu.c jit_a64.c jit.h
	$(CROSS) $(A64FLAGS) -I. -o test-vfpu-a64 test_vfpu.c jit_a64.c -lm
	qemu-aarch64-static ./test-vfpu-a64 test-inline-a64 test-vfpu-math-a64

test-inline-a64: test_inline.c jit_a64.c jit.h
	$(CROSS) $(A64FLAGS) -I. -o test-inline-a64 test_inline.c jit_a64.c -lm
	qemu-aarch64-static ./test-inline-a64

test-vfpu-math-a64: test_vfpu_math.c ../refs/Rhalekey_psprecomp-diva/src/vfpu.c
	$(CROSS) $(A64FLAGS) -I$(RUNTIME_INC) -I. -o test-vfpu-math-a64 \
		test_vfpu_math.c ../refs/Rhalekey_psprecomp-diva/src/vfpu.c -lm
	qemu-aarch64-static ./test-vfpu-math-a64

clean:
	rm -f test bench test-ref test-a64 test-glue test-hle-a64 test-fallback-a64 test-fpu-a64 test-int-a64 test-vfpu-a64 test-inline-a64 test-vfpu-math-a64

.PHONY: clean
