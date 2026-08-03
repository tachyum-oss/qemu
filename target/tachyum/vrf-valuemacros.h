/*
 * Tachyum vector helpers — leaf value-macros shared across families.
 *
 * These are the plain expression ("leaf") macros from the vec_helper.c prelude
 * that are reached by two or more of the remaining op families
 * {integer-arith, floating-point, horizontal}.  Family-exclusive leaf macros
 * stay in their family's translation unit; only the broadly-shared ones live
 * here so every family .c that needs them can pull one small header.
 *
 * Reachability (as of the split):
 *   ADD/MUL/MADD/AND/OR/XOR  — integer-arith + horizontal
 *   MADD_{BF,F,D}            — floating-point + horizontal
 *   {MAX,MIN,AMAX,AMIN}_{BF,F,D}
 *                            — floating-point + horizontal
 *
 * Ordinary header: included by the .c consumers (never by helper.h, which only
 * needs decl-mode GEN_* expansions and never references these), and guarded
 * because it is a normal one-shot header, not a re-includable X-macro table.
 */

#ifndef TACHYUM_VRF_VALUEMACROS_H
#define TACHYUM_VRF_VALUEMACROS_H

/* integer-arith + horizontal */
#define ADD(x,y)   ((x) + (y))
#define MUL(x,y)   ((x) * (y))
#define MADD(a, b, c)   ((a) * (b) + (c))
#define AND(x,y)   ((x) & (y))
#define OR(x,y)    ((x) | (y))
#define XOR(x,y)   ((x) ^ (y))

/* floating-point + horizontal: fused multiply-add */
#define  MADD_BF(a, b, c, idx, fp_status) (bfloat16_muladd(a, b, c, 0, fp_status))
#define  MADD_F(a, b, c, idx, fp_status)  ( float32_muladd(a, b, c, 0, fp_status))
#define  MADD_D(a, b, c, idx, fp_status)  ( float64_muladd(a, b, c, 0, fp_status))

/* floating-point + horizontal: min/max and abs-min/abs-max */
#define MAX_D(x, y, fp_status)  my_float64_max(x, y, fp_status)
#define MAX_F(x, y, fp_status)  my_float32_max(x, y, fp_status)
#define MAX_BF(x, y, fp_status)  my_bfloat16_max(x, y, fp_status)
#define MIN_D(x, y, fp_status)  my_float64_min(x, y, fp_status)
#define MIN_F(x, y, fp_status)  my_float32_min(x, y, fp_status)
#define MIN_BF(x, y, fp_status)  my_bfloat16_min(x, y, fp_status)
#define AMAX_D(x, y, fp_status) my_float64_amax(x, y, fp_status)
#define AMAX_F(x, y, fp_status) my_float32_amax(x, y, fp_status)
#define AMAX_BF(x, y, fp_status) my_bfloat16_amax(x, y, fp_status)
#define AMIN_D(x, y, fp_status) my_float64_amin(x, y, fp_status)
#define AMIN_F(x, y, fp_status) my_float32_amin(x, y, fp_status)
#define AMIN_BF(x, y, fp_status) my_bfloat16_amin(x, y, fp_status)


/*
 * Body-mode support macros shared by the integer and floating-point families
 * (moved verbatim from the vec_helper.c/.h prelude).  Unlike the leaf value
 * macros above they operate on register state (env, predicates), but they are
 * plain text substitutions expanded only at helper-table invocation sites, so
 * they live here with the other cross-family macros rather than in any single
 * family's .inc.
 */
#define SZ_BYTES(sz) ((sz) >> 3)

#define masked_merge(sz, pred, from, to)                              \
    {                                                                 \
        if (pred == PRED_p0)                                          \
            memcpy(&to[0], &from[0], env->vec_size); /* Use SLEN? */  \
        else if (pred == PRED_m0) {                                   \
            memset(&to[0], 0, env->vec_size); /* Use SLEN? */         \
            to[0] = from[0];                                          \
        } else {                                                      \
            const PRED_T mask = env->predr[pred & PRED_mask];         \
            for (unsigned ind = 0; ind < VRF_SZ##sz; ind++)           \
                if (is_elem_selected(pred, mask, ind, sz))            \
                    to[ind] = from[ind];                              \
                else if (!is_merge_mode(pred))                        \
                    to[ind] = 0;                                      \
        }                                                             \
    }

#define NOPAIR_u8p  u8
#define NOPAIR_u16p u16
#define NOPAIR_u32p u32
#define NOPAIR_u64p u64
#define NOPAIR(t) NOPAIR_##t
#define _JOIN(a, b) a ## b
#define JOIN(a, b) _JOIN(a, b)

#endif /* TACHYUM_VRF_VALUEMACROS_H */
