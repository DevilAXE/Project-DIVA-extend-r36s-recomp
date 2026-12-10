# Experimental JIT (separate from the game build)

This is **not part of the game build**. It is a standalone module with its own
`make`, for developing a JIT without touching the static recompiler or the
console. It will only be integrated once it passes its tests and is measured
against the game.

## Status

> **Performance (Dec 17):** in the same qemu run, the static recompilation does
> 2669 flips/60 s with 783 ms/s of guest CPU; the JIT does 1687 flips with
> 1026 ms/s. The JIT uses ~2× CPU per frame because of the basic-block overhead.
> The console boots the static build by default; the JIT only with `data/jit`
> (`diva_extend.jit`). For 30 fps the static build or the GE has to be
> optimised, not the JIT.

- **x86-64** (`jit.c`): blocks, calls/returns, stack and recursion; 9-register
  cache and in-place operations. `make test`.
- **aarch64** (`jit_a64.c`, the R36S one): 20 cached GPRs, in-place operations
  and **chaining**: a backward branch to the start of a block returns to
  compiled code, with no dispatcher or prologue/epilogue per iteration.
- **HLE**: a `jal` to a registered address runs the delay slot, flushes the
  cache, calls the host function and continues at `pc+8` inside the block.
- **Hot-function shortcuts**: the engine's `memcpy` (0x089C761C) and `memset`
  (0x089C7920) are intercepted as HLE and done with the host's `memmove`/
  `memset` over the memory map. Also, a tiny leaf (`jr $ra` and a few
  instructions, no stack, no calls) is **inlined** at the `jal` site; two
  instruction getters called millions of times stop paying dispatch, prologue
  and epilogue.
- **Import stubs without a table**: a destination that is exactly
  `jr $ra; nop` (what the thunks look like in the ELF, which the PSP loader
  patches) is handed to `psp_dispatch`, which calls the HLE by NID.
- **Fallback**: a block with an instruction the JIT does not compile is
  interpreted whole and the JIT continues at the next one.
- **COP1** single precision (add/sub/mul/div/sqrt/abs/neg/mov, cvt, trunc,
  comparisons, mfc1/mtc1/cfc1, lwc1/swc1, bc1f/bc1t) and the rest of the ISA the
  game uses: `movz/movn`, `clz/clo`, `max/min`, `madd/maddu`, `msub/msubu`,
  `rotr/rotrv`, `ext/ins/seb/seh/bitrev`, and `div` by zero keeps HI/LO. The
  *likely* branches include `bc1fl/bc1tl` and `bvfl/bvtl`: when the condition is
  not met, their delay slot **is not executed** (this was the bug that made the
  copyright screen flicker).
- **VFPU**: the aarch64 emitter no longer sends VFPU blocks to the interpreter.
  It emits a call to the same `psp_vfpu_exec` the interpreter uses (which calls
  the `psp_v*` of the static build). In those blocks only callee-saved registers
  are cached; the GPR base of `lv/sv` is spilled before and the `mfv` result
  reloaded after. The word's decoding is cached per thread, so the hot loop does
  not repeat `a_decode`.
- **Bridge to the runtime** (`jit_glue.c`): state ↔ `psp_cpu`, game memory and
  import stubs → static dispatcher → HLE by NID.

Validated with the same bench, cross-compiled and run under QEMU:

```
make test-a64            # loop, sw/lw, branch, sll, recursive factorial (120)
make test-hle-a64        # jal to a system call (7+5 -> 12)
make test-fallback-a64   # block with lwl -> interpreted, identical state
make test-glue           # runtime memory + state + import stub
make test-fpu-a64        # full COP1 (values and JIT/interpreter comparison)
make test-int-a64        # SPECIAL3, clz/clo, movz/movn, max/min, madd, div/0
make test-ref            # interpreter vs recomp_rt.h (integers, COP1, specials)
make test-vfpu-a64       # VFPU call from a compiled block (ABI, base, mfv)
make test-inline-a64     # tiny leaf inlined at the call site (2-instruction getter)
```

## Design

- `jit_state` is the MIPS register bank + memory + HI/LO. In the test bench the
  memory is a flat 64 KiB block; in the runtime the game's map is installed and
  the JIT resolves RAM inline (no call) and leaves VRAM, scratchpad and mirrors
  to `psp_read*`/`psp_write*`.
- Each block compiles up to the first transfer (plus its delay slot) and returns
  the next PC. Chaining removes the dispatcher on loop iterations.
- x28 = state, x27 = memory/RAM base, x26 = saved link, x24/x25 = RAM base and
  size (runtime mode only). The rest of the bank is in host registers or memory.

## Integration

`src/host/jit_host.c` installs `psp_guest_call_hook` (in `dispatch.c`) when
`DIVAEX_JIT=1`. From there, everything the host calls in the guest —
`module_start`, threads, callbacks, constructors — runs in the JIT; the import
thunks still go through the static build and HLE, and instructions that are not
covered are interpreted block by block. Off by default: without the variable,
the path is exactly the usual one.

On an x86 host the aarch64 backend cannot run: with `DIVAEX_JIT=1` the
**portable interpreter** is used instead (same semantics, no code generation).
That allows debugging the game's boot at native speed with
`DIVAEX_JIT=1 ./build/jit_x86/diva_extend ...`; `JIT_INTERP` turns on by itself.

## Game test status

The JIT boots the whole game under qemu-aarch64: it creates the 11 threads
(user_main, power manager, CRI FS/ADX, SceWaveMain…), delivers vblanks, draws
(GE) and plays audio. Two bugs used to prevent it and are fixed:

- a chained *likely* branch did not set the exit PC when it was **not** taken
  (the user_main thread ended with status 1);
- the block cache was a linked list and dispatch was O(n): with thousands of
  blocks the game crawled. It is now a direct O(1) table.

There are no out-of-range accesses or unimplemented calls in the log.

Booting under qemu takes ~15–20 s to reach the first frame: the JIT compiles
and runs the initialisation code (C++/CRI) block by block, which is much more
branchy than a song loop. On the R36S it was ~10 s of black screen. To reduce
that cost:

- compiled code lives in **one 64 MiB arena** (a single `mmap` instead of one
  per block);
- `lwl/lwr/swl/swr` are compiled (call to the bridge), not interpreted;
- `cache` and 64-bit operations are compiled as no-ops, as the static build
  does; the VFPU is interpreted (correct) until it is emitted.

## Black screen fixed (Dec 16)

Bisecting with `DIVAEX_JIT_MAIN_ONLY` / `DIVAEX_JIT_SLAVES_ONLY` (debug hooks,
now removed) put the fault in `user_main`: the CRI/ADX threads worked, but the
main thread run by the JIT or the interpreter drew black. The cause was the
**VFPU**: the emitter and the interpreter treated it as COP0/no-op, so all
vector arithmetic (camera and sprite matrices, `vscl`/`vtfm`/`vdot`…) was
silently skipped. The static build did execute it. Now the interpreter hands
every VFPU word to `psp_vfpu_exec`, and the emitter sends any block containing
one to the interpreter. `maddu`, `msub`, `msubu` and `rotr/rotrv` were also
missing from the interpreter; fixed and covered by `make test-ref`.

Verified with the native x86 interpreter (`build/jit_x86`, `DIVAEX_JIT=1`) and
with the aarch64 backend under qemu: the copyright notice and the autosave
dialog come out with the same text and layout as in the static build.

## What is left

0. Measure on the R36S: every 30 s the log brings a `[jit]` line with dispatch,
   native, fallback, VFPU, HLE counts and the most executed blocks. That shows
   whether the next limit is the guest or the GE.
1. Measure with `data/jit` and compare with the static build; see in `log.txt`
   whether the limit is `cpu` (guest) or `ge_cpu` (renderer).
2. If the guest is still the limit, emit direct calls to
   `psp_vadd`/`psp_vscl`/`psp_vtfm`… with constant arguments, without going
   through the generic `psp_vfpu_exec` dispatcher.
3. If the limit is the GE, the next work is the rasterizer, not the JIT.
4. Block invalidation if the game rewrites code (self-modifying code).

## Usage

```
cd jit
make test
./test
```
