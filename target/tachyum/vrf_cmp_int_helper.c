/*
 * Tachyum Vector Register File Integer Comparison Helpers for QEMU.
 *
 * Predicate-producing vector integer comparison helpers (the vector integer
 * compare family), split out of vec_helper.c.
 *
 * Copyright (c) 2022
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2 or later, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "qemu/host-utils.h"
#include "accel/tcg/cpu-ldst.h"
#include "tcg/tcg-gvec-desc.h"
#include "exec/helper-proto.h"
#include "math_helper.h"
#include "predicate.h"
#include "vrf-cmp-pred-body.h"

/* Integer comparison functions used as the fn argument of the compare tables. */
#define MEQ(c, T, F) ((c) == 0 ? (T) : (F))
#define MNE(c, T, F) ((c) != 0 ? (T) : (F))
#define MLT(c, T, F) ((c)  < 0 ? (T) : (F))
#define MLE(c, T, F) ((c) <= 0 ? (T) : (F))

#define EQ(x,y)    ((x) == (y) ? -1 : 0)
#define NE(x,y)    ((x) != (y) ? -1 : 0)
#define LT(x,y)    ((x) <  (y) ? -1 : 0)
#define GE(x,y)    ((x) >= (y) ? -1 : 0)

#define EQZ(x)     MEQ(x, -1, 0)
#define NEZ(x)     MNE(x, -1, 0)
#define LTZ(x)     MLT(x, -1, 0)
#define LEZ(x)     MLE(x, -1, 0)
#define GEZ(x)     ((x) >= 0 ? -1 : 0)
#define GTZ(x)     ((x) >  0 ? -1 : 0)

/*
 * The helper *bodies* live here: define the body-generating GEN_* macros,
 * then include the family table (which expands them).  helper-proto.h above
 * already pulled the same table in decl mode and self-cleaned its macros, so
 * no #undef wall is needed; the table self-cleans these body macros too.
 */
#define GEN_VEC_HELPER_DEFINES

/* ---- body-mode macros: expand to C function bodies ---- */
#define GEN_VEC_HELPER1_PRED(name, sz, field, fn)                             \
    void HELPER(v##name##sz##_p_p0)(CPUTACHYUMState *env,                     \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    PRED_CMP_BODY_P0(sz, fn(env->vfpr[src1].field[i]))                        \
    void HELPER(v##name##sz##_p_zero)(CPUTACHYUMState *env,                   \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    PRED_CMP_BODY_ZERO(sz, fn(env->vfpr[src1].field[i]))                      \
    void HELPER(v##name##sz##_p_merge)(CPUTACHYUMState *env,                  \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    PRED_CMP_BODY_MERGE(sz, fn(env->vfpr[src1].field[i]))

#define GEN_VEC_HELPER2_PRED(name, sz, field, fn)                             \
    void HELPER(v##name##sz##_p_p0)(CPUTACHYUMState *env,                     \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    PRED_CMP_BODY_P0(sz, fn(env->vfpr[src1].field[i],                         \
                            env->vfpr[src2].field[i]))                        \
    void HELPER(v##name##sz##_p_zero)(CPUTACHYUMState *env,                   \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    PRED_CMP_BODY_ZERO(sz, fn(env->vfpr[src1].field[i],                       \
                              env->vfpr[src2].field[i]))                      \
    void HELPER(v##name##sz##_p_merge)(CPUTACHYUMState *env,                  \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    PRED_CMP_BODY_MERGE(sz, fn(env->vfpr[src1].field[i],                      \
                               env->vfpr[src2].field[i]))
/*
 * Mask-producing integer compares (VRF destination), compare-local split of
 * the shared GEN_VEC_HELPER{1,2}_MASK so int-arith keeps its single helper.
 * p0 is handled natively at translate time, so these only see pN/mN.
 */
#define GEN_VCMP2_MASK(name, sz, field, fn)                                   \
    void HELPER(v##name##sz##_mask_zero)(CPUTACHYUMState *env,                \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] =                                     \
                    fn(env->vfpr[src1].field[i],                              \
                       env->vfpr[src2].field[i]);                             \
            else                                                              \
                env->vfpr[dst].field[i] = 0;                                  \
    }                                                                         \
    void HELPER(v##name##sz##_mask_merge)(CPUTACHYUMState *env,               \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] =                                     \
                    fn(env->vfpr[src1].field[i],                              \
                       env->vfpr[src2].field[i]);                             \
    }

#define GEN_VCMP1_MASK(name, sz, field, fn)                                   \
    void HELPER(v##name##sz##_mask_zero)(CPUTACHYUMState *env,                \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i]);       \
            else                                                              \
                env->vfpr[dst].field[i] = 0;                                  \
    }                                                                         \
    void HELPER(v##name##sz##_mask_merge)(CPUTACHYUMState *env,               \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i]);       \
    }

/*
 * Select-by-compare-to-zero (vmeq/vmne/vmlt/vmle), compare-local split of the
 * shared GEN_VEC_HELPER3.  Masked (pN/mN) path only; p0 is lowered natively
 * (cmpi + bitsel) at translate time.
 */
#define GEN_VSEL(name, sz, field, fn)                                         \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env,                     \
                    const uint32_t dst, const uint32_t pred,                  \
                    uint32_t src1, const uint32_t src2, uint32_t src3)        \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i],        \
                                             env->vfpr[src2].field[i],        \
                                             env->vfpr[src3].field[i]);       \
            else                                                              \
                env->vfpr[dst].field[i] = 0;                                  \
    }                                                                         \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env,                    \
                    const uint32_t dst, const uint32_t pred,                  \
                    uint32_t src1, const uint32_t src2, uint32_t src3)        \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i],        \
                                             env->vfpr[src2].field[i],        \
                                             env->vfpr[src3].field[i]);       \
    }

#include "vrf-cmp-int.h.inc"
