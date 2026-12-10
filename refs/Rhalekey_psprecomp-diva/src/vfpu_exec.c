/* psprecomp — ejecución de una palabra VFPU ya decodificada.
 *
 * El recompilado estático traduce cada instrucción VFPU a una llamada
 * psp_v*() al compilar. El JIT y su intérprete reciben las palabras en
 * tiempo de ejecución, así que necesitan el mismo paso: decodificar la
 * palabra con `a_decode` (la única copia de la semántica de codificación) y
 * llamar al ayudante que le corresponde. Este archivo es ese paso.
 *
 * No lleva estado propio: los registros VFPU, los prefijos y el buque de
 * condiciones viven en `psp_cpu`, exactamente igual que en el recompilado.
 */
#include "psprecomp/vfpu.h"

#include "../tools/allegrexrecomp/decode.h"

#include <math.h>
#include <string.h>

/* Media precisión IEEE 754 -> float, para vfim (el valor va en la
 * instrucción, no en un registro). Misma conversión que usa el emisor. */
static float half_to_float(uint16_t h) {
    const uint32_t sign = (uint32_t)(h & 0x8000) << 16;
    uint32_t exp = (h >> 10) & 0x1F;
    uint32_t man = h & 0x3FF;
    uint32_t bits;
    if (exp == 0) {
        if (!man) { bits = sign; }
        else {
            int e = -14;
            while (!(man & 0x400)) { man <<= 1; e--; }
            bits = sign | (uint32_t)(e + 127) << 23 | ((man & 0x3FF) << 13);
        }
    } else if (exp == 0x1F) {
        bits = sign | 0x7F800000u | (man << 13);
    } else {
        bits = sign | (uint32_t)(exp - 15 + 127) << 23 | (man << 13);
    }
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

/* Caché de decodificación por hilo. Las mismas palabras VFPU se ejecutan
 * millones de veces (matrices del render); a_decode no debería repetirse.
 * Por hilo: cada hilo del invitado corre en su propio hilo del anfitrión. */
#define VF_DECODE_CACHE 256
typedef struct { uint32_t word; a_insn in; } vf_decode_entry;
static _Thread_local vf_decode_entry g_vfdec[VF_DECODE_CACHE];

static const a_insn *vf_decode(uint32_t w) {
    vf_decode_entry *e = &g_vfdec[(w * 2654435761u) >> 24];
    if (e->word == w && e->in.raw == w) return &e->in;
    a_insn in;
    if (!a_decode(w, 0, &in)) return NULL;
    e->in = in;
    e->word = w;                 /* después de in: si no, una entrada a medias */
    return &e->in;
}

/* ¿Esta palabra es una instrucción VFPU que el intérprete debe entregar a
 * psp_vfpu_exec()? El filtro por opcode es rápido; `a_decode` confirma que
 * la codificación es realmente VFPU y no un hueco. */
int psp_vfpu_is(uint32_t w) {
    switch (w >> 26) {
    case 0x12: {                        /* COP2: mfv/mtv (no mfc2/mtc2) */
        const unsigned rs = (w >> 21) & 0x1F;
        return rs == 3 || rs == 7;
    }
    case 0x18: case 0x19: case 0x1B: case 0x1C:   /* aritmética/prefijos */
    case 0x1D: case 0x1E:                          /* VFPU3/VFPU5 */
    case 0x32: case 0x34: case 0x35: case 0x36: case 0x37:   /* lv.s / VFPU4 / lv.q */
    case 0x3A: case 0x3B: case 0x3C: case 0x3D:   /* sv.s / VFPU6 */
    case 0x3E: case 0x3F:                          /* sv.q / vnop */
        break;
    default:
        return 0;
    }
    const a_insn *ip = vf_decode(w);
    if (!ip) return 0;
    return ip->op >= A_MFV && ip->op <= A_VFPU_UNKNOWN;
}

/* Ejecuta una palabra VFPU. Devuelve 1 si la reconoció (aunque trap con
 * psp_vfpu_unimplemented), 0 si no es VFPU. */
int psp_vfpu_exec(uint32_t w, uint32_t *regs) {
    const a_insn *ip = vf_decode(w);
    if (!ip) {
        psp_vfpu_unimplemented(0, "vfpu: palabra no decodificable");
        return 0;
    }
    const a_insn in = *ip;
    switch (in.op) {
    /* ---- carga / almacenamiento ------------------------------------- */
    case A_LV_S: psp_lv_s(in.vt, regs[in.rs] + (uint32_t)(in.imm & ~3)); return 1;
    case A_LV_Q: psp_lv_q(in.vt, regs[in.rs] + (uint32_t)(in.imm & ~3)); return 1;
    case A_SV_S: psp_sv_s(in.vt, regs[in.rs] + (uint32_t)(in.imm & ~3)); return 1;
    case A_SV_Q: psp_sv_q(in.vt, regs[in.rs] + (uint32_t)(in.imm & ~3)); return 1;

    /* ---- mover entre el banco entero y el vectorial ------------------ */
    case A_MFV:
        if (in.rt) regs[in.rt] = psp_mfv(w & 0xFF);
        return 1;
    case A_MTV:
        psp_mtv(w & 0xFF, regs[in.rt]);
        return 1;

    /* ---- prefijos ----------------------------------------------------- */
    case A_VPFXS: psp_vfpu_set_prefix(0, w & 0xFFFFFF); return 1;
    case A_VPFXT: psp_vfpu_set_prefix(1, w & 0xFFFFFF); return 1;
    case A_VPFXD: psp_vfpu_set_prefix(2, w & 0xFFFFFF); return 1;
    case A_VNOP:  return 1;

    /* ---- operaciones vectoriales elementales ------------------------- */
    case A_VADD: psp_vadd(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VSUB: psp_vsub(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VMUL: psp_vmul(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VDIV: psp_vdiv(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VMIN: psp_vmin(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VMAX: psp_vmax(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VSCL: psp_vscl(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VDOT: psp_vdot(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VHDP: psp_vhdp(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VCRS: psp_vcrs(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VCRSP: psp_vcrsp(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VDET: psp_vdet(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VSGE: psp_vsge(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VSLT: psp_vslt(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VSCMP: psp_vscmp(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VCMP: psp_vcmp(in.vd & 0xF, in.vs, in.vt, in.vsize); return 1;
    case A_VCMOV: psp_vcmov(in.vd, in.vs, (w >> 16) & 7, (w >> 19) & 1, in.vsize); return 1;
    case A_VROT: psp_vrot(in.vd, in.vs, (w >> 16) & 0x1F, in.vsize); return 1;

    case A_VI2UC: case A_VI2C: case A_VI2US: case A_VI2S:
    case A_VUC2I: case A_VC2I: case A_VUS2I: case A_VS2I: {
        static const int P[] = { PSP_VP_I2UC, PSP_VP_I2C, PSP_VP_I2US, PSP_VP_I2S,
                                 PSP_VP_UC2I, PSP_VP_C2I, PSP_VP_US2I, PSP_VP_S2I };
        psp_vpack(P[in.op - A_VI2UC], in.vd, in.vs, in.vsize);
        return 1;
    }

    /* ---- unarias (VFPU4) --------------------------------------------- */
    case A_VMOV: case A_VABS: case A_VNEG: case A_VZERO: case A_VONE:
    case A_VRCP: case A_VRSQ: case A_VSQRT: case A_VSIN: case A_VCOS:
    case A_VEXP2: case A_VLOG2: case A_VSAT0: case A_VSAT1:
    case A_VNRCP: case A_VNSIN: case A_VASIN: case A_VOCP: case A_VSGN:
    case A_VREXP2: {
        static const struct { a_op op; int sel; } U[] = {
            { A_VMOV, PSP_VU_MOV },   { A_VABS, PSP_VU_ABS },
            { A_VNEG, PSP_VU_NEG },   { A_VZERO, PSP_VU_ZERO },
            { A_VONE, PSP_VU_ONE },   { A_VRCP, PSP_VU_RCP },
            { A_VRSQ, PSP_VU_RSQ },   { A_VSQRT, PSP_VU_SQRT },
            { A_VSIN, PSP_VU_SIN },   { A_VCOS, PSP_VU_COS },
            { A_VEXP2, PSP_VU_EXP2 }, { A_VLOG2, PSP_VU_LOG2 },
            { A_VSAT0, PSP_VU_SAT0 }, { A_VSAT1, PSP_VU_SAT1 },
            { A_VNRCP, PSP_VU_NRCP }, { A_VNSIN, PSP_VU_NSIN },
            { A_VASIN, PSP_VU_ASIN }, { A_VOCP, PSP_VU_OCP },
            { A_VSGN, PSP_VU_SGN },   { A_VREXP2, PSP_VU_REXP2 },
        };
        for (size_t k = 0; k < sizeof U / sizeof U[0]; k++)
            if (U[k].op == in.op) {
                psp_vunary(U[k].sel, in.vd, in.vs, in.vsize);
                return 1;
            }
        break;
    }

    case A_VF2IN: case A_VF2IZ: case A_VF2IU: case A_VF2ID: case A_VI2F: {
        const int sel = in.op == A_VF2IN ? PSP_VU_F2IN :
                        in.op == A_VF2IZ ? PSP_VU_F2IZ :
                        in.op == A_VF2IU ? PSP_VU_F2IU :
                        in.op == A_VF2ID ? PSP_VU_F2ID : PSP_VU_I2F;
        psp_vcvt(sel, in.vd, in.vs, in.vsize, in.rt);
        return 1;
    }

    case A_VIDT: psp_vidt(in.vd, in.vsize); return 1;
    case A_VCST: psp_vcst(in.vd, (w >> 16) & 0x1F, in.vsize); return 1;
    case A_VIIM: psp_vimm(in.vd, (float)in.imm); return 1;
    case A_VFIM: psp_vimm(in.vd, half_to_float((uint16_t)in.imm)); return 1;

    /* ---- matrices ----------------------------------------------------- */
    case A_VMMUL: psp_vmmul(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VTFM2: case A_VTFM3: case A_VTFM4:
        psp_vtfm(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VMSCL: psp_vmscl(in.vd, in.vs, in.vt, in.vsize); return 1;
    case A_VMIDT: psp_vmidt(in.vd, in.vsize); return 1;
    case A_VMZERO: psp_vmzero(in.vd, in.vsize); return 1;
    case A_VMONE: psp_vmone(in.vd, in.vsize); return 1;
    case A_VMMOV: psp_vmmov(in.vd, in.vs, in.vsize); return 1;

    default:
        break;
    }
    psp_vfpu_unimplemented(0, a_mnemonic(in.op));
    return 1;
}
