#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "qemu/host-utils.h"
#include "accel/tcg/cpu-ldst.h"
#include "tcg/tcg-gvec-desc.h"
#include "exec/helper-proto.h"
#include "math_helper.h"
#include "predicate.h"
#include "vrf-valuemacros.h"

/* Horizontal-exclusive widening FP leaf macros (mixed-precision reducers). */
#define MADD_D_F(a, b, acc, idx, fp_status) float64_add(acc, float64_mul(float32_to_float64(a, fp_status), float32_to_float64(b, fp_status), fp_status), fp_status)
#define MADD_F_BF(a, b, acc, idx, fp_status) float32_add(acc, float32_mul(bfloat16_to_float32(a, fp_status), bfloat16_to_float32(b, fp_status), fp_status), fp_status)
#define MUL_D_F(acc, b, fp_status) float64_mul(acc, float32_to_float64(b, fp_status), fp_status)
#define MUL_F_BF(acc, b, fp_status) float32_mul(acc, bfloat16_to_float32(b, fp_status), fp_status)
#define ADD_D_F(acc, b, fp_status) float64_add(acc, float32_to_float64(b, fp_status), fp_status)
#define ADD_F_BF(acc, b, fp_status) float32_add(acc, bfloat16_to_float32(b, fp_status), fp_status)

/*
 * helper-proto.h above already pulled this family's table in decl mode.
 * That include self-cleaned its macros, so no #undef wall is needed here.
 */
#define GEN_VEC_HELPER_DEFINES
#include "vrf-horiz.h.inc"
