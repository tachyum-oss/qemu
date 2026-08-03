/*
 * Tachyum integer arithmetic/logical vector helpers -- X-macro table.
 *
 * Included twice, in two modes:
 *   - bare (from helper.h)                  -> DEF_HELPER_* declarations
 *   - with GEN_VEC_HELPER_DEFINES defined   -> function bodies
 *
 * Every generator this family needs is defined here; body-mode support macros
 * shared with the floating-point family (SZ_BYTES, masked_merge, NOPAIR/JOIN)
 * live in vrf-valuemacros.h, pulled in by the .c consumer.  No include guard:
 * re-included once per mode.
 */

#ifdef GEN_VEC_HELPER_DEFINES
/* ---- body-mode macros: expand to C function bodies ---- */

/*
 * Shared commit step for the staged generators (results built whole in
 * temp1_vfpr, then committed per the decode-time predication mode): _P0
 * copies the current vector width, _ZERO commits selected lanes and zeroes
 * the rest (is_elem_selected() also covers m0), _MERGE leaves unselected
 * lanes untouched.
 */
#define GEN_VEC_COMMIT_P0(sz, field)                                          \
        memcpy(&env->vfpr[dst].field[0], &env->temp1_vfpr.field[0],           \
               env->vec_size);
#define GEN_VEC_COMMIT_ZERO(sz, field)                                        \
        {                                                                     \
            const PRED_T mask = env->predr[pred & PRED_mask];                 \
            for (unsigned ind = 0; ind < VEC_LANES(env, sz); ind++)           \
                env->vfpr[dst].field[ind] =                                   \
                    is_elem_selected(pred, mask, ind, sz)                     \
                        ? env->temp1_vfpr.field[ind] : 0;                     \
        }
#define GEN_VEC_COMMIT_MERGE(sz, field)                                       \
        {                                                                     \
            const PRED_T mask = env->predr[pred & PRED_mask];                 \
            for (unsigned ind = 0; ind < VEC_LANES(env, sz); ind++)           \
                if (is_elem_selected(pred, mask, ind, sz))                    \
                    env->vfpr[dst].field[ind] = env->temp1_vfpr.field[ind];   \
        }

/*
 * Predication-mode split (same scheme as vrf_cmp_int_helper.c): the mode is
 * a decode-time constant, so translate.c picks one branch-free helper per
 * mode instead of every body re-testing it per lane.
 *   _mask_zero   p0, pN, or m0: unselected lanes -> 0
 *   _mask_merge  mN (N >= 1): unselected lanes keep the destination's value
 * p0 goes to _mask_zero too: is_elem_selected() tests pred == PRED_p0 before
 * it consults the mask, so every lane is selected and the predr[pred &
 * PRED_mask] load below is dead under p0 -- predicate register 0's contents
 * (which are guest-writable) never act as a mask.  The dispatch macros may
 * still lower p0 natively when a gvec expansion beats the call.
 */
#define GEN_VEC_HELPER1_MASK(name, sz, field, fn)                             \
    void HELPER(v##name##sz##_mask_zero)(CPUTACHYUMState *env,                \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            env->vfpr[dst].field[i] =                                         \
                is_elem_selected(pred, mask, i, sz)                           \
                    ? fn(env->vfpr[src1].field[i]) : 0;                       \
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

#define GEN_VEC_HELPER2_MASK(name, sz, field, fn)                             \
    void HELPER(v##name##sz##_mask_zero)(CPUTACHYUMState *env,                \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            env->vfpr[dst].field[i] =                                         \
                is_elem_selected(pred, mask, i, sz)                           \
                    ? fn(env->vfpr[src1].field[i], env->vfpr[src2].field[i])  \
                    : 0;                                                      \
    }                                                                         \
    void HELPER(v##name##sz##_mask_merge)(CPUTACHYUMState *env,               \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] =                                     \
                    fn(env->vfpr[src1].field[i], env->vfpr[src2].field[i]);   \
    }

/*
 * Unpredicated whole-vector families (#461): the widening-multiply /
 * pairwise-product instructions carry no predicate operand, so each gets one
 * helper computing every live lane, tail preserved.  Forward lane order makes
 * every aliasing legal: output lane i covers exactly the source bytes of lane
 * group i, all read before the write.
 *
 * All arithmetic runs modulo 2^64 in uint64_t; VRF_EXT's (int64_t) hop sign-
 * or zero-extends per the source *field* (i8 vs u8), which is where each
 * variant's read signedness is encoded.  Saturation keeps the exact limits
 * and signed compares of the IR emitters this table replaced -- including the
 * deliberately odd wiring (vspadds -> the u-limit with signed reads, and
 * unsigned 32/64-bit clamps at the *signed* maximum).
 */
#define VRF_EXT(reg, fld, idx) ((uint64_t)(int64_t)env->vfpr[reg].fld[idx])

#define GEN_VEC_NOPRED_MULH(name, field, fn)                                  \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2)            \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, field); i++)                \
            env->vfpr[dst].field[i] =                                         \
                fn(env->vfpr[src1].field[i], env->vfpr[src2].field[i]);       \
    }

/* Widening multiply of the *even* sub-elements: dst[i] = a[2i] * b[2i]. */
#define GEN_VEC_NOPRED_MULX(name, field, sub_a, sub_b)                        \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2)            \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, field); i++)                \
            env->vfpr[dst].field[i] = VRF_EXT(src1, sub_a, 2 * i)             \
                                    * VRF_EXT(src2, sub_b, 2 * i);            \
    }

/* 128-bit product of the even 64-bit sub-elements, stored as two words. */
#define GEN_VEC_NOPRED_MULX128(name, mulfn)                                   \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2)            \
    {                                                                         \
        for (unsigned i = 0; i < env->vec_size / 16; i++) {                   \
            uint64_t lo, hi;                                                  \
            mulfn(&lo, &hi, env->vfpr[src1].u64[2 * i],                       \
                  env->vfpr[src2].u64[2 * i]);                                \
            env->vfpr[dst].u64[2 * i] = lo;                                   \
            env->vfpr[dst].u64[2 * i + 1] = hi;                               \
        }                                                                     \
    }

/* Sum of n sub-element products per output lane. */
#define GEN_VEC_NOPRED_PRODN(name, field, sub_a, sub_b, n)                    \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2)            \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, field); i++) {              \
            uint64_t s = 0;                                                   \
            for (unsigned k = 0; k < (n); k++)                                \
                s += VRF_EXT(src1, sub_a, (n) * i + k)                        \
                   * VRF_EXT(src2, sub_b, (n) * i + k);                       \
            env->vfpr[dst].field[i] = s;                                      \
        }                                                                     \
    }

/* As PRODN, accumulating srcx's same-width lane. */
#define GEN_VEC_NOPRED_PADDN(name, field, sub_a, sub_b, n)                    \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2,            \
                         const uint32_t srcx)                                 \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, field); i++) {              \
            uint64_t s = env->vfpr[srcx].field[i];                            \
            for (unsigned k = 0; k < (n); k++)                                \
                s += VRF_EXT(src1, sub_a, (n) * i + k)                        \
                   * VRF_EXT(src2, sub_b, (n) * i + k);                       \
            env->vfpr[dst].field[i] = s;                                      \
        }                                                                     \
    }

/*
 * Saturating sub-64-bit forms: the sum cannot overflow int64_t, so the clamp
 * is one signed compare against the limit -- an upper clamp only, negative
 * sums pass through, exactly the TCG_COND_LT test the emitters used.
 */
#define GEN_VEC_NOPRED_SPRODN(name, field, sub_a, sub_b, n, limit)            \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2)            \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, field); i++) {              \
            uint64_t s = 0;                                                   \
            for (unsigned k = 0; k < (n); k++)                                \
                s += VRF_EXT(src1, sub_a, (n) * i + k)                        \
                   * VRF_EXT(src2, sub_b, (n) * i + k);                       \
            env->vfpr[dst].field[i] = (int64_t)s < (int64_t)(limit)           \
                                      ? s : (limit);                          \
        }                                                                     \
    }

#define GEN_VEC_NOPRED_SPADDN(name, field, sub_a, sub_b, n, limit)            \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2,            \
                         const uint32_t srcx)                                 \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, field); i++) {              \
            uint64_t s = env->vfpr[srcx].field[i];                            \
            for (unsigned k = 0; k < (n); k++)                                \
                s += VRF_EXT(src1, sub_a, (n) * i + k)                        \
                   * VRF_EXT(src2, sub_b, (n) * i + k);                       \
            env->vfpr[dst].field[i] = (int64_t)s < (int64_t)(limit)           \
                                      ? s : (limit);                          \
        }                                                                     \
    }

/*
 * Saturating 64-bit forms: the sum can overflow, so saturation is detected
 * before each add with the staged wrapping compare the emitters used --
 * x >= limit - y (signed, limit subtracted modulo 2^64) means x + y would
 * pass the limit.
 */
#define GEN_VEC_NOPRED_SPROD64(name, sub_a, sub_b, limit)                     \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2)            \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, u64); i++) {                \
            uint64_t p1 = VRF_EXT(src1, sub_a, 2 * i)                         \
                        * VRF_EXT(src2, sub_b, 2 * i);                        \
            uint64_t p2 = VRF_EXT(src1, sub_a, 2 * i + 1)                     \
                        * VRF_EXT(src2, sub_b, 2 * i + 1);                    \
            env->vfpr[dst].u64[i] =                                           \
                (int64_t)p1 >= (int64_t)(p2 - (limit)) ? (limit) : p1 + p2;   \
        }                                                                     \
    }

#define GEN_VEC_NOPRED_SPADD64_2(name, sub_a, sub_b, limit)                   \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2,            \
                         const uint32_t srcx)                                 \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, u64); i++) {                \
            uint64_t p1 = VRF_EXT(src1, sub_a, 2 * i)                         \
                        * VRF_EXT(src2, sub_b, 2 * i);                        \
            uint64_t p2 = VRF_EXT(src1, sub_a, 2 * i + 1)                     \
                        * VRF_EXT(src2, sub_b, 2 * i + 1);                    \
            uint64_t c = env->vfpr[srcx].u64[i];                              \
            uint64_t s = p1 + p2;                                             \
                                                                              \
            env->vfpr[dst].u64[i] =                                           \
                (int64_t)p1 >= (int64_t)(p2 - (limit)) ||                     \
                (int64_t)s >= (int64_t)(c - (limit)) ? (limit) : s + c;       \
        }                                                                     \
    }

#define GEN_VEC_NOPRED_SPADD64_4(name, sub_a, sub_b, limit)                   \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1, const uint32_t src2,            \
                         const uint32_t srcx)                                 \
    {                                                                         \
        for (unsigned i = 0; i < VEC_LANES_F(env, u64); i++) {                \
            uint64_t s12 = VRF_EXT(src1, sub_a, 4 * i)                        \
                         * VRF_EXT(src2, sub_b, 4 * i)                        \
                         + VRF_EXT(src1, sub_a, 4 * i + 1)                    \
                         * VRF_EXT(src2, sub_b, 4 * i + 1);                   \
            uint64_t s34 = VRF_EXT(src1, sub_a, 4 * i + 2)                    \
                         * VRF_EXT(src2, sub_b, 4 * i + 2)                    \
                         + VRF_EXT(src1, sub_a, 4 * i + 3)                    \
                         * VRF_EXT(src2, sub_b, 4 * i + 3);                   \
            uint64_t c = env->vfpr[srcx].u64[i];                              \
            uint64_t s = s12 + s34;                                           \
                                                                              \
            env->vfpr[dst].u64[i] =                                           \
                (int64_t)s12 >= (int64_t)(s34 - (limit)) ||                   \
                (int64_t)s >= (int64_t)(c - (limit)) ? (limit) : s + c;       \
        }                                                                     \
    }

/*
 * Helper-only families (no native lowering for the unpredicated case) get a
 * third, _p0 variant on top of the _zero/_merge split: every lane computed,
 * no predicate register read.
 */
#define GEN_VEC_HELPER2(name, sz, field, fn)                                                      \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,                       \
                            const uint32_t pred, const uint32_t src1, const uint32_t src2)        \
    {                                                                                             \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                                         \
            env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i], env->vfpr[src2].field[i]);     \
    }                                                                                             \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,                     \
                            const uint32_t pred, const uint32_t src1, const uint32_t src2)        \
    {                                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                                         \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                                              \
            env->vfpr[dst].field[i] =                                                             \
                is_elem_selected(pred, mask, i, sz)                                               \
                    ? fn(env->vfpr[src1].field[i], env->vfpr[src2].field[i]) : 0;                 \
    }                                                                                             \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,                    \
                            const uint32_t pred, const uint32_t src1, const uint32_t src2)        \
    {                                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                                         \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                                              \
            if (is_elem_selected(pred, mask, i, sz))                                              \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i], env->vfpr[src2].field[i]); \
    }

#define GEN_VEC_HELPER2_IMM(name, sz, field, fn)                                  \
    void HELPER(v##name##sz##imm_p0)(CPUTACHYUMState *env, const uint32_t dst,    \
                                  const uint32_t pred,                            \
                                  const uint32_t src1, const uint32_t imm)        \
    {                                                                             \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                              \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src1].field[i], imm);         \
        GEN_VEC_COMMIT_P0(sz, field)                                              \
    }                                                                             \
    void HELPER(v##name##sz##imm_zero)(CPUTACHYUMState *env, const uint32_t dst,  \
                                  const uint32_t pred,                            \
                                  const uint32_t src1, const uint32_t imm)        \
    {                                                                             \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                              \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src1].field[i], imm);         \
        GEN_VEC_COMMIT_ZERO(sz, field)                                            \
    }                                                                             \
    void HELPER(v##name##sz##imm_merge)(CPUTACHYUMState *env, const uint32_t dst, \
                                  const uint32_t pred,                            \
                                  const uint32_t src1, const uint32_t imm)        \
    {                                                                             \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                              \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src1].field[i], imm);         \
        GEN_VEC_COMMIT_MERGE(sz, field)                                           \
    }

#define GEN_VEC_HELPER3(name, sz, field, fn)                              \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env,                   \
                             const uint32_t dst,                          \
                             const uint32_t pred, uint32_t src1,          \
                             const uint32_t src2, uint32_t src3)          \
    {                                                                     \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                      \
            env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i],        \
                                         env->vfpr[src2].field[i],        \
                                         env->vfpr[src3].field[i]);       \
    }                                                                     \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env,                 \
                             const uint32_t dst,                          \
                             const uint32_t pred, uint32_t src1,          \
                             const uint32_t src2, uint32_t src3)          \
    {                                                                     \
        const PRED_T mask = env->predr[pred & PRED_mask];                 \
                                                                          \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                      \
            env->vfpr[dst].field[i] =                                     \
                is_elem_selected(pred, mask, i, sz)                       \
                    ? fn(env->vfpr[src1].field[i],                        \
                         env->vfpr[src2].field[i],                        \
                         env->vfpr[src3].field[i])                        \
                    : 0;                                                  \
    }                                                                     \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env,                \
                             const uint32_t dst,                          \
                             const uint32_t pred, uint32_t src1,          \
                             const uint32_t src2, uint32_t src3)          \
    {                                                                     \
        const PRED_T mask = env->predr[pred & PRED_mask];                 \
                                                                          \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                      \
            if (is_elem_selected(pred, mask, i, sz))                      \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i],    \
                                             env->vfpr[src2].field[i],    \
                                             env->vfpr[src3].field[i]);   \
    }

//////////////////// PREDICATE ///////////////////////

/*
 * vclass with a predicate destination is structurally a predicate-producing
 * compare, so it shares the three PRED_CMP bodies (vrf-cmp-pred-body.h) with
 * the compare families.  Note this fixes the same merge-arm defect the
 * compares had (#427): the old body wrote (pd & lo) << i * (sz / 8), copying
 * the destination's element-0 bits into every inactive lane; the shared
 * _MERGE body keeps each inactive element's own bits.
 */
#define GEN_VEC_CLASS_PRED(name, sz, field, fn)                               \
    void HELPER(v##name##sz##imm_p0)(CPUTACHYUMState *env,                    \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t imm)                  \
    PRED_CMP_BODY_P0(sz, fn(env->vfpr[src1].field[i], imm))                   \
    void HELPER(v##name##sz##imm_zero)(CPUTACHYUMState *env,                  \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t imm)                  \
    PRED_CMP_BODY_ZERO(sz, fn(env->vfpr[src1].field[i], imm))                 \
    void HELPER(v##name##sz##imm_merge)(CPUTACHYUMState *env,                 \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t imm)                  \
    PRED_CMP_BODY_MERGE(sz, fn(env->vfpr[src1].field[i], imm))

//////////////////////////////////////////
#define GEN_VEC_HELPER1(name, sz, field, fn)                                   \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,    \
                             const uint32_t pred, const uint32_t src1)         \
    {                                                                          \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                    \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src1].field[i]);           \
        }                                                                      \
        memcpy(&env->vfpr[dst].field[0], &env->temp1_vfpr.field[0],            \
               env->vec_size);                                                 \
    }                                                                          \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,  \
                             const uint32_t pred, const uint32_t src1)         \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                    \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src1].field[i]);           \
        }                                                                      \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            env->vfpr[dst].field[i] =                                          \
                is_elem_selected(pred, mask, i, sz)                            \
                    ? env->temp1_vfpr.field[i] : 0;                            \
    }                                                                          \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst, \
                             const uint32_t pred, const uint32_t src1)         \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                    \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src1].field[i]);           \
        }                                                                      \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            if (is_elem_selected(pred, mask, i, sz))                           \
                env->vfpr[dst].field[i] = env->temp1_vfpr.field[i];            \
    }

#define GEN_VEC_HELPER1_REVERS(name, sz, field, fn)                                          \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,                  \
                             const uint32_t pred, const uint32_t src)                        \
    {                                                                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                                    \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src].field[VEC_LANES(env, sz) - 1 - i]); \
        memcpy(&env->vfpr[dst].field[0], &env->temp1_vfpr.field[0],                          \
               env->vec_size);                                                               \
    }                                                                                        \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,                \
                             const uint32_t pred, const uint32_t src)                        \
    {                                                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                                    \
                                                                                             \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                                    \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src].field[VEC_LANES(env, sz) - 1 - i]); \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                                    \
            env->vfpr[dst].field[i] =                                                        \
                is_elem_selected(pred, mask, i, sz)                                          \
                    ? env->temp1_vfpr.field[i] : 0;                                          \
    }                                                                                        \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,               \
                             const uint32_t pred, const uint32_t src)                        \
    {                                                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                                    \
                                                                                             \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                                    \
            env->temp1_vfpr.field[i] = fn(env->vfpr[src].field[VEC_LANES(env, sz) - 1 - i]); \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                                    \
            if (is_elem_selected(pred, mask, i, sz))                                         \
                env->vfpr[dst].field[i] = env->temp1_vfpr.field[i];                          \
    }

#define GEN_VEC_HELPER2_AVG(name, sz, field, dblsz, fn)                         \
    void HELPER(v##name##sz##_avg_zero)(CPUTACHYUMState *env,                   \
                                        const uint32_t dst,                     \
                                        const uint32_t pred,                    \
                                        const uint32_t src1,                    \
                                        const uint32_t src2)                    \
    {                                                                           \
        const PRED_T mask = env->predr[pred & PRED_mask];                       \
                                                                                \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                       \
            env->vfpr[dst].field[i] =                                           \
                is_elem_selected(pred, mask, i, sz)                             \
                    ? fn((dblsz)env->vfpr[src1].field[i],                       \
                         (dblsz)env->vfpr[src2].field[i])                       \
                    : 0;                                                        \
    }                                                                           \
    void HELPER(v##name##sz##_avg_merge)(CPUTACHYUMState *env,                  \
                                         const uint32_t dst,                    \
                                         const uint32_t pred,                   \
                                         const uint32_t src1,                   \
                                         const uint32_t src2)                   \
    {                                                                           \
        const PRED_T mask = env->predr[pred & PRED_mask];                       \
                                                                                \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                       \
            if (is_elem_selected(pred, mask, i, sz))                            \
                env->vfpr[dst].field[i] =                                       \
                    fn((dblsz)env->vfpr[src1].field[i],                         \
                       (dblsz)env->vfpr[src2].field[i]);                        \
    }

#define GEN_VEC_PAIR_HELPER(name, sz, field, fn)                                  \
    void HELPER(vp##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,      \
                              const uint32_t pred,                                \
                              const uint32_t src1, const uint32_t src2)           \
    {                                                                             \
        const unsigned half = VEC_LANES(env, sz) / 2;                             \
        unsigned j = 0;                                                           \
                                                                                  \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i += 2) {                    \
            env->temp1_vfpr.field[j] =                                            \
                fn(env->vfpr[src1].field[i], env->vfpr[src1].field[i + 1]);       \
            env->temp1_vfpr.field[j + half] =                                     \
                fn(env->vfpr[src2].field[i], env->vfpr[src2].field[i + 1]);       \
            j++;                                                                  \
        }                                                                         \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                 \
    }                                                                             \
    void HELPER(vp##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,    \
                              const uint32_t pred,                                \
                              const uint32_t src1, const uint32_t src2)           \
    {                                                                             \
        const unsigned half = VEC_LANES(env, sz) / 2;                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
        unsigned j = 0;                                                           \
                                                                                  \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i += 2) {                    \
            env->temp1_vfpr.field[j] =                                            \
                is_elem_selected(pred, mask, j, sz)                               \
                    ? fn(env->vfpr[src1].field[i], env->vfpr[src1].field[i + 1])  \
                    : 0;                                                          \
            env->temp1_vfpr.field[j + half] =                                     \
                is_elem_selected(pred, mask, j + half, sz)                        \
                    ? fn(env->vfpr[src2].field[i], env->vfpr[src2].field[i + 1])  \
                    : 0;                                                          \
            j++;                                                                  \
        }                                                                         \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                 \
    }                                                                             \
    void HELPER(vp##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,   \
                              const uint32_t pred,                                \
                              const uint32_t src1, const uint32_t src2)           \
    {                                                                             \
        const unsigned half = VEC_LANES(env, sz) / 2;                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
        unsigned j = 0;                                                           \
                                                                                  \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i += 2) {                    \
            env->temp1_vfpr.field[j] =                                            \
                is_elem_selected(pred, mask, j, sz)                               \
                    ? fn(env->vfpr[src1].field[i], env->vfpr[src1].field[i + 1])  \
                    : env->vfpr[dst].field[j];                                    \
            env->temp1_vfpr.field[j + half] =                                     \
                is_elem_selected(pred, mask, j + half, sz)                        \
                    ? fn(env->vfpr[src2].field[i], env->vfpr[src2].field[i + 1])  \
                    : env->vfpr[dst].field[j + half];                             \
            j++;                                                                  \
        }                                                                         \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                 \
    }                                                                             \
    void HELPER(vp##name##_k##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,  \
                                  const uint32_t pred, const uint32_t src1)       \
    {                                                                             \
        memset(&env->temp1_vfpr, 0, SLEN);                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz) / 2; i++) {                   \
            env->temp1_vfpr.field[i] =                                            \
                fn(env->vfpr[src1].field[2*i], env->vfpr[src1].field[2*i + 1]);   \
        }                                                                         \
        memcpy(&env->vfpr[dst].field[0], &env->temp1_vfpr.field[0],               \
               env->vec_size);                                                    \
    }                                                                             \
    void HELPER(vp##name##_k##sz##_zero)(CPUTACHYUMState *env,                    \
                                  const uint32_t dst,                             \
                                  const uint32_t pred, const uint32_t src1)       \
    {                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
                                                                                  \
        memset(&env->temp1_vfpr, 0, SLEN);                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz) / 2; i++) {                   \
            env->temp1_vfpr.field[i] =                                            \
                fn(env->vfpr[src1].field[2*i], env->vfpr[src1].field[2*i + 1]);   \
        }                                                                         \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                         \
            env->vfpr[dst].field[i] =                                             \
                is_elem_selected(pred, mask, i, sz)                               \
                    ? env->temp1_vfpr.field[i] : 0;                               \
    }                                                                             \
    void HELPER(vp##name##_k##sz##_merge)(CPUTACHYUMState *env,                   \
                                  const uint32_t dst,                             \
                                  const uint32_t pred, const uint32_t src1)       \
    {                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
                                                                                  \
        memset(&env->temp1_vfpr, 0, SLEN);                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz) / 2; i++) {                   \
            env->temp1_vfpr.field[i] =                                            \
                fn(env->vfpr[src1].field[2*i], env->vfpr[src1].field[2*i + 1]);   \
        }                                                                         \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                         \
            if (is_elem_selected(pred, mask, i, sz))                              \
                env->vfpr[dst].field[i] = env->temp1_vfpr.field[i];               \
    }

/*
 * The destination has VRF_SZ##sz / 2 elements of field2 (each sz * 2 bits
 * wide).  The old masked_merge(sz*2, ...) call token-pasted its loop bound
 * into VRF_SZ##sz * 2 -- four times the destination's element count -- so
 * the masked commit loop ran off the end of both the staging register and
 * the destination; the split helpers bound the loop correctly.
 */
#define GEN_VEC_PAIR_HELPER_WIDEN(name, sz, field1, field2, fn)                   \
    void HELPER(v##name##_p0)(CPUTACHYUMState *env, const uint32_t dst,           \
                         const uint32_t pred, const uint32_t src1)                \
    {                                                                             \
        for (unsigned i = 0; i < VEC_LANES(env, sz) / 2; i++) {                   \
            field2 s1 = env->vfpr[src1].field1[2*i];                              \
            field2 s2 = env->vfpr[src1].field1[2*i + 1];                          \
            env->temp1_vfpr.field2[i] = fn(s1, s2);                               \
        }                                                                         \
        memcpy(&env->vfpr[dst].field2[0], &env->temp1_vfpr.field2[0],             \
               env->vec_size);                                                    \
    }                                                                             \
    void HELPER(v##name##_zero)(CPUTACHYUMState *env, const uint32_t dst,         \
                         const uint32_t pred, const uint32_t src1)                \
    {                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
                                                                                  \
        for (unsigned i = 0; i < VEC_LANES(env, sz) / 2; i++) {                   \
            field2 s1 = env->vfpr[src1].field1[2*i];                              \
            field2 s2 = env->vfpr[src1].field1[2*i + 1];                          \
            env->temp1_vfpr.field2[i] = fn(s1, s2);                               \
        }                                                                         \
        for (unsigned i = 0; i < VEC_LANES(env, sz) / 2; i++)                     \
            env->vfpr[dst].field2[i] =                                            \
                is_elem_selected(pred, mask, i, sz * 2)                           \
                    ? env->temp1_vfpr.field2[i] : 0;                              \
    }                                                                             \
    void HELPER(v##name##_merge)(CPUTACHYUMState *env, const uint32_t dst,        \
                         const uint32_t pred, const uint32_t src1)                \
    {                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
                                                                                  \
        for (unsigned i = 0; i < VEC_LANES(env, sz) / 2; i++) {                   \
            field2 s1 = env->vfpr[src1].field1[2*i];                              \
            field2 s2 = env->vfpr[src1].field1[2*i + 1];                          \
            env->temp1_vfpr.field2[i] = fn(s1, s2);                               \
        }                                                                         \
        for (unsigned i = 0; i < VEC_LANES(env, sz) / 2; i++)                     \
            if (is_elem_selected(pred, mask, i, sz * 2))                          \
                env->vfpr[dst].field2[i] = env->temp1_vfpr.field2[i];             \
    }

#define GEN_VEC_HELPER2_REG(name, sz, field, trim, fn)                                       \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,                \
                                    const uint32_t pred,                                     \
                                    const uint32_t src1, const uint32_t rb)                  \
    {                                                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                                    \
                                                                                             \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                                         \
            env->vfpr[dst].field[i] =                                                        \
                is_elem_selected(pred, mask, i, sz)                                          \
                    ? fn(env->vfpr[src1].field[i], env->gpr[rb] & trim) : 0;                 \
    }                                                                                        \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,               \
                                     const uint32_t pred,                                    \
                                     const uint32_t src1, const uint32_t rb)                 \
    {                                                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                                    \
                                                                                             \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                                         \
            if (is_elem_selected(pred, mask, i, sz))                                         \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i], env->gpr[rb] & trim); \
    }

#define GEN_VEC_HELPER2_IMM_MASK(name, sz, field, fn)                             \
    void HELPER(v##name##sz##imm_mask_zero)(CPUTACHYUMState *env,                 \
                                            const uint32_t dst,                   \
                                            const uint32_t pred,                  \
                                            const uint32_t src1,                  \
                                            const int32_t imm)                    \
    {                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                              \
            env->vfpr[dst].field[i] =                                             \
                is_elem_selected(pred, mask, i, sz)                               \
                    ? fn(env->vfpr[src1].field[i], imm) : 0;                      \
    }                                                                             \
    void HELPER(v##name##sz##imm_mask_merge)(CPUTACHYUMState *env,                \
                                             const uint32_t dst,                  \
                                             const uint32_t pred,                 \
                                             const uint32_t src1,                 \
                                             const int32_t imm)                   \
    {                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                              \
            if (is_elem_selected(pred, mask, i, sz))                              \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i], imm);      \
    }

#define GEN_VEC_HELPER3_IMM(name, sz, fn)                                      \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,    \
                             const uint32_t pred, const uint32_t src1,         \
                             const uint32_t src2, const uint32_t imm)          \
    {                                                                          \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                           \
            env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],             \
                                         env->vfpr[src2].u##sz[i],             \
                                         imm);                                 \
    }                                                                          \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,  \
                             const uint32_t pred, const uint32_t src1,         \
                             const uint32_t src2, const uint32_t imm)          \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                           \
            env->vfpr[dst].u##sz[i] =                                          \
                is_elem_selected(pred, mask, i, sz)                            \
                    ? fn(env->vfpr[src1].u##sz[i],                             \
                         env->vfpr[src2].u##sz[i],                             \
                         imm)                                                  \
                    : 0;                                                       \
    }                                                                          \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst, \
                             const uint32_t pred, const uint32_t src1,         \
                             const uint32_t src2, const uint32_t imm)          \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                           \
            if (is_elem_selected(pred, mask, i, sz))                           \
                env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],         \
                                             env->vfpr[src2].u##sz[i],         \
                                             imm);                             \
    }

/* The staging step shared by the three imm_lane variants below. */
#define GEN_VEC_HELPER3_IMM_LANE_STAGE(sz, fn)                                     \
        const uint32_t bits_count = imm * sz;                                      \
                                                                                   \
        memset(&env->temp1_vfpr, 0, SLEN);                                         \
        for (int i = 0; i < VEC_LANES(env, 128); i++)                              \
            env->temp1_vfpr.u128[i] = fn(env->vfpr[src1].u128[i],                  \
              env->vfpr[src2].u128[i], bits_count);

#define GEN_VEC_HELPER3_IMM_LANE(name, sz, field, fn)                              \
    void HELPER(v##name##sz##imm_lane_p0)(CPUTACHYUMState *env,                    \
                                       const uint32_t dst,                         \
                                       const uint32_t pred,                        \
                                       const uint32_t src1, const uint32_t src2,   \
                                       const uint32_t imm)                         \
    {                                                                              \
        GEN_VEC_HELPER3_IMM_LANE_STAGE(sz, fn)                                     \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                  \
    }                                                                              \
    void HELPER(v##name##sz##imm_lane_zero)(CPUTACHYUMState *env,                  \
                                       const uint32_t dst,                         \
                                       const uint32_t pred,                        \
                                       const uint32_t src1, const uint32_t src2,   \
                                       const uint32_t imm)                         \
    {                                                                              \
        GEN_VEC_HELPER3_IMM_LANE_STAGE(sz, fn)                                     \
        GEN_VEC_COMMIT_ZERO(sz, field)                                             \
    }                                                                              \
    void HELPER(v##name##sz##imm_lane_merge)(CPUTACHYUMState *env,                 \
                                       const uint32_t dst,                         \
                                       const uint32_t pred,                        \
                                       const uint32_t src1, const uint32_t src2,   \
                                       const uint32_t imm)                         \
    {                                                                              \
        GEN_VEC_HELPER3_IMM_LANE_STAGE(sz, fn)                                     \
        GEN_VEC_COMMIT_MERGE(sz, field)                                            \
    }

#define GEN_VEC_HELPER3_MASK(name, sz, field, fn)                             \
    void HELPER(v##name##sz##_mask_zero)(CPUTACHYUMState *env,                \
                                    const uint32_t dst,                       \
                                    const uint32_t pred, const uint32_t src1, \
                                    const uint32_t src2, const uint32_t src3) \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
                                                                              \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                          \
            env->vfpr[dst].field[i] =                                         \
                is_elem_selected(pred, mask, i, sz)                           \
                    ? fn(env->vfpr[src1].field[i],                            \
                         env->vfpr[src2].field[i],                            \
                         env->vfpr[src3].field[i])                            \
                    : 0;                                                      \
    }                                                                         \
    void HELPER(v##name##sz##_mask_merge)(CPUTACHYUMState *env,               \
                                    const uint32_t dst,                       \
                                    const uint32_t pred, const uint32_t src1, \
                                    const uint32_t src2, const uint32_t src3) \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
                                                                              \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                          \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] = fn(env->vfpr[src1].field[i],        \
                                             env->vfpr[src2].field[i],        \
                                             env->vfpr[src3].field[i]);       \
    }

#define GEN_shle(dst, src, idx, sz)                         \
    do {                                                    \
        uint32_t tmp_idx = (idx) % VEC_LANES(env, sz);      \
        uint32_t rem_idx = VEC_LANES(env, sz) - tmp_idx;    \
                                                            \
        memcpy(&dst[tmp_idx], src, rem_idx * SZ_BYTES(sz)); \
        memset(dst, 0, tmp_idx * SZ_BYTES(sz));             \
    } while (0)

#define GEN_shre(dst, src, idx, sz)                         \
    do {                                                    \
        uint32_t tmp_idx = (idx) % VEC_LANES(env, sz);      \
        uint32_t rem_idx = VEC_LANES(env, sz) - tmp_idx;    \
                                                            \
        memcpy(dst, &src[tmp_idx], rem_idx * SZ_BYTES(sz)); \
        memset(&dst[rem_idx], 0, tmp_idx * SZ_BYTES(sz));   \
    } while (0)

#define GEN_role(dst, src, idx, sz)                         \
    do {                                                    \
        uint32_t tmp_idx = (idx) % VEC_LANES(env, sz);      \
        uint32_t rem_idx = VEC_LANES(env, sz) - tmp_idx;    \
                                                            \
        memcpy(dst, &src[rem_idx], tmp_idx * SZ_BYTES(sz)); \
        memcpy(&dst[tmp_idx], src, rem_idx * SZ_BYTES(sz)); \
    } while (0)

#define GEN_rore(dst, src, idx, sz)                         \
    do {                                                    \
        uint32_t tmp_idx = (idx) % VEC_LANES(env, sz);      \
        uint32_t rem_idx = VEC_LANES(env, sz) - tmp_idx;    \
                                                            \
        memcpy(&dst[rem_idx], src, tmp_idx * SZ_BYTES(sz)); \
        memcpy(dst, &src[tmp_idx], rem_idx * SZ_BYTES(sz)); \
    } while (0)

#define GEN_VEC_HELPER1_IM_VECTOR(name, sz, field)                               \
    void HELPER(v##name##sz##imm_mask_zero)(CPUTACHYUMState *env,                \
                                       const uint32_t dst,                       \
                                       const uint32_t pred,                      \
                                       const uint32_t src1, const uint32_t idx)  \
    {                                                                            \
        TachyumVectorReg tmp_reg;                                                \
        const PRED_T mask = env->predr[pred & PRED_mask];                        \
                                                                                 \
        GEN_##name(tmp_reg.field, env->vfpr[src1].field, idx, sz);               \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                        \
            env->vfpr[dst].field[i] =                                            \
                is_elem_selected(pred, mask, i, sz) ? tmp_reg.field[i] : 0;      \
    }                                                                            \
    void HELPER(v##name##sz##imm_mask_merge)(CPUTACHYUMState *env,               \
                                       const uint32_t dst,                       \
                                       const uint32_t pred,                      \
                                       const uint32_t src1, const uint32_t idx)  \
    {                                                                            \
        TachyumVectorReg tmp_reg;                                                \
        const PRED_T mask = env->predr[pred & PRED_mask];                        \
                                                                                 \
        GEN_##name(tmp_reg.field, env->vfpr[src1].field, idx, sz);               \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                        \
            if (is_elem_selected(pred, mask, i, sz))                             \
                env->vfpr[dst].field[i] = tmp_reg.field[i];                      \
    }

#define GEN_VEC_HELPER1_VECTOR(name, sz, field)                             \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst, \
                             const uint32_t pred,                           \
                             const uint32_t src1, const uint32_t rb)        \
    {                                                                       \
        TachyumVectorReg tmp_reg;                                           \
                                                                            \
        GEN_##name(tmp_reg.field, env->vfpr[src1].field, env->gpr[rb], sz); \
        memcpy(&env->vfpr[dst].field[0], &tmp_reg.field[0],                 \
               env->vec_size);                                              \
    }                                                                       \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env,                   \
                             const uint32_t dst,                            \
                             const uint32_t pred,                           \
                             const uint32_t src1, const uint32_t rb)        \
    {                                                                       \
        TachyumVectorReg tmp_reg;                                           \
        const PRED_T mask = env->predr[pred & PRED_mask];                   \
                                                                            \
        GEN_##name(tmp_reg.field, env->vfpr[src1].field, env->gpr[rb], sz); \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                   \
            env->vfpr[dst].field[i] =                                       \
                is_elem_selected(pred, mask, i, sz) ? tmp_reg.field[i] : 0; \
    }                                                                       \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env,                  \
                             const uint32_t dst,                            \
                             const uint32_t pred,                           \
                             const uint32_t src1, const uint32_t rb)        \
    {                                                                       \
        TachyumVectorReg tmp_reg;                                           \
        const PRED_T mask = env->predr[pred & PRED_mask];                   \
                                                                            \
        GEN_##name(tmp_reg.field, env->vfpr[src1].field, env->gpr[rb], sz); \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                   \
            if (is_elem_selected(pred, mask, i, sz))                        \
                env->vfpr[dst].field[i] = tmp_reg.field[i];                 \
    }

#define GEN_VEC_SHF(name, sz, lane)                                                                  \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,            \
                      const uint32_t src1, const uint32_t src2)                                      \
    {                                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                                               \
        const unsigned imask = (lane ? 128/sz : dst_elems) - 1;                                      \
        unsigned offs = 0;                                                                           \
                                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                                   \
            if (lane && i >= offs + (imask + 1))                                                     \
                offs += (imask + 1);                                                                 \
            env->temp1_vfpr.u##sz[i] =                                                               \
                env->vfpr[src1].u##sz[(env->vfpr[src2].u##sz[i] & imask) + offs];                    \
        }                                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */                    \
    }                                                                                                \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,          \
                      const uint32_t src1, const uint32_t src2)                                      \
    {                                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                                               \
        const unsigned imask = (lane ? 128/sz : dst_elems) - 1;                                      \
        const PRED_T mask = env->predr[pred & PRED_mask];                                            \
        unsigned offs = 0;                                                                           \
                                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                                   \
            if (lane && i >= offs + (imask + 1))                                                     \
                offs += (imask + 1);                                                                 \
            if (is_elem_selected(pred, mask, i, sz))                                                 \
                env->temp1_vfpr.u##sz[i] =                                                           \
                    env->vfpr[src1].u##sz[(env->vfpr[src2].u##sz[i] & imask) + offs];                \
            else                                                                                     \
                env->temp1_vfpr.u##sz[i] = 0;                                                        \
        }                                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */                    \
    }                                                                                                \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,         \
                      const uint32_t src1, const uint32_t src2)                                      \
    {                                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                                               \
        const unsigned imask = (lane ? 128/sz : dst_elems) - 1;                                      \
        const PRED_T mask = env->predr[pred & PRED_mask];                                            \
        unsigned offs = 0;                                                                           \
                                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                                   \
            if (lane && i >= offs + (imask + 1))                                                     \
                offs += (imask + 1);                                                                 \
            if (is_elem_selected(pred, mask, i, sz))                                                 \
                env->temp1_vfpr.u##sz[i] =                                                           \
                    env->vfpr[src1].u##sz[(env->vfpr[src2].u##sz[i] & imask) + offs];                \
            else                                                                                     \
                env->temp1_vfpr.u##sz[i] = env->vfpr[dst].u##sz[i];                                  \
        }                                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */                    \
    }

#define GEN_VEC_SHF_TRIM(name, sz)                                                                   \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,            \
                      const uint32_t src1, const uint32_t src2, const uint32_t trim)                 \
    {                                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                                               \
        const unsigned imask = (dst_elems - 1) >> trim;                                              \
                                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++)                                                     \
            env->temp1_vfpr.u##sz[i] =                                                               \
                env->vfpr[src1].u##sz[(env->vfpr[src2].u##sz[i] & imask)];                           \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */                    \
    }                                                                                                \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,          \
                      const uint32_t src1, const uint32_t src2, const uint32_t trim)                 \
    {                                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                                               \
        const unsigned imask = (dst_elems - 1) >> trim;                                              \
        const PRED_T mask = env->predr[pred & PRED_mask];                                            \
                                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                                   \
            if (is_elem_selected(pred, mask, i, sz))                                                 \
                env->temp1_vfpr.u##sz[i] =                                                           \
                    env->vfpr[src1].u##sz[(env->vfpr[src2].u##sz[i] & imask)];                       \
            else                                                                                     \
                env->temp1_vfpr.u##sz[i] = 0;                                                        \
        }                                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */                    \
    }                                                                                                \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,         \
                      const uint32_t src1, const uint32_t src2, const uint32_t trim)                 \
    {                                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                                               \
        const unsigned imask = (dst_elems - 1) >> trim;                                              \
        const PRED_T mask = env->predr[pred & PRED_mask];                                            \
                                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                                   \
            if (is_elem_selected(pred, mask, i, sz))                                                 \
                env->temp1_vfpr.u##sz[i] =                                                           \
                    env->vfpr[src1].u##sz[(env->vfpr[src2].u##sz[i] & imask)];                       \
            else                                                                                     \
                env->temp1_vfpr.u##sz[i] = env->vfpr[dst].u##sz[i];                                  \
        }                                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */                    \
    }

#define GEN_VEC_SHF_2(name, sz, lane)                                                 \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst,                  \
                      const uint32_t pred,                                            \
                      const uint32_t src1, const uint32_t src2, const uint32_t src3,  \
                      const uint32_t zero2)                                           \
    {                                                                                 \
        const unsigned dst_elems = VEC_LANES(env, sz);                                \
        const unsigned imask = 2*(lane ? 128/sz : dst_elems) - 1;                     \
        const unsigned imask1 = (lane ? 128/sz : dst_elems) - 1;                      \
        unsigned offs = 0;                                                            \
        static const u##sz zero[SLEN_##sz] = { 0 };                                   \
        const u##sz *v2 = zero2 ? zero : env->vfpr[src2].u##sz;                       \
                                                                                      \
        for (unsigned i = 0; i < dst_elems; i++) {                                    \
            unsigned from_elem = env->vfpr[src3].u##sz[i] & imask;                    \
                                                                                      \
            if (lane)                                                                 \
                offs = i & ~imask1;                                                   \
            env->temp1_vfpr.u##sz[i] =                                                \
                from_elem <= imask1 ? env->vfpr[src1].u##sz[from_elem + offs]         \
                                    : v2[(from_elem & imask1) + offs];                \
        }                                                                             \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */     \
    }                                                                                 \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst,                \
                      const uint32_t pred,                                            \
                      const uint32_t src1, const uint32_t src2, const uint32_t src3,  \
                      const uint32_t zero2)                                           \
    {                                                                                 \
        const unsigned dst_elems = VEC_LANES(env, sz);                                \
        const unsigned imask = 2*(lane ? 128/sz : dst_elems) - 1;                     \
        const unsigned imask1 = (lane ? 128/sz : dst_elems) - 1;                      \
        unsigned offs = 0;                                                            \
        static const u##sz zero[SLEN_##sz] = { 0 };                                   \
        const u##sz *v2 = zero2 ? zero : env->vfpr[src2].u##sz;                       \
        const PRED_T mask = env->predr[pred & PRED_mask];                             \
                                                                                      \
        for (unsigned i = 0; i < dst_elems; i++) {                                    \
            if (is_elem_selected(pred, mask, i, sz)) {                                \
                unsigned from_elem = env->vfpr[src3].u##sz[i] & imask;                \
                                                                                      \
                if (lane)                                                             \
                    offs = i & ~imask1;                                               \
                env->temp1_vfpr.u##sz[i] =                                            \
                    from_elem <= imask1 ? env->vfpr[src1].u##sz[from_elem + offs]     \
                                        : v2[(from_elem & imask1) + offs];            \
            } else                                                                    \
                env->temp1_vfpr.u##sz[i] = 0;                                         \
        }                                                                             \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */     \
    }                                                                                 \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst,               \
                      const uint32_t pred,                                            \
                      const uint32_t src1, const uint32_t src2, const uint32_t src3,  \
                      const uint32_t zero2)                                           \
    {                                                                                 \
        const unsigned dst_elems = VEC_LANES(env, sz);                                \
        const unsigned imask = 2*(lane ? 128/sz : dst_elems) - 1;                     \
        const unsigned imask1 = (lane ? 128/sz : dst_elems) - 1;                      \
        unsigned offs = 0;                                                            \
        static const u##sz zero[SLEN_##sz] = { 0 };                                   \
        const u##sz *v2 = zero2 ? zero : env->vfpr[src2].u##sz;                       \
        const PRED_T mask = env->predr[pred & PRED_mask];                             \
                                                                                      \
        for (unsigned i = 0; i < dst_elems; i++) {                                    \
            if (is_elem_selected(pred, mask, i, sz)) {                                \
                unsigned from_elem = env->vfpr[src3].u##sz[i] & imask;                \
                                                                                      \
                if (lane)                                                             \
                    offs = i & ~imask1;                                               \
                env->temp1_vfpr.u##sz[i] =                                            \
                    from_elem <= imask1 ? env->vfpr[src1].u##sz[from_elem + offs]     \
                                        : v2[(from_elem & imask1) + offs];            \
            } else                                                                    \
                env->temp1_vfpr.u##sz[i] = env->vfpr[dst].u##sz[i];                   \
        }                                                                             \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */     \
    }

#define GEN_VEC_SHF_2_TRIM(name, sz)                                                 \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst,                 \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t src3, \
                      const uint32_t trim)                                           \
    {                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                               \
        const unsigned imask = (2*dst_elems - 1) >> trim;                            \
        const unsigned imask1 = (dst_elems - 1) >> trim;                             \
        static const u##sz zero[SLEN_##sz] = { 0 };                                  \
        /* src2 == ~0 is the zeroing (VSHFZ) flavor: second table half is zeros. */  \
        const u##sz *v2 = src2 == (uint32_t)-1 ? zero : env->vfpr[src2].u##sz;       \
                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                   \
            unsigned from_elem = env->vfpr[src3].u##sz[i] & imask;                   \
                                                                                     \
            env->temp1_vfpr.u##sz[i] =                                               \
                from_elem <= imask1 ? env->vfpr[src1].u##sz[from_elem]               \
                                    : v2[from_elem & imask1];                        \
        }                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */    \
    }                                                                                \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst,               \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t src3, \
                      const uint32_t trim)                                           \
    {                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                               \
        const unsigned imask = (2*dst_elems - 1) >> trim;                            \
        const unsigned imask1 = (dst_elems - 1) >> trim;                             \
        static const u##sz zero[SLEN_##sz] = { 0 };                                  \
        const u##sz *v2 = src2 == (uint32_t)-1 ? zero : env->vfpr[src2].u##sz;       \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                   \
            if (is_elem_selected(pred, mask, i, sz)) {                               \
                unsigned from_elem = env->vfpr[src3].u##sz[i] & imask;               \
                                                                                     \
                env->temp1_vfpr.u##sz[i] =                                           \
                    from_elem <= imask1 ? env->vfpr[src1].u##sz[from_elem]           \
                                        : v2[from_elem & imask1];                    \
            } else                                                                   \
                env->temp1_vfpr.u##sz[i] = 0;                                        \
        }                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */    \
    }                                                                                \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst,              \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t src3, \
                      const uint32_t trim)                                           \
    {                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                               \
        const unsigned imask = (2*dst_elems - 1) >> trim;                            \
        const unsigned imask1 = (dst_elems - 1) >> trim;                             \
        static const u##sz zero[SLEN_##sz] = { 0 };                                  \
        const u##sz *v2 = src2 == (uint32_t)-1 ? zero : env->vfpr[src2].u##sz;       \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                   \
            if (is_elem_selected(pred, mask, i, sz)) {                               \
                unsigned from_elem = env->vfpr[src3].u##sz[i] & imask;               \
                                                                                     \
                env->temp1_vfpr.u##sz[i] =                                           \
                    from_elem <= imask1 ? env->vfpr[src1].u##sz[from_elem]           \
                                        : v2[from_elem & imask1];                    \
            } else                                                                   \
                env->temp1_vfpr.u##sz[i] = env->vfpr[dst].u##sz[i];                  \
        }                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size); /* Use SLEN? */    \
    }

#define GEN_VEC_SHFL_IMM(name, sz)                                                                          \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,                   \
                               const uint32_t src, const uint32_t imm)                                      \
    {                                                                                                       \
        const unsigned dst_elems = VEC_LANES(env, sz);                                                      \
        const unsigned num_elements = sz == 16 ? 8 : sz == 32 ? 4 : 2;                                      \
        const unsigned num_sel_bits = sz == 16 ? 3 : sz == 32 ? 2 : 1;                                      \
        const unsigned sel_mask     = num_elements - 1;                                                     \
        unsigned offs = 0;                                                                                  \
                                                                                                            \
        for (unsigned i = 0; i < dst_elems; i++) {                                                          \
            if (i >= offs + num_elements)                                                                   \
                offs += num_elements;                                                                       \
            env->temp1_vfpr.u##sz[i] =                                                                      \
                env->vfpr[src].u##sz[((imm >> (num_sel_bits * (i & sel_mask))) & sel_mask) + offs];         \
        }                                                                                                   \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                           \
    }                                                                                                       \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,                 \
                               const uint32_t src, const uint32_t imm)                                      \
    {                                                                                                       \
        const unsigned dst_elems = VEC_LANES(env, sz);                                                      \
        const unsigned num_elements = sz == 16 ? 8 : sz == 32 ? 4 : 2;                                      \
        const unsigned num_sel_bits = sz == 16 ? 3 : sz == 32 ? 2 : 1;                                      \
        const unsigned sel_mask     = num_elements - 1;                                                     \
        const PRED_T mask = env->predr[pred & PRED_mask];                                                   \
        unsigned offs = 0;                                                                                  \
                                                                                                            \
        for (unsigned i = 0; i < dst_elems; i++) {                                                          \
            if (i >= offs + num_elements)                                                                   \
                offs += num_elements;                                                                       \
            if (is_elem_selected(pred, mask, i, sz))                                                        \
                env->temp1_vfpr.u##sz[i] =                                                                  \
                    env->vfpr[src].u##sz[((imm >> (num_sel_bits * (i & sel_mask))) & sel_mask) + offs];     \
            else                                                                                            \
                env->temp1_vfpr.u##sz[i] = 0;                                                               \
        }                                                                                                   \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                           \
    }                                                                                                       \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst, const uint32_t pred,                \
                               const uint32_t src, const uint32_t imm)                                      \
    {                                                                                                       \
        const unsigned dst_elems = VEC_LANES(env, sz);                                                      \
        const unsigned num_elements = sz == 16 ? 8 : sz == 32 ? 4 : 2;                                      \
        const unsigned num_sel_bits = sz == 16 ? 3 : sz == 32 ? 2 : 1;                                      \
        const unsigned sel_mask     = num_elements - 1;                                                     \
        const PRED_T mask = env->predr[pred & PRED_mask];                                                   \
        unsigned offs = 0;                                                                                  \
                                                                                                            \
        for (unsigned i = 0; i < dst_elems; i++) {                                                          \
            if (i >= offs + num_elements)                                                                   \
                offs += num_elements;                                                                       \
            if (is_elem_selected(pred, mask, i, sz))                                                        \
                env->temp1_vfpr.u##sz[i] =                                                                  \
                    env->vfpr[src].u##sz[((imm >> (num_sel_bits * (i & sel_mask))) & sel_mask) + offs];     \
            else                                                                                            \
                env->temp1_vfpr.u##sz[i] = env->vfpr[dst].u##sz[i];                                         \
        }                                                                                                   \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                           \
    }

#define GEN_VEC_SHFL_2_IMM(name, sz)                                                       \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst,                       \
                      const uint32_t pred,                                                 \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm,        \
                      const uint32_t zero2)                                                \
    {                                                                                      \
        const unsigned dst_elems = VEC_LANES(env, sz);                                     \
        const unsigned num_elements = 128/sz;                                              \
        const unsigned num_sel_bits = __builtin_ctz(num_elements) + 1;                     \
        const unsigned imask        = 2*128/sz - 1;                                        \
        const unsigned imask1       = 128/sz - 1;                                          \
        unsigned offs = 0;                                                                 \
        static const u##sz zero[SLEN_##sz] = { 0 };                                        \
        const u##sz *v2 = zero2 ? zero : env->vfpr[src2].u##sz;                            \
                                                                                           \
        for (unsigned i = 0; i < dst_elems; i++) {                                         \
            unsigned from_elem = (imm >> (num_sel_bits * (i & imask1))) & imask;           \
                                                                                           \
            if (i >= offs + num_elements)                                                  \
                offs += num_elements;                                                      \
            env->temp1_vfpr.u##sz[i] =                                                     \
                from_elem < num_elements ? env->vfpr[src1].u##sz[from_elem + offs]         \
                                         : v2[(from_elem & imask1) + offs];                \
        }                                                                                  \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                          \
    }                                                                                      \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst,                     \
                      const uint32_t pred,                                                 \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm,        \
                      const uint32_t zero2)                                                \
    {                                                                                      \
        const unsigned dst_elems = VEC_LANES(env, sz);                                     \
        const unsigned num_elements = 128/sz;                                              \
        const unsigned num_sel_bits = __builtin_ctz(num_elements) + 1;                     \
        const unsigned imask        = 2*128/sz - 1;                                        \
        const unsigned imask1       = 128/sz - 1;                                          \
        unsigned offs = 0;                                                                 \
        static const u##sz zero[SLEN_##sz] = { 0 };                                        \
        const u##sz *v2 = zero2 ? zero : env->vfpr[src2].u##sz;                            \
        const PRED_T mask = env->predr[pred & PRED_mask];                                  \
                                                                                           \
        for (unsigned i = 0; i < dst_elems; i++) {                                         \
            unsigned from_elem = (imm >> (num_sel_bits * (i & imask1))) & imask;           \
                                                                                           \
            if (i >= offs + num_elements)                                                  \
                offs += num_elements;                                                      \
            if (is_elem_selected(pred, mask, i, sz))                                       \
                env->temp1_vfpr.u##sz[i] =                                                 \
                    from_elem < num_elements ? env->vfpr[src1].u##sz[from_elem + offs]     \
                                             : v2[(from_elem & imask1) + offs];            \
            else                                                                           \
                env->temp1_vfpr.u##sz[i] = 0;                                              \
        }                                                                                  \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                          \
    }                                                                                      \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst,                    \
                      const uint32_t pred,                                                 \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm,        \
                      const uint32_t zero2)                                                \
    {                                                                                      \
        const unsigned dst_elems = VEC_LANES(env, sz);                                     \
        const unsigned num_elements = 128/sz;                                              \
        const unsigned num_sel_bits = __builtin_ctz(num_elements) + 1;                     \
        const unsigned imask        = 2*128/sz - 1;                                        \
        const unsigned imask1       = 128/sz - 1;                                          \
        unsigned offs = 0;                                                                 \
        static const u##sz zero[SLEN_##sz] = { 0 };                                        \
        const u##sz *v2 = zero2 ? zero : env->vfpr[src2].u##sz;                            \
        const PRED_T mask = env->predr[pred & PRED_mask];                                  \
                                                                                           \
        for (unsigned i = 0; i < dst_elems; i++) {                                         \
            unsigned from_elem = (imm >> (num_sel_bits * (i & imask1))) & imask;           \
                                                                                           \
            if (i >= offs + num_elements)                                                  \
                offs += num_elements;                                                      \
            if (is_elem_selected(pred, mask, i, sz))                                       \
                env->temp1_vfpr.u##sz[i] =                                                 \
                    from_elem < num_elements ? env->vfpr[src1].u##sz[from_elem + offs]     \
                                             : v2[(from_elem & imask1) + offs];            \
            else                                                                           \
                env->temp1_vfpr.u##sz[i] = env->vfpr[dst].u##sz[i];                        \
        }                                                                                  \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                          \
    }

/* The staging step shared by the three vshfq_1 variants below. */
#define GEN_VEC_VSHFQ_1_STAGE                                                        \
        unsigned p0 = (imm >> 0) & 0x3;                                              \
        unsigned p1 = (imm >> 2) & 0x3;                                              \
        unsigned p2 = (imm >> 4) & 0x3;                                              \
        unsigned p3 = (imm >> 6) & 0x3;                                              \
        TachyumVectorReg temp = {0};                                                 \
                                                                                     \
        switch (env->vec_size) {                                                     \
        case  32:                                                                    \
            temp.u64[0] = env->vfpr[src1].u64[p0];                                   \
            temp.u64[1] = env->vfpr[src1].u64[p1];                                   \
            temp.u64[2] = env->vfpr[src1].u64[p2];                                   \
            temp.u64[3] = env->vfpr[src1].u64[p3];                                   \
            break;                                                                   \
        case  64:                                                                    \
            temp.u128[0] = env->vfpr[src1].u128[p0];                                 \
            temp.u128[1] = env->vfpr[src1].u128[p1];                                 \
            temp.u128[2] = env->vfpr[src1].u128[p2];                                 \
            temp.u128[3] = env->vfpr[src1].u128[p3];                                 \
            break;                                                                   \
        case 128:                                                                    \
            temp.u128[0] = env->vfpr[src1].u128[p0<<1 | 0];                          \
            temp.u128[1] = env->vfpr[src1].u128[p0<<1 | 1];                          \
            temp.u128[2] = env->vfpr[src1].u128[p1<<1 | 0];                          \
            temp.u128[3] = env->vfpr[src1].u128[p1<<1 | 1];                          \
            temp.u128[4] = env->vfpr[src1].u128[p2<<1 | 0];                          \
            temp.u128[5] = env->vfpr[src1].u128[p2<<1 | 1];                          \
            temp.u128[6] = env->vfpr[src1].u128[p3<<1 | 0];                          \
            temp.u128[7] = env->vfpr[src1].u128[p3<<1 | 1];                          \
            break;                                                                   \
        default:                                                                     \
            assert(0);                                                               \
        }

#define GEN_VEC_VSHFQ_1(name, sz)                                                    \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst,                 \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t imm)                       \
    {                                                                                \
        GEN_VEC_VSHFQ_1_STAGE                                                        \
        memcpy(&env->vfpr[dst].u##sz[0], &temp.u##sz[0], env->vec_size);             \
    }                                                                                \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst,               \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t imm)                       \
    {                                                                                \
        GEN_VEC_VSHFQ_1_STAGE                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            env->vfpr[dst].u##sz[i] =                                                \
                is_elem_selected(pred, mask, i, sz) ? temp.u##sz[i] : 0;             \
    }                                                                                \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst,              \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t imm)                       \
    {                                                                                \
        GEN_VEC_VSHFQ_1_STAGE                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            if (is_elem_selected(pred, mask, i, sz))                                 \
                env->vfpr[dst].u##sz[i] = temp.u##sz[i];                             \
    }


/* The staging step shared by the three vshfq variants below. */
#define GEN_VEC_VSHFQ_STAGE                                                          \
        unsigned s0 = (imm >> 0) & 0x7;                                              \
        unsigned s1 = (imm >> 3) & 0x7;                                              \
        unsigned s2 = (imm >> 6) & 0x7;                                              \
        unsigned s3 = (imm >> 9) & 0x7;                                              \
                                                                                     \
        unsigned p0 = (imm >> 0) & 0x3;                                              \
        unsigned p1 = (imm >> 3) & 0x3;                                              \
        unsigned p2 = (imm >> 6) & 0x3;                                              \
        unsigned p3 = (imm >> 9) & 0x3;                                              \
                                                                                     \
        static const u128 zero[SLEN_128] = { 0 };                                    \
        const u128 *v1 = env->vfpr[src1].u128;                                       \
        const u128 *v2 = zero2 ? zero : env->vfpr[src2].u128;                        \
                                                                                     \
        TachyumVectorReg temp = { 0 };                                               \
                                                                                     \
        switch (env->vec_size) {                                                     \
        case  32: {                                                                  \
            static const u64 zero64[SLEN_64] = { 0 };                                \
            const u64 *v1_64 = env->vfpr[src1].u64;                                  \
            const u64 *v2_64 = zero2 ? zero64 : env->vfpr[src2].u64;                 \
                                                                                     \
            temp.u64[0] = s0 < 4 ? v1_64[p0] : v2_64[p0];                            \
            temp.u64[1] = s1 < 4 ? v1_64[p1] : v2_64[p1];                            \
            temp.u64[2] = s2 < 4 ? v1_64[p2] : v2_64[p2];                            \
            temp.u64[3] = s3 < 4 ? v1_64[p3] : v2_64[p3];                            \
            break;                                                                   \
        }                                                                            \
        case  64:                                                                    \
            temp.u128[0] = s0 < 4 ? v1[p0] : v2[p0];                                 \
            temp.u128[1] = s1 < 4 ? v1[p1] : v2[p1];                                 \
            temp.u128[2] = s2 < 4 ? v1[p2] : v2[p2];                                 \
            temp.u128[3] = s3 < 4 ? v1[p3] : v2[p3];                                 \
            break;                                                                   \
        case 128:                                                                    \
            temp.u128[0] = s0 < 4 ? v1[p0<<1 | 0] : v2[p0<<1 | 0];                   \
            temp.u128[1] = s0 < 4 ? v1[p0<<1 | 1] : v2[p0<<1 | 1];                   \
            temp.u128[2] = s1 < 4 ? v1[p1<<1 | 0] : v2[p1<<1 | 0];                   \
            temp.u128[3] = s1 < 4 ? v1[p1<<1 | 1] : v2[p1<<1 | 1];                   \
            temp.u128[4] = s2 < 4 ? v1[p2<<1 | 0] : v2[p2<<1 | 0];                   \
            temp.u128[5] = s2 < 4 ? v1[p2<<1 | 1] : v2[p2<<1 | 1];                   \
            temp.u128[6] = s3 < 4 ? v1[p3<<1 | 0] : v2[p3<<1 | 0];                   \
            temp.u128[7] = s3 < 4 ? v1[p3<<1 | 1] : v2[p3<<1 | 1];                   \
            break;                                                                   \
        default:                                                                     \
            assert(0);                                                               \
        }

#define GEN_VEC_VSHFQ(name, sz)                                                      \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst,                 \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm,  \
                      const uint32_t zero2)                                          \
    {                                                                                \
        GEN_VEC_VSHFQ_STAGE                                                          \
        memcpy(&env->vfpr[dst].u##sz[0], &temp.u##sz[0], env->vec_size);             \
    }                                                                                \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst,               \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm,  \
                      const uint32_t zero2)                                          \
    {                                                                                \
        GEN_VEC_VSHFQ_STAGE                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            env->vfpr[dst].u##sz[i] =                                                \
                is_elem_selected(pred, mask, i, sz) ? temp.u##sz[i] : 0;             \
    }                                                                                \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst,              \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm,  \
                      const uint32_t zero2)                                          \
    {                                                                                \
        GEN_VEC_VSHFQ_STAGE                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            if (is_elem_selected(pred, mask, i, sz))                                 \
                env->vfpr[dst].u##sz[i] = temp.u##sz[i];                             \
    }

/* The staging step shared by the three vshflp variants below. */
#define GEN_VEC_VSHFLP_STAGE(sz)                                                     \
        const unsigned dst_elems = VEC_LANES(env, sz);                               \
                                                                                     \
        TachyumVectorReg temp;                                                       \
        for (unsigned i = 0; i < dst_elems; i++) {                                   \
            unsigned el = (i & ~1) + ((imm >> (2 * (i & 1))) & 1);                   \
            uint32_t src = ((imm >> (2 * (i & 1) + 1)) & 1) ? src2 : src1;           \
            temp.u##sz[i] = env->vfpr[src].u##sz[el];                                \
        }

#define GEN_VEC_VSHFLP(name, sz)                                                     \
    void HELPER(name##_p0)(CPUTACHYUMState *env, const uint32_t dst,                 \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm)  \
    {                                                                                \
        GEN_VEC_VSHFLP_STAGE(sz)                                                     \
        memcpy(&env->vfpr[dst].u##sz[0], &temp.u##sz[0], env->vec_size);             \
    }                                                                                \
    void HELPER(name##_zero)(CPUTACHYUMState *env, const uint32_t dst,               \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm)  \
    {                                                                                \
        GEN_VEC_VSHFLP_STAGE(sz)                                                     \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            env->vfpr[dst].u##sz[i] =                                                \
                is_elem_selected(pred, mask, i, sz) ? temp.u##sz[i] : 0;             \
    }                                                                                \
    void HELPER(name##_merge)(CPUTACHYUMState *env, const uint32_t dst,              \
                      const uint32_t pred,                                           \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm)  \
    {                                                                                \
        GEN_VEC_VSHFLP_STAGE(sz)                                                     \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            if (is_elem_selected(pred, mask, i, sz))                                 \
                env->vfpr[dst].u##sz[i] = temp.u##sz[i];                             \
    }

#define GEN_VEC_VSHFLP_NOMASK(name, sz)                                              \
    void HELPER(name)(CPUTACHYUMState *env, const uint32_t dst,                      \
                      const uint32_t src1, const uint32_t src2, const uint32_t imm)  \
    {                                                                                \
        const unsigned dst_elems = VEC_LANES(env, sz);                               \
                                                                                     \
        for (unsigned i = 0; i < dst_elems; i++) {                                   \
            unsigned el = (i & ~1) + ((imm >> (2 * (i & 1))) & 1);                   \
            uint32_t src = ((imm >> (2 * (i & 1) + 1)) & 1) ? src2 : src1;           \
            env->temp1_vfpr.u##sz[i] = env->vfpr[src].u##sz[el];                     \
        }                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                    \
    }

// Vector Pack with Unsigned Saturation
#define GEN_VEC_VPCK_pck(a, sz)     ((a) > UINT##sz##_MAX ? UINT##sz##_MAX : (a))

// Vector Pack with Signed Saturation
#define GEN_VEC_VPCK_pcks(a, sz)    ((a) > INT##sz##_MAX ? INT##sz##_MAX : \
                                    (a) < INT##sz##_MIN ? INT##sz##_MIN : (a))

// Vector Pack with Signed to Unsigned Saturation
#define GEN_VEC_VPCK_pcksu(a, sz)    ((a) > UINT##sz##_MAX ? UINT##sz##_MAX : \
                                     (a) < 0 ? 0 : (a))

#define PREDICATE_IS_ENABLED(p, idx, bsz) ((p) & ((PRED_T)1 << (idx) * ((bsz) / 8)))

/*
 * The packed results land in the lower half of the destination; the upper
 * half is 0 under p0 and in zeroing mode.  In merge mode an upper-half
 * element keeps the destination's value where it is NOT selected, and is
 * zeroed where it is selected.
 */
#define GEN_VEC_VPCK1(name, dst_sz, dst_field, src_sz, src_field)                                             \
    void HELPER(v##name##1_##dst_sz##_##src_sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,                \
                                                const uint32_t pred, const uint32_t src1)                     \
    {                                                                                                         \
        const unsigned half = VEC_LANES(env, dst_sz) >> 1;                                                    \
                                                                                                              \
        for (unsigned i = 0; i < half; i++) {                                                                 \
            env->temp1_vfpr.dst_field[i] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[i], dst_sz);         \
            env->temp1_vfpr.dst_field[i + half] = 0;                                                          \
        }                                                                                                     \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                             \
    }                                                                                                         \
    void HELPER(v##name##1_##dst_sz##_##src_sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,              \
                                                const uint32_t pred, const uint32_t src1)                     \
    {                                                                                                         \
        const unsigned half = VEC_LANES(env, dst_sz) >> 1;                                                    \
        const PRED_T mask = env->predr[pred & PRED_mask];                                                     \
                                                                                                              \
        for (unsigned i = 0; i < half; i++) {                                                                 \
            if (is_elem_selected(pred, mask, i, dst_sz))                                                      \
                env->temp1_vfpr.dst_field[i] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[i], dst_sz);     \
            else                                                                                              \
                env->temp1_vfpr.dst_field[i] = 0;                                                             \
            env->temp1_vfpr.dst_field[i + half] = 0;                                                          \
        }                                                                                                     \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                             \
    }                                                                                                         \
    void HELPER(v##name##1_##dst_sz##_##src_sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,             \
                                                const uint32_t pred, const uint32_t src1)                     \
    {                                                                                                         \
        const unsigned half = VEC_LANES(env, dst_sz) >> 1;                                                    \
        const PRED_T mask = env->predr[pred & PRED_mask];                                                     \
                                                                                                              \
        for (unsigned i = 0; i < half; i++) {                                                                 \
            if (is_elem_selected(pred, mask, i, dst_sz))                                                      \
                env->temp1_vfpr.dst_field[i] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[i], dst_sz);     \
            else                                                                                              \
                env->temp1_vfpr.dst_field[i] = env->vfpr[dst].dst_field[i];                                   \
            if (is_elem_selected(pred, mask, i + half, dst_sz))                                               \
                env->temp1_vfpr.dst_field[i + half] = 0;                                                      \
            else                                                                                              \
                env->temp1_vfpr.dst_field[i + half] = env->vfpr[dst].dst_field[i + half];                     \
        }                                                                                                     \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                             \
    }

#define GEN_VEC_VPCK(name, dst_sz, dst_field, src_sz, src_field)                                                     \
    void HELPER(v##name##dst_sz##_##src_sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,                           \
                                            const uint32_t pred, const uint32_t src1, const uint32_t src2)           \
    {                                                                                                                \
        const unsigned half = VEC_LANES(env, dst_sz) >> 1;                                                           \
                                                                                                                     \
        for (unsigned i = 0; i < half; i++) {                                                                        \
            env->temp1_vfpr.dst_field[i] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[i], dst_sz);                \
            env->temp1_vfpr.dst_field[i + half] = GEN_VEC_VPCK_##name(env->vfpr[src2].src_field[i], dst_sz);         \
        }                                                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                                    \
    }                                                                                                                \
    void HELPER(v##name##dst_sz##_##src_sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,                         \
                                            const uint32_t pred, const uint32_t src1, const uint32_t src2)           \
    {                                                                                                                \
        const unsigned half = VEC_LANES(env, dst_sz) >> 1;                                                           \
        const PRED_T mask = env->predr[pred & PRED_mask];                                                            \
                                                                                                                     \
        for (unsigned i = 0; i < half; i++) {                                                                        \
            if (is_elem_selected(pred, mask, i, dst_sz))                                                             \
                env->temp1_vfpr.dst_field[i] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[i], dst_sz);            \
            else                                                                                                     \
                env->temp1_vfpr.dst_field[i] = 0;                                                                    \
            if (is_elem_selected(pred, mask, i + half, dst_sz))                                                      \
                env->temp1_vfpr.dst_field[i + half] = GEN_VEC_VPCK_##name(env->vfpr[src2].src_field[i], dst_sz);     \
            else                                                                                                     \
                env->temp1_vfpr.dst_field[i + half] = 0;                                                             \
        }                                                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                                    \
    }                                                                                                                \
    void HELPER(v##name##dst_sz##_##src_sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,                        \
                                            const uint32_t pred, const uint32_t src1, const uint32_t src2)           \
    {                                                                                                                \
        const unsigned half = VEC_LANES(env, dst_sz) >> 1;                                                           \
        const PRED_T mask = env->predr[pred & PRED_mask];                                                            \
                                                                                                                     \
        for (unsigned i = 0; i < half; i++) {                                                                        \
            if (is_elem_selected(pred, mask, i, dst_sz))                                                             \
                env->temp1_vfpr.dst_field[i] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[i], dst_sz);            \
            else                                                                                                     \
                env->temp1_vfpr.dst_field[i] = env->vfpr[dst].dst_field[i];                                          \
            if (is_elem_selected(pred, mask, i + half, dst_sz))                                                      \
                env->temp1_vfpr.dst_field[i + half] = GEN_VEC_VPCK_##name(env->vfpr[src2].src_field[i], dst_sz);     \
            else                                                                                                     \
                env->temp1_vfpr.dst_field[i + half] = env->vfpr[dst].dst_field[i + half];                            \
        }                                                                                                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                                    \
    }

#define GEN_VEC_VPCKL(name, dst_sz, dst_field, src_sz, src_field)                                                          \
    void HELPER(v##name##l##dst_sz##_##src_sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,                              \
                                               const uint32_t pred, const uint32_t src1, const uint32_t src2)              \
    {                                                                                                                      \
        const unsigned interl_n = VEC_LANES(env, 64) >> 1;                                                                 \
        const unsigned full_n = 16 / sizeof(env->vfpr[dst].dst_field[0]);                                                  \
        const unsigned half_n = full_n / 2;                                                                                \
                                                                                                                           \
        for (unsigned j = 0; j < interl_n; j++) {                                                                          \
            for (unsigned i = 0; i < half_n; i++) {                                                                        \
                const unsigned k = j * half_n + i;                                                                         \
                const unsigned m = j * full_n + i;                                                                         \
                                                                                                                           \
                env->temp1_vfpr.dst_field[m] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[k], dst_sz);                  \
                env->temp1_vfpr.dst_field[m + half_n] = GEN_VEC_VPCK_##name(env->vfpr[src2].src_field[k], dst_sz);         \
            }                                                                                                              \
        }                                                                                                                  \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                                          \
    }                                                                                                                      \
    void HELPER(v##name##l##dst_sz##_##src_sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,                            \
                                               const uint32_t pred, const uint32_t src1, const uint32_t src2)              \
    {                                                                                                                      \
        const unsigned interl_n = VEC_LANES(env, 64) >> 1;                                                                 \
        const unsigned full_n = 16 / sizeof(env->vfpr[dst].dst_field[0]);                                                  \
        const unsigned half_n = full_n / 2;                                                                                \
        const PRED_T mask = env->predr[pred & PRED_mask];                                                                  \
                                                                                                                           \
        for (unsigned j = 0; j < interl_n; j++) {                                                                          \
            for (unsigned i = 0; i < half_n; i++) {                                                                        \
                const unsigned k = j * half_n + i;                                                                         \
                const unsigned m = j * full_n + i;                                                                         \
                                                                                                                           \
                if (is_elem_selected(pred, mask, m, dst_sz))                                                               \
                    env->temp1_vfpr.dst_field[m] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[k], dst_sz);              \
                else                                                                                                       \
                    env->temp1_vfpr.dst_field[m] = 0;                                                                      \
                if (is_elem_selected(pred, mask, m + half_n, dst_sz))                                                      \
                    env->temp1_vfpr.dst_field[m + half_n] = GEN_VEC_VPCK_##name(env->vfpr[src2].src_field[k], dst_sz);     \
                else                                                                                                       \
                    env->temp1_vfpr.dst_field[m + half_n] = 0;                                                             \
            }                                                                                                              \
        }                                                                                                                  \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                                          \
    }                                                                                                                      \
    void HELPER(v##name##l##dst_sz##_##src_sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,                           \
                                               const uint32_t pred, const uint32_t src1, const uint32_t src2)              \
    {                                                                                                                      \
        const unsigned interl_n = VEC_LANES(env, 64) >> 1;                                                                 \
        const unsigned full_n = 16 / sizeof(env->vfpr[dst].dst_field[0]);                                                  \
        const unsigned half_n = full_n / 2;                                                                                \
        const PRED_T mask = env->predr[pred & PRED_mask];                                                                  \
                                                                                                                           \
        for (unsigned j = 0; j < interl_n; j++) {                                                                          \
            for (unsigned i = 0; i < half_n; i++) {                                                                        \
                const unsigned k = j * half_n + i;                                                                         \
                const unsigned m = j * full_n + i;                                                                         \
                                                                                                                           \
                if (is_elem_selected(pred, mask, m, dst_sz))                                                               \
                    env->temp1_vfpr.dst_field[m] = GEN_VEC_VPCK_##name(env->vfpr[src1].src_field[k], dst_sz);              \
                else                                                                                                       \
                    env->temp1_vfpr.dst_field[m] = env->vfpr[dst].dst_field[m];                                            \
                if (is_elem_selected(pred, mask, m + half_n, dst_sz))                                                      \
                    env->temp1_vfpr.dst_field[m + half_n] = GEN_VEC_VPCK_##name(env->vfpr[src2].src_field[k], dst_sz);     \
                else                                                                                                       \
                    env->temp1_vfpr.dst_field[m + half_n] = env->vfpr[dst].dst_field[m + half_n];                          \
            }                                                                                                              \
        }                                                                                                                  \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                                          \
    }

#define GEN_VEC_VZIPL_STAGE(sz, field, is_h)                                                \
        const unsigned full_n = 128 / sz; /* number of elements in lane  */                 \
        const unsigned half_n = full_n / 2;                                                 \
        const unsigned src_ofs = (is_h) ? half_n : 0;                                       \
                                                                                            \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i += full_n)                           \
            for (unsigned j = 0; j < half_n; j++) {                                         \
                const unsigned k = i + j * 2;                                               \
                const unsigned n = i + j + src_ofs;                                         \
                env->temp1_vfpr.field[k] = env->vfpr[src1].field[n];                        \
                env->temp1_vfpr.field[k + 1] = env->vfpr[src2].field[n];                    \
            }

#define GEN_VEC_VZIPL(name, sz, field, is_h)                                                \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,                 \
                             const uint32_t pred, const uint32_t src1, const uint32_t src2) \
    {                                                                                       \
        GEN_VEC_VZIPL_STAGE(sz, field, is_h)                                                \
        memcpy(&env->vfpr[dst].field[0], &env->temp1_vfpr.field[0], env->vec_size);         \
    }                                                                                       \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,               \
                             const uint32_t pred, const uint32_t src1, const uint32_t src2) \
    {                                                                                       \
        const PRED_T mask = env->predr[pred & PRED_mask];                                   \
                                                                                            \
        GEN_VEC_VZIPL_STAGE(sz, field, is_h)                                                \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                                   \
            env->vfpr[dst].field[i] =                                                       \
                is_elem_selected(pred, mask, i, sz)                                         \
                    ? env->temp1_vfpr.field[i] : 0;                                         \
    }                                                                                       \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,              \
                             const uint32_t pred, const uint32_t src1, const uint32_t src2) \
    {                                                                                       \
        const PRED_T mask = env->predr[pred & PRED_mask];                                   \
                                                                                            \
        GEN_VEC_VZIPL_STAGE(sz, field, is_h)                                                \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                                   \
            if (is_elem_selected(pred, mask, i, sz))                                        \
                env->vfpr[dst].field[i] = env->temp1_vfpr.field[i];                         \
    }

#define GEN_VEC_VUNPK(name, dst_sz, dst_field, src_sz, src_field, is_h)                      \
    void HELPER(v##name##dst_sz##_##src_sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,   \
                           const uint32_t pred, const uint32_t src1)                         \
    {                                                                                        \
        const unsigned src_ofs = (is_h) ? (VEC_LANES(env, src_sz) / 2) : 0;                  \
                                                                                             \
        for (unsigned i = 0; i < VEC_LANES(env, dst_sz); i++)                                \
                env->temp1_vfpr.dst_field[i] = env->vfpr[src1].src_field[i + src_ofs];       \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                            \
    }                                                                                        \
    void HELPER(v##name##dst_sz##_##src_sz##_zero)(CPUTACHYUMState *env, const uint32_t dst, \
                           const uint32_t pred, const uint32_t src1)                         \
    {                                                                                        \
        const unsigned src_ofs = (is_h) ? (VEC_LANES(env, src_sz) / 2) : 0;                  \
        const PRED_T mask = env->predr[pred & PRED_mask];                                    \
                                                                                             \
        for (unsigned i = 0; i < VEC_LANES(env, dst_sz); i++)                                \
            env->temp1_vfpr.dst_field[i] =                                                   \
                is_elem_selected(pred, mask, i, dst_sz)                                      \
                    ? env->vfpr[src1].src_field[i + src_ofs] : 0;                            \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                            \
    }                                                                                        \
    void HELPER(v##name##dst_sz##_##src_sz##_merge)(CPUTACHYUMState *env,                    \
                           const uint32_t dst,                                               \
                           const uint32_t pred, const uint32_t src1)                         \
    {                                                                                        \
        const unsigned src_ofs = (is_h) ? (VEC_LANES(env, src_sz) / 2) : 0;                  \
        const PRED_T mask = env->predr[pred & PRED_mask];                                    \
                                                                                             \
        for (unsigned i = 0; i < VEC_LANES(env, dst_sz); i++)                                \
            env->temp1_vfpr.dst_field[i] =                                                   \
                is_elem_selected(pred, mask, i, dst_sz)                                      \
                    ? env->vfpr[src1].src_field[i + src_ofs]                                 \
                    : env->vfpr[dst].dst_field[i];                                           \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                            \
    }

#define GEN_VEC_VCONFL(sz, field)                                                   \
    void HELPER(vconfl##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,          \
                            const uint32_t pred, const uint32_t srca)               \
    {                                                                               \
        memset(&env->temp1_vfpr, 0, env->vec_size);                                 \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                         \
            for (unsigned j = 0; j < i; j++) {                                      \
                if (env->vfpr[srca].field[i] == env->vfpr[srca].field[j])           \
                    env->temp1_vfpr.field[i] |= (1L << j);                          \
            }                                                                       \
        }                                                                           \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                   \
    }                                                                               \
    void HELPER(vconfl##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,        \
                            const uint32_t pred, const uint32_t srca)               \
    {                                                                               \
        const PRED_T mask = env->predr[pred & PRED_mask];                           \
                                                                                    \
        memset(&env->temp1_vfpr, 0, env->vec_size);                                 \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                         \
            if (is_elem_selected(pred, mask, i, sz))                                \
                for (unsigned j = 0; j < i; j++) {                                  \
                    if (env->vfpr[srca].field[i] == env->vfpr[srca].field[j])       \
                        env->temp1_vfpr.field[i] |= (1L << j);                      \
                }                                                                   \
        }                                                                           \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                   \
    }                                                                               \
    void HELPER(vconfl##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,       \
                            const uint32_t pred, const uint32_t srca)               \
    {                                                                               \
        const PRED_T mask = env->predr[pred & PRED_mask];                           \
                                                                                    \
        memset(&env->temp1_vfpr, 0, env->vec_size);                                 \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                         \
            if (is_elem_selected(pred, mask, i, sz))                                \
                for (unsigned j = 0; j < i; j++) {                                  \
                    if (env->vfpr[srca].field[i] == env->vfpr[srca].field[j])       \
                        env->temp1_vfpr.field[i] |= (1L << j);                      \
                }                                                                   \
            else                                                                    \
                env->temp1_vfpr.field[i] = env->vfpr[dst].field[i];                 \
        }                                                                           \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                   \
    }

/*
 * VLUT is x86 vpternlog: for each bit, result = imm8[(a<<2)|(b<<1)|c], a pure
 * per-bit ternary function.  Evaluate it as a sum of minterms on the whole lane
 * word at once -- 64 bits in parallel, no lookup table -- one term per set bit
 * of the (per-call constant) imm.  This replaces the old 512 KB nibble table,
 * whose per-nibble cache-missing lookups made VLUT ~400x slower than the
 * equivalent vand/vor chain (issue #318).  A full-width gvec lowering in the
 * translator is not viable: one 128-byte ternary is up to 8 minterms of gvec
 * ops, which overflows the 64 KB per-TB code limit (>=4 minterms with distinct
 * sources), so the evaluation stays in this out-of-line helper.
 */
/* The staging step shared by the three vlut variants below. */
#define GEN_VEC_VLUT_STAGE(sz, field)                                             \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                       \
            uint64_t a = env->vfpr[srca].field[i];                                \
            uint64_t b = env->vfpr[srcb].field[i];                                \
            uint64_t c = env->vfpr[srcc].field[i];                                \
            uint64_t na = ~a, nb = ~b, nc = ~c, r = 0;                            \
            /* minterm k applies when input (a,b,c) = (k>>2, k>>1, k) */          \
            const uint64_t mt[8] = {                                              \
                na & nb & nc, na & nb & c, na & b & nc, na & b & c,               \
                a  & nb & nc, a  & nb & c, a  & b & nc, a  & b & c,               \
            };                                                                    \
            for (unsigned k = 0; k < 8; k++) {                                    \
                if (imm & (1u << k)) {                                            \
                    r |= mt[k];                                                   \
                }                                                                 \
            }                                                                     \
            env->temp1_vfpr.field[i] = r;                                         \
        }

#define GEN_VEC_VLUT(sz, field)                                                   \
    void HELPER(vlut##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,          \
                          const uint32_t pred, const uint32_t srca,               \
                          const uint32_t srcb, const uint32_t srcc,               \
                          const uint32_t imm)                                     \
    {                                                                             \
        GEN_VEC_VLUT_STAGE(sz, field)                                             \
        GEN_VEC_COMMIT_P0(sz, field)                                              \
    }                                                                             \
    void HELPER(vlut##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,        \
                          const uint32_t pred, const uint32_t srca,               \
                          const uint32_t srcb, const uint32_t srcc,               \
                          const uint32_t imm)                                     \
    {                                                                             \
        GEN_VEC_VLUT_STAGE(sz, field)                                             \
        GEN_VEC_COMMIT_ZERO(sz, field)                                            \
    }                                                                             \
    void HELPER(vlut##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,       \
                          const uint32_t pred, const uint32_t srca,               \
                          const uint32_t srcb, const uint32_t srcc,               \
                          const uint32_t imm)                                     \
    {                                                                             \
        GEN_VEC_VLUT_STAGE(sz, field)                                             \
        GEN_VEC_COMMIT_MERGE(sz, field)                                           \
    }

/*
 * Broadcast-style fills: p0 is lowered natively, so only the masked variants
 * exist.  The broadcast scalar is hoisted so a dst == src vfill cannot read
 * back a lane the zeroing arm already cleared.
 */
#define GEN_VEC_VFILL(sz, field)                                             \
    void HELPER(vfill##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,  \
                                  const uint32_t pred, const uint32_t src)   \
    {                                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                    \
        const typeof(env->vfpr[src].field[0]) v = env->vfpr[src].field[0];   \
                                                                             \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                         \
            env->vfpr[dst].field[i] =                                        \
                is_elem_selected(pred, mask, i, sz) ? v : 0;                 \
    }                                                                        \
    void HELPER(vfill##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst, \
                                   const uint32_t pred, const uint32_t src)  \
    {                                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                    \
        const typeof(env->vfpr[src].field[0]) v = env->vfpr[src].field[0];   \
                                                                             \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                         \
            if (is_elem_selected(pred, mask, i, sz))                         \
                env->vfpr[dst].field[i] = v;                                 \
    }

#define GEN_VEC_VFILLI(sz, field)                                              \
    void HELPER(vfilli##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,   \
                                   const uint32_t pred, const uint64_t value)  \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                           \
            env->vfpr[dst].field[i] =                                          \
                is_elem_selected(pred, mask, i, sz) ? (int64_t)value : 0;      \
    }                                                                          \
    void HELPER(vfilli##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,  \
                                    const uint32_t pred, const uint64_t value) \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                           \
            if (is_elem_selected(pred, mask, i, sz))                           \
                env->vfpr[dst].field[i] = (int64_t)value;                      \
    }

#define GEN_VEC_VSQC(sz, field)                                                \
    void HELPER(vsqc##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,     \
                                 const uint32_t pred, const uint32_t value)    \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                           \
            env->vfpr[dst].field[i] =                                          \
                is_elem_selected(pred, mask, i, sz) ? (int64_t)i << value : 0; \
    }                                                                          \
    void HELPER(vsqc##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,    \
                                  const uint32_t pred, const uint32_t value)   \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (int i = 0; i < VEC_LANES(env, sz); i++)                           \
            if (is_elem_selected(pred, mask, i, sz))                           \
                env->vfpr[dst].field[i] = (int64_t)i << value;                 \
    }

#define SAD_ABS(a, b)  ((a) > (b) ? (a) - (b) : (b) - (a))

#define VSADMx_DST_sadm16_8(dst, acc)       do { (dst) = (acc); } while(0)
#define VSADMx_TMP_sadm16_8(dst, tmp, acc)  do { (tmp) = (acc); } while(0)

#define VSADMx_DST_sadma16_8(dst, acc)      do { (dst) += (acc); } while(0)
#define VSADMx_TMP_sadma16_8(dst, tmp, acc) do { (tmp) = (dst) + (acc); } while(0)

#define GEN_VEC_VSADMx(name)                                                                               \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,                                         \
                         const uint32_t src1, const uint32_t src2, const uint32_t imm)                     \
    {                                                                                                      \
        TachyumVectorReg *src_a = &env->vfpr[src1];                                                        \
        TachyumVectorReg *src_b = &env->vfpr[src2];                                                        \
                                                                                                           \
        if (dst != src1 && dst != src2) {                                                                  \
            for (unsigned i = 0; i < VEC_LANES(env, 64) >> 1; i++) {                                       \
                if (i >= 2)                                                                                \
                    break;                                                                                 \
                                                                                                           \
                uint32_t fix_ofs = i * 16 + ((imm >> (3 * i)) & 0x3) * sizeof (uint32_t);                  \
                uint32_t mov_ofs = i * 16 + ((imm >> ((3 * i) + 2)) & 0x1) * sizeof (uint32_t);            \
                                                                                                           \
                for (unsigned j = 0; j < 8; j++) {                                                         \
                    unsigned acc = SAD_ABS(src_a->u8[mov_ofs + j + 0], src_b->u8[fix_ofs + 0]) +           \
                                   SAD_ABS(src_a->u8[mov_ofs + j + 1], src_b->u8[fix_ofs + 1]) +           \
                                   SAD_ABS(src_a->u8[mov_ofs + j + 2], src_b->u8[fix_ofs + 2]) +           \
                                   SAD_ABS(src_a->u8[mov_ofs + j + 3], src_b->u8[fix_ofs + 3]);            \
                    VSADMx_DST_##name(env->vfpr[dst].u16[i * 8 + j], acc);                                 \
                }                                                                                          \
            }                                                                                              \
        } else {                                                                                           \
            for (unsigned i = 0; i < VEC_LANES(env, 64) >> 1; i++) {                                       \
                if (i >= 2)                                                                                \
                    break;                                                                                 \
                                                                                                           \
                uint32_t fix_ofs = i * 16 + ((imm >> (3 * i)) & 0x3) * sizeof (uint32_t);                  \
                uint32_t mov_ofs = i * 16 + ((imm >> ((3 * i) + 2)) & 0x1) * sizeof (uint32_t);            \
                                                                                                           \
                for (unsigned j = 0; j < 8; j++) {                                                         \
                    unsigned acc =  SAD_ABS(src_a->u8[mov_ofs + j + 0], src_b->u8[fix_ofs + 0]) +          \
                                    SAD_ABS(src_a->u8[mov_ofs + j + 1], src_b->u8[fix_ofs + 1]) +          \
                                    SAD_ABS(src_a->u8[mov_ofs + j + 2], src_b->u8[fix_ofs + 2]) +          \
                                    SAD_ABS(src_a->u8[mov_ofs + j + 3], src_b->u8[fix_ofs + 3]);           \
                    VSADMx_TMP_##name(env->vfpr[dst].u16[i * 8 + j], env->temp1_vfpr.u16[i * 8 + j], acc); \
                }                                                                                          \
            }                                                                                              \
            memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);                                      \
        }                                                                                                  \
    }

#define VSADTx_sadt16_8(dst, acc)   do { (dst) = (acc); } while(0)
#define VSADTx_sadta16_8(dst, acc)  do { (dst) += (acc); } while(0)

#define GEN_VEC_VSADTx(name)                                                                \
    void HELPER(v##name)(CPUTACHYUMState *env, const uint32_t dst,                          \
                         const uint32_t src1, const uint32_t src2, const uint32_t imm)      \
    {                                                                                       \
        TachyumVectorReg *src_a = &env->vfpr[src1];                                         \
        TachyumVectorReg *src_b = &env->vfpr[src2];                                         \
        TachyumVectorReg *tmp_1 = &env->temp1_vfpr;                                         \
        TachyumVectorReg *tmp_2 = &env->temp2_vfpr;                                         \
        unsigned vlen_lim = VEC_LANES(env, 64) * sizeof (uint64_t);                         \
                                                                                            \
        vlen_lim = vlen_lim > sizeof (PRED_T) * 4 ? sizeof (PRED_T) * 4 : vlen_lim;         \
        unsigned shuffle[4];                                                                \
                                                                                            \
        for (unsigned i = 0; i < 4; i++)                                                    \
            shuffle[i] = ((imm) >> (i * 2)) & 3;                                            \
                                                                                            \
        for (unsigned i = 0; i < vlen_lim / sizeof (PRED_T); i++)                           \
            for (unsigned j = 0; j < 4; j++)                                                \
                tmp_1->u32[i * 4 + j] = src_b->u32[i * 4 + shuffle[j]];                     \
                                                                                            \
        for (unsigned i = 0; i < vlen_lim / sizeof (uint64_t); i++) {                       \
            for (unsigned j = 0; j < 4; j++) {                                              \
                unsigned srca_i_u8 = (i * 8) + 4 * (j >> 1);                                \
                unsigned tmp1_i_u8 = (i * 8) + j;                                           \
                unsigned tmp2_i_u16 = (i * 4) + j;                                          \
                                                                                            \
                tmp_2->u16[tmp2_i_u16] =                                                    \
                    (uint16_t)SAD_ABS(src_a->u8[srca_i_u8 + 0], tmp_1->u8[tmp1_i_u8 + 0]) + \
                    (uint16_t)SAD_ABS(src_a->u8[srca_i_u8 + 1], tmp_1->u8[tmp1_i_u8 + 1]) + \
                    (uint16_t)SAD_ABS(src_a->u8[srca_i_u8 + 2], tmp_1->u8[tmp1_i_u8 + 2]) + \
                    (uint16_t)SAD_ABS(src_a->u8[srca_i_u8 + 3], tmp_1->u8[tmp1_i_u8 + 3]);  \
            }                                                                               \
        }                                                                                   \
                                                                                            \
        for (unsigned i = 0; i < vlen_lim / sizeof(uint16_t); i++)                          \
            VSADTx_##name(env->vfpr[dst].u16[i], tmp_2->u16[i]);                            \
        for (unsigned i = vlen_lim / sizeof(uint16_t); i < VEC_LANES(env, 16); i++)         \
            env->vfpr[dst].u16[i] = 0;                                                      \
    }

/*
 * Stage the whole vector (pure reads, so unselected lanes stage too): the
 * inserted element at `to`, srcb (or, for the src1 == ~0 VMOVEZ zeroing
 * sentinel, a zero background) everywhere else.  Staged because the
 * destination may alias either source.
 */
#define GEN_VEC_VMOVE_STAGE(sz, field)                                         \
        static const u##sz zero[SLEN_##sz] = { 0 };                            \
        /* src1 == ~0 is the zeroing (VMOVEZ) flavor: background is zeros. */  \
        const u##sz *v2 = src1 == (uint32_t)-1 ? zero : env->vfpr[src1].field; \
                                                                               \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            env->temp1_vfpr.field[i] =                                         \
                i == to ? env->vfpr[src2].field[from] : v2[i];

#define GEN_VEC_VMOVE(sz, field)                                              \
    void HELPER(vmove##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,     \
                           const uint32_t pred, const uint32_t src1,          \
                           const uint32_t src2,                               \
                           const uint32_t from, const uint32_t to)            \
    {                                                                         \
        GEN_VEC_VMOVE_STAGE(sz, field)                                        \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);             \
    }                                                                         \
    void HELPER(vmove##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,   \
                           const uint32_t pred, const uint32_t src1,          \
                           const uint32_t src2,                               \
                           const uint32_t from, const uint32_t to)            \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
                                                                              \
        GEN_VEC_VMOVE_STAGE(sz, field)                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            env->vfpr[dst].field[i] =                                         \
                is_elem_selected(pred, mask, i, sz)                           \
                    ? env->temp1_vfpr.field[i] : 0;                           \
    }                                                                         \
    void HELPER(vmove##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,  \
                           const uint32_t pred, const uint32_t src1,          \
                           const uint32_t src2,                               \
                           const uint32_t from, const uint32_t to)            \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
                                                                              \
        GEN_VEC_VMOVE_STAGE(sz, field)                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].field[i] = env->temp1_vfpr.field[i];           \
    }

#define GEN_VEC_VXPND(sz, field)                                                \
    void HELPER(vxpnd##sz)(CPUTACHYUMState *env, const uint32_t dst,            \
                           const uint32_t pred, const uint32_t srca)            \
    {                                                                           \
        const PRED_T mask = env->predr[pred & PRED_mask];                       \
                                                                                \
        if (is_merge_mode(pred))                                                \
            memcpy(&env->temp1_vfpr, &env->vfpr[dst], env->vec_size);           \
        else                                                                    \
            memset(&env->temp1_vfpr, 0, SLEN);                                  \
        for (unsigned i = 0, j = 0; i < VEC_LANES(env, sz); i++) {              \
            if (is_elem_selected(pred, mask, i, sz))                            \
                env->temp1_vfpr.field[i] = env->vfpr[srca].field[j++];          \
        }                                                                       \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);               \
    }

#define GEN_VEC_VCMPRS(sz, field)                                               \
    void HELPER(vcmprs##sz)(CPUTACHYUMState *env, const uint32_t dst,           \
                            const uint32_t pred, const uint32_t srca)           \
    {                                                                           \
        const PRED_T mask = env->predr[pred & PRED_mask];                       \
        unsigned j = 0;                                                         \
                                                                                \
        if (is_merge_mode(pred))                                                \
            memcpy(&env->temp1_vfpr, &env->vfpr[dst], env->vec_size);           \
        else                                                                    \
            memset(&env->temp1_vfpr, 0, SLEN);                                  \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                     \
            if (is_elem_selected(pred, mask, i, sz))                            \
                env->temp1_vfpr.field[j++] = env->vfpr[srca].field[i];          \
        }                                                                       \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);               \
    }

#define GEN_VEC_VBGTHR_ELEM(sz, field)                                                          \
          {                                                                                     \
              int k = 0;                                                                        \
              env->temp1_vfpr.field[i] = 0;                                                     \
              for (unsigned j = 0; j < sz; j++)                                                 \
                  if ((env->vfpr[src2].field[i] >> j) & 1)                                      \
                      env->temp1_vfpr.field[i] |= ((env->vfpr[src1].field[i] >> j) & 1) << k++; \
          }

#define GEN_VEC_VBSCTR_ELEM(sz, field)                                                          \
          {                                                                                     \
              int k = 0;                                                                        \
              env->temp1_vfpr.field[i] = 0;                                                     \
              for (unsigned j = 0; j < sz; j++)                                                 \
                  if ((env->vfpr[src2].field[i] >> j) & 1)                                      \
                      env->temp1_vfpr.field[i] |= ((env->vfpr[src1].field[i] >> k++) & 1) << j; \
          }

#define GEN_VEC_VBITPERM(name, NAME, sz, field)                             \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, uint32_t dst,       \
                                    uint32_t pred,                          \
                                    uint32_t src1, uint32_t src2)           \
    {                                                                       \
      for (int i = 0; i < VEC_LANES(env, sz); i++)                          \
          GEN_VEC_##NAME##_ELEM(sz, field)                                  \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);           \
    }                                                                       \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, uint32_t dst,     \
                                    uint32_t pred,                          \
                                    uint32_t src1, uint32_t src2)           \
    {                                                                       \
      const PRED_T mask = env->predr[pred & PRED_mask];                     \
                                                                            \
      for (int i = 0; i < VEC_LANES(env, sz); i++) {                        \
          if (is_elem_selected(pred, mask, i, sz))                          \
              GEN_VEC_##NAME##_ELEM(sz, field)                              \
          else                                                              \
              env->temp1_vfpr.field[i] = 0;                                 \
        }                                                                   \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);           \
    }                                                                       \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, uint32_t dst,    \
                                    uint32_t pred,                          \
                                    uint32_t src1, uint32_t src2)           \
    {                                                                       \
      const PRED_T mask = env->predr[pred & PRED_mask];                     \
                                                                            \
      for (int i = 0; i < VEC_LANES(env, sz); i++) {                        \
          if (is_elem_selected(pred, mask, i, sz))                          \
              GEN_VEC_##NAME##_ELEM(sz, field)                              \
          else                                                              \
              env->temp1_vfpr.field[i] = env->vfpr[dst].field[i];           \
        }                                                                   \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);           \
    }

#define GEN_VEC_VBGTHR(name, sz, field) GEN_VEC_VBITPERM(name, VBGTHR, sz, field)
#define GEN_VEC_VBSCTR(name, sz, field) GEN_VEC_VBITPERM(name, VBSCTR, sz, field)

#define GEN_VEC_VZIP(name, sz, field)                                                \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,          \
                           const uint32_t pred,                                      \
                           const uint32_t srca, const uint32_t srcb)                 \
    {                                                                                \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            env->temp1_vfpr.field[i] = env->vfpr[(i & 1) ? srcb : srca].field[i>>1]; \
        memcpy(&env->vfpr[dst].field[0], &env->temp1_vfpr.field[0], env->vec_size);  \
    }                                                                                \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,        \
                           const uint32_t pred,                                      \
                           const uint32_t srca, const uint32_t srcb)                 \
    {                                                                                \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
                                                                                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            env->temp1_vfpr.field[i] = env->vfpr[(i & 1) ? srcb : srca].field[i>>1]; \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            env->vfpr[dst].field[i] =                                                \
                is_elem_selected(pred, mask, i, sz)                                  \
                    ? env->temp1_vfpr.field[i] : 0;                                  \
    }                                                                                \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,       \
                           const uint32_t pred,                                      \
                           const uint32_t srca, const uint32_t srcb)                 \
    {                                                                                \
        const PRED_T mask = env->predr[pred & PRED_mask];                            \
                                                                                     \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            env->temp1_vfpr.field[i] = env->vfpr[(i & 1) ? srcb : srca].field[i>>1]; \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                            \
            if (is_elem_selected(pred, mask, i, sz))                                 \
                env->vfpr[dst].field[i] = env->temp1_vfpr.field[i];                  \
    }

/*
 * VZIPH reads only source elements at higher indices than the destination
 * element it is writing, so it writes the destination directly -- no staging
 * needed even though dst may alias a source.
 */
#define GEN_VEC_VZIPH(name, sz, field)                                                   \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,              \
                           const uint32_t pred,                                          \
                           const uint32_t srca, const uint32_t srcb)                     \
    {                                                                                    \
        for (unsigned i = 0, j = VEC_LANES(env, sz); i < VEC_LANES(env, sz); i++, j++)   \
            env->vfpr[dst].field[i] = env->vfpr[(i & 1) ? srcb : srca].field[j>>1];      \
    }                                                                                    \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,            \
                           const uint32_t pred,                                          \
                           const uint32_t srca, const uint32_t srcb)                     \
    {                                                                                    \
        const PRED_T mask = env->predr[pred & PRED_mask];                                \
                                                                                         \
        for (unsigned i = 0, j = VEC_LANES(env, sz); i < VEC_LANES(env, sz); i++, j++) { \
            if (is_elem_selected(pred, mask, i, sz))                                     \
                env->vfpr[dst].field[i] = env->vfpr[(i & 1) ? srcb : srca].field[j>>1];  \
            else                                                                         \
                env->vfpr[dst].field[i] = 0;                                             \
        }                                                                                \
    }                                                                                    \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst,           \
                           const uint32_t pred,                                          \
                           const uint32_t srca, const uint32_t srcb)                     \
    {                                                                                    \
        const PRED_T mask = env->predr[pred & PRED_mask];                                \
                                                                                         \
        for (unsigned i = 0, j = VEC_LANES(env, sz); i < VEC_LANES(env, sz); i++, j++) { \
            if (is_elem_selected(pred, mask, i, sz))                                     \
                env->vfpr[dst].field[i] = env->vfpr[(i & 1) ? srcb : srca].field[j>>1];  \
        }                                                                                \
    }

#define GEN_VEC_VEVN_STAGE(sz, field, first, second)                         \
        unsigned i, j;                                                       \
                                                                             \
        for (i = 0, j = first; i < VEC_LANES(env, sz)/2; i++, j+=2)          \
            env->temp1_vfpr.field[i] = env->vfpr[srca].field[j];             \
        for (j = first; i < VEC_LANES(env, sz); i++, j+=2)                   \
            env->temp1_vfpr.field[i] = second;

#define GEN_VEC_VEVNODD(name, hname, sz, field, first, second, MODE)         \
    void HELPER(hname)(CPUTACHYUMState *env, const uint32_t dst,             \
                           const uint32_t pred,                              \
                           const uint32_t srca, const uint32_t srcb)         \
    {                                                                        \
        GEN_VEC_VEVN_STAGE(sz, field, first, second)                         \
        GEN_VEC_COMMIT_##MODE(sz, field)                                     \
    }

#define GEN_VEC_VEVN(name, sz, field)                                        \
    GEN_VEC_VEVNODD(name, v##name##sz##_p0, sz, field, 0,                    \
                    env->vfpr[srcb].field[j], P0)                            \
    GEN_VEC_VEVNODD(name, v##name##sz##_zero, sz, field, 0,                  \
                    env->vfpr[srcb].field[j], ZERO)                          \
    GEN_VEC_VEVNODD(name, v##name##sz##_merge, sz, field, 0,                 \
                    env->vfpr[srcb].field[j], MERGE)

#define GEN_VEC_VODD(name, sz, field)                                        \
    GEN_VEC_VEVNODD(name, v##name##sz##_p0, sz, field, 1,                    \
                    env->vfpr[srcb].field[j], P0)                            \
    GEN_VEC_VEVNODD(name, v##name##sz##_zero, sz, field, 1,                  \
                    env->vfpr[srcb].field[j], ZERO)                          \
    GEN_VEC_VEVNODD(name, v##name##sz##_merge, sz, field, 1,                 \
                    env->vfpr[srcb].field[j], MERGE)

#define GEN_VEC_VEVNODD1(name, hname, sz, field, first, MODE)                \
    void HELPER(hname)(CPUTACHYUMState *env, const uint32_t dst,             \
                           const uint32_t pred,                              \
                           const uint32_t srca)                              \
    {                                                                        \
        GEN_VEC_VEVN_STAGE(sz, field, first, 0)                              \
        GEN_VEC_COMMIT_##MODE(sz, field)                                     \
    }

#define GEN_VEC_VEVN1(name, sz, field)                                       \
    GEN_VEC_VEVNODD1(name, v##name##_##sz##_p0, sz, field, 0, P0)            \
    GEN_VEC_VEVNODD1(name, v##name##_##sz##_zero, sz, field, 0, ZERO)        \
    GEN_VEC_VEVNODD1(name, v##name##_##sz##_merge, sz, field, 0, MERGE)

#define GEN_VEC_VODD1(name, sz, field)                                       \
    GEN_VEC_VEVNODD1(name, v##name##_##sz##_p0, sz, field, 1, P0)            \
    GEN_VEC_VEVNODD1(name, v##name##_##sz##_zero, sz, field, 1, ZERO)        \
    GEN_VEC_VEVNODD1(name, v##name##_##sz##_merge, sz, field, 1, MERGE)

#define GEN_VEC_VEVNODDL_STAGE(sz, field, odd)                                      \
        const unsigned interl_n = VEC_LANES(env, 64) >> 1;                          \
        const unsigned full_n = 16 / sizeof(env->vfpr[dst].field[0]);               \
        const unsigned half_n = full_n / 2;                                         \
                                                                                    \
        for (unsigned i = 0; i < interl_n; i++)                                     \
            for (unsigned j = 0; j < half_n; j++) {                                 \
                const unsigned idx_d = i * full_n + j;                              \
                const unsigned idx_s = i * full_n + j * 2 + (odd);                  \
                env->temp1_vfpr.field[idx_d] = env->vfpr[srca].field[idx_s];        \
                env->temp1_vfpr.field[idx_d+half_n] = env->vfpr[srcb].field[idx_s]; \
            }

#define GEN_VEC_VEVNODDL(name, hname, sz, field, odd, MODE)                         \
    void HELPER(hname)(CPUTACHYUMState *env, const uint32_t dst,                    \
                           const uint32_t pred,                                     \
                           const uint32_t srca, const uint32_t srcb)                \
    {                                                                               \
        GEN_VEC_VEVNODDL_STAGE(sz, field, odd)                                      \
        GEN_VEC_COMMIT_##MODE(sz, field)                                            \
    }

#define GEN_VEC_VEVNL(name, sz, field)                                              \
    GEN_VEC_VEVNODDL(name, v##name##sz##_p0, sz, field, 0, P0)                      \
    GEN_VEC_VEVNODDL(name, v##name##sz##_zero, sz, field, 0, ZERO)                  \
    GEN_VEC_VEVNODDL(name, v##name##sz##_merge, sz, field, 0, MERGE)

#define GEN_VEC_VODDL(name, sz, field)                                              \
    GEN_VEC_VEVNODDL(name, v##name##sz##_p0, sz, field, 1, P0)                      \
    GEN_VEC_VEVNODDL(name, v##name##sz##_zero, sz, field, 1, ZERO)                  \
    GEN_VEC_VEVNODDL(name, v##name##sz##_merge, sz, field, 1, MERGE)

#define GEN_VEC_VSHLEI_IMM_STAGE(sz, field)                                                     \
        for (unsigned i = imm; i < VEC_LANES(env, sz); i++)                                     \
            env->temp1_vfpr.field[i] = env->vfpr[src1].field[i-imm];                            \
        for (unsigned i = 0; i < imm; i++)                                                      \
            env->temp1_vfpr.field[i] = env->vfpr[src2].field[i];

#define GEN_VEC_VSHLEI_IRF_STAGE(sz, field)                                                     \
        for (unsigned i = 1; i < VEC_LANES(env, sz); i++)                                       \
            env->temp1_vfpr.field[i] = env->vfpr[src1].field[i-1];                              \
        env->temp1_vfpr.field[0] = imm;

#define GEN_VEC_VSHLEI(name, sz, field)                                                         \
    void HELPER(v##name##sz##imm_p0)(CPUTACHYUMState *env, const uint32_t dst,                  \
                                  const uint32_t pred,                                          \
                                  const uint32_t src1, const uint32_t src2, const uint32_t imm) \
    {                                                                                           \
        GEN_VEC_VSHLEI_IMM_STAGE(sz, field)                                                     \
        GEN_VEC_COMMIT_P0(sz, field)                                                            \
    }                                                                                           \
    void HELPER(v##name##sz##imm_zero)(CPUTACHYUMState *env, const uint32_t dst,                \
                                  const uint32_t pred,                                          \
                                  const uint32_t src1, const uint32_t src2, const uint32_t imm) \
    {                                                                                           \
        GEN_VEC_VSHLEI_IMM_STAGE(sz, field)                                                     \
        GEN_VEC_COMMIT_ZERO(sz, field)                                                          \
    }                                                                                           \
    void HELPER(v##name##sz##imm_merge)(CPUTACHYUMState *env, const uint32_t dst,               \
                                  const uint32_t pred,                                          \
                                  const uint32_t src1, const uint32_t src2, const uint32_t imm) \
    {                                                                                           \
        GEN_VEC_VSHLEI_IMM_STAGE(sz, field)                                                     \
        GEN_VEC_COMMIT_MERGE(sz, field)                                                         \
    }                                                                                           \
    void HELPER(v##name##sz##irf_p0)(CPUTACHYUMState *env, const uint32_t dst,                  \
                                  const uint32_t pred,                                          \
                                  const uint32_t src1, const uint64_t imm)                      \
    {                                                                                           \
        GEN_VEC_VSHLEI_IRF_STAGE(sz, field)                                                     \
        GEN_VEC_COMMIT_P0(sz, field)                                                            \
    }                                                                                           \
    void HELPER(v##name##sz##irf_zero)(CPUTACHYUMState *env, const uint32_t dst,                \
                                  const uint32_t pred,                                          \
                                  const uint32_t src1, const uint64_t imm)                      \
    {                                                                                           \
        GEN_VEC_VSHLEI_IRF_STAGE(sz, field)                                                     \
        GEN_VEC_COMMIT_ZERO(sz, field)                                                          \
    }                                                                                           \
    void HELPER(v##name##sz##irf_merge)(CPUTACHYUMState *env, const uint32_t dst,               \
                                  const uint32_t pred,                                          \
                                  const uint32_t src1, const uint64_t imm)                      \
    {                                                                                           \
        GEN_VEC_VSHLEI_IRF_STAGE(sz, field)                                                     \
        GEN_VEC_COMMIT_MERGE(sz, field)                                                         \
    }

/*
 * Complex add/sub: compute at PAIR granularity, commit per ELEMENT.  The
 * pair op is pure integer (no exceptions), so all three variants stage every
 * pair unconditionally -- the old body only computed pairs with a selected
 * element, but an unselected element's staged value is never committed, so
 * the committed results are identical and only the commit is predicated.
 */
#define GEN_CPLX_INT_HELPER2_STAGE(sz, fn)                                    \
        for (unsigned i = 0; i < VEC_LANES_F(env, sz); i++)                   \
            env->temp1_vfpr.sz[i] = (sz##_t)                                  \
                fn(env->vfpr[src1].sz[i], env->vfpr[src2].sz[i]);

#define GEN_CPLX_INT_HELPER2(name, sz, fn)                                    \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, uint32_t dst,         \
                             uint32_t pred, uint32_t src1, uint32_t src2)     \
    {                                                                         \
        GEN_CPLX_INT_HELPER2_STAGE(sz, fn)                                    \
        for (unsigned i = 0; i < VEC_LANES_F(env, NOPAIR(sz)); i++)           \
            env->vfpr[dst].NOPAIR(sz)[i] = env->temp1_vfpr.NOPAIR(sz)[i];     \
    }                                                                         \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, uint32_t dst,       \
                             uint32_t pred, uint32_t src1, uint32_t src2)     \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
                                                                              \
        GEN_CPLX_INT_HELPER2_STAGE(sz, fn)                                    \
        /* commit per element, not by pair */                                 \
        for (unsigned i = 0; i < VEC_LANES_F(env, NOPAIR(sz)); i++)           \
            env->vfpr[dst].NOPAIR(sz)[i] =                                    \
                is_elem_selected(pred, mask, i,                               \
                    JOIN(TACHYUM_VEC_REG_ELEMENT_SIZE, NOPAIR(sz)))           \
                    ? env->temp1_vfpr.NOPAIR(sz)[i] : 0;                      \
    }                                                                         \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, uint32_t dst,      \
                             uint32_t pred, uint32_t src1, uint32_t src2)     \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
                                                                              \
        GEN_CPLX_INT_HELPER2_STAGE(sz, fn)                                    \
        /* commit per element, not by pair */                                 \
        for (unsigned i = 0; i < VEC_LANES_F(env, NOPAIR(sz)); i++)           \
            if (is_elem_selected(pred, mask, i,                               \
                    JOIN(TACHYUM_VEC_REG_ELEMENT_SIZE, NOPAIR(sz))))          \
                env->vfpr[dst].NOPAIR(sz)[i] = env->temp1_vfpr.NOPAIR(sz)[i]; \
    }

// MMADD computation dst = src1 @ src2 + src3, params:
// doff         - element offset in dst/src3
// rfrom, rto   - take these rows = M
// cols         - columns = N
// inner        - K
// sz           - dst/src3 element accessor
// fn           - compute single element in dst (across inner)
#define GEN_MAT_INT_HELPER(name, doff, rfrom, rto, cols, inner, sz, fn)    \
    void HELPER(m##name)(CPUTACHYUMState * env, uint32_t dst,              \
                         uint32_t src1, uint32_t src2, uint32_t src3)      \
    {                                                                      \
                                                                           \
        /* the computation might not fill whole vector => clear first */   \
        memset(&env->temp1_vfpr, 0, env->vec_size);                        \
                                                                           \
        for (int i = rfrom; i < rto; i++)                                  \
            for (int j = 0; j < cols; j++) {                               \
                int index = (i - rfrom) * cols + j + doff;                 \
                env->temp1_vfpr.sz[index] =                                \
                    fn(env->vfpr[src1], env->vfpr[src2],                   \
                       env->vfpr[src3].sz[index], i, j, inner);            \
            }                                                              \
        memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);          \
    }                                                                      \
                                                                           \
    void HELPER(m##name##k)(CPUTACHYUMState * env, uint32_t dst,           \
                            uint32_t src1, uint32_t src2)                  \
    {                                                                      \
        HELPER(m##name)(env, dst, src1, src2, dst);                        \
    }

/*
 * The vxtr family below scans or fills the whole register, so like everything
 * else in this file it is bounded by VEC_LANES() (predicate.h) rather than the
 * compile-time maximum: at VL < 3 the storage above env->vec_size holds
 * whatever a wider predecessor left there, which vxtrc would happily select as
 * the extracted lane.  Same reasoning as the reductions in vrf-horiz.h.inc
 * (issue #408).
 */

// instructions: vxtr, vxtrb
#define GEN_VXTR(sz)                                                               \
    void HELPER(vxtr##sz)(CPUTACHYUMState *env, const uint32_t dst,                \
                          const uint32_t pred,                                     \
                          const uint64_t val,                                      \
                          const uint32_t broadcast)                                \
    {                                                                              \
        const PRED_T mask = env->predr[pred & PRED_mask];                          \
                                                                                   \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                        \
            if (is_elem_selected(pred, mask, i, sz))                               \
                env->vfpr[dst].u##sz[i] = (i == 0 || broadcast) ? (u##sz) val : 0; \
            else if (!is_merge_mode(pred))                                         \
                env->vfpr[dst].u##sz[i] = 0;                                       \
        }                                                                          \
    }

// instructions: vxtrc, vxtrcb
#define GEN_VXTRC(sz)                                                      \
    void HELPER(vxtrc##sz)(CPUTACHYUMState *env, const uint32_t dst,       \
                           const uint32_t src1,                            \
                           const uint32_t pred,                            \
                           const uint32_t broadcast,                       \
                           const uint32_t after)                           \
    {                                                                      \
        const PRED_T mask = env->predr[pred & PRED_mask];                  \
        u##sz val;                                                         \
        int index = -1;                                                    \
                                                                           \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                  \
            if (check_LSB(mask, i, sz))                                    \
                index = i;                                                 \
        if (index != -1) {                                                 \
            if (after) {                                                   \
                index++; if (index == (int)VEC_LANES(env, sz)) index = 0;  \
            }                                                              \
            val = env->vfpr[src1].u##sz[index];                            \
            env->vfpr[dst].u##sz[0] = val;                                 \
            for (unsigned i = 1; i < VEC_LANES(env, sz); i++)              \
                env->vfpr[dst].u##sz[i] = broadcast ? val : 0;             \
        } else if (!broadcast)                                             \
            for (unsigned i = 1; i < VEC_LANES(env, sz); i++)              \
                env->vfpr[dst].u##sz[i] = 0;                               \
    }

#define GEN_VXTRC_GPR(sz)                                                    \
    void HELPER(vxtrc_gpr##sz)(CPUTACHYUMState *env, const uint32_t dst_gpr, \
                               const uint32_t src1,                          \
                               const uint32_t pred,                          \
                               const uint32_t after)                         \
    {                                                                        \
        const PRED_T mask = env->predr[pred & PRED_mask];                    \
        u##sz val;                                                           \
        int index = -1;                                                      \
                                                                             \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                    \
            if (check_LSB(mask, i, sz))                                      \
                index = i;                                                   \
        if (index != -1) {                                                   \
            if (after) {                                                     \
                index++; if (index == (int)VEC_LANES(env, sz)) index = 0;    \
            }                                                                \
            val = env->vfpr[src1].u##sz[index];                              \
            env->gpr[dst_gpr] = val;                                         \
        } else                                                               \
            env->gpr[dst_gpr] = (u##sz)env->gpr[dst_gpr];                    \
    }

#else
/* ---- decl-mode macros: expand to DEF_HELPER_* ---- */

DEF_HELPER_FLAGS_5(gvec_madd_b, TCG_CALL_NO_RWG, void, ptr, ptr, ptr, ptr, i32)
DEF_HELPER_FLAGS_5(gvec_madd_h, TCG_CALL_NO_RWG, void, ptr, ptr, ptr, ptr, i32)
DEF_HELPER_FLAGS_5(gvec_madd_w, TCG_CALL_NO_RWG, void, ptr, ptr, ptr, ptr, i32)
DEF_HELPER_FLAGS_5(gvec_madd_l, TCG_CALL_NO_RWG, void, ptr, ptr, ptr, ptr, i32)
DEF_HELPER_FLAGS_5(gvec_msub_b, TCG_CALL_NO_RWG, void, ptr, ptr, ptr, ptr, i32)
DEF_HELPER_FLAGS_5(gvec_msub_h, TCG_CALL_NO_RWG, void, ptr, ptr, ptr, ptr, i32)
DEF_HELPER_FLAGS_5(gvec_msub_w, TCG_CALL_NO_RWG, void, ptr, ptr, ptr, ptr, i32)
DEF_HELPER_FLAGS_5(gvec_msub_l, TCG_CALL_NO_RWG, void, ptr, ptr, ptr, ptr, i32)

#define GEN_VEC_HELPER1_MASK(name, sz, field, fn)                       \
    DEF_HELPER_4(v##name##sz##_mask_zero, void, env, i32, i32, i32)     \
    DEF_HELPER_4(v##name##sz##_mask_merge, void, env, i32, i32, i32)
#define GEN_VEC_HELPER2_MASK(name, sz, field, fn)                        \
    DEF_HELPER_5(v##name##sz##_mask_zero, void, env, i32, i32, i32, i32) \
    DEF_HELPER_5(v##name##sz##_mask_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_NOPRED_MULH(name, field, fn) \
    DEF_HELPER_4(v##name, void, env, i32, i32, i32)
#define GEN_VEC_NOPRED_MULX(name, field, sub_a, sub_b) \
    DEF_HELPER_4(v##name, void, env, i32, i32, i32)
#define GEN_VEC_NOPRED_MULX128(name, mulfn) \
    DEF_HELPER_4(v##name, void, env, i32, i32, i32)
#define GEN_VEC_NOPRED_PRODN(name, field, sub_a, sub_b, n) \
    DEF_HELPER_4(v##name, void, env, i32, i32, i32)
#define GEN_VEC_NOPRED_PADDN(name, field, sub_a, sub_b, n) \
    DEF_HELPER_5(v##name, void, env, i32, i32, i32, i32)
#define GEN_VEC_NOPRED_SPRODN(name, field, sub_a, sub_b, n, limit) \
    DEF_HELPER_4(v##name, void, env, i32, i32, i32)
#define GEN_VEC_NOPRED_SPADDN(name, field, sub_a, sub_b, n, limit) \
    DEF_HELPER_5(v##name, void, env, i32, i32, i32, i32)
#define GEN_VEC_NOPRED_SPROD64(name, sub_a, sub_b, limit) \
    DEF_HELPER_4(v##name, void, env, i32, i32, i32)
#define GEN_VEC_NOPRED_SPADD64_2(name, sub_a, sub_b, limit) \
    DEF_HELPER_5(v##name, void, env, i32, i32, i32, i32)
#define GEN_VEC_NOPRED_SPADD64_4(name, sub_a, sub_b, limit) \
    DEF_HELPER_5(v##name, void, env, i32, i32, i32, i32)
#define GEN_VEC_HELPER2(name, sz, field, fn)                            \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_HELPER2_IMM(name, sz, field, fn)                        \
    DEF_HELPER_5(v##name##sz##imm_p0, void, env, i32, i32, i32, i32)    \
    DEF_HELPER_5(v##name##sz##imm_zero, void, env, i32, i32, i32, i32)  \
    DEF_HELPER_5(v##name##sz##imm_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_HELPER3(name, sz, field, fn)                             \
    DEF_HELPER_6(v##name##sz##_p0, void, env, i32, i32, i32, i32, i32)   \
    DEF_HELPER_6(v##name##sz##_zero, void, env, i32, i32, i32, i32, i32) \
    DEF_HELPER_6(v##name##sz##_merge, void, env, i32, i32, i32, i32, i32)
#define GEN_VEC_CLASS_PRED(name, sz, field, fn)                         \
    DEF_HELPER_5(v##name##sz##imm_p0, void, env, i32, i32, i32, i32)    \
    DEF_HELPER_5(v##name##sz##imm_zero, void, env, i32, i32, i32, i32)  \
    DEF_HELPER_5(v##name##sz##imm_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_HELPER1(name, sz, field, fn)                            \
    DEF_HELPER_4(v##name##sz##_p0, void, env, i32, i32, i32)            \
    DEF_HELPER_4(v##name##sz##_zero, void, env, i32, i32, i32)          \
    DEF_HELPER_4(v##name##sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_HELPER1_REVERS(name, sz, field, fn)                     \
    DEF_HELPER_4(v##name##sz##_p0, void, env, i32, i32, i32)            \
    DEF_HELPER_4(v##name##sz##_zero, void, env, i32, i32, i32)          \
    DEF_HELPER_4(v##name##sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_HELPER2_AVG(name, sz, field, dblsz, fn)                 \
    DEF_HELPER_5(v##name##sz##_avg_zero, void, env, i32, i32, i32, i32) \
    DEF_HELPER_5(v##name##sz##_avg_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_PAIR_HELPER(name, sz, field, fn)                        \
    DEF_HELPER_5(vp##name##sz##_p0, void, env, i32, i32, i32, i32)      \
    DEF_HELPER_5(vp##name##sz##_zero, void, env, i32, i32, i32, i32)    \
    DEF_HELPER_5(vp##name##sz##_merge, void, env, i32, i32, i32, i32)   \
    DEF_HELPER_4(vp##name##_k##sz##_p0, void, env, i32, i32, i32)       \
    DEF_HELPER_4(vp##name##_k##sz##_zero, void, env, i32, i32, i32)     \
    DEF_HELPER_4(vp##name##_k##sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_PAIR_HELPER_WIDEN(name, sz, field1, field2, fn)         \
    DEF_HELPER_4(v##name##_p0, void, env, i32, i32, i32)                \
    DEF_HELPER_4(v##name##_zero, void, env, i32, i32, i32)              \
    DEF_HELPER_4(v##name##_merge, void, env, i32, i32, i32)
#define GEN_VEC_HELPER2_REG(name, sz, field, trim, fn)                  \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_HELPER2_IMM_MASK(name, sz, field, fn)                       \
    DEF_HELPER_5(v##name##sz##imm_mask_zero, void, env, i32, i32, i32, s32) \
    DEF_HELPER_5(v##name##sz##imm_mask_merge, void, env, i32, i32, i32, s32)
#define GEN_VEC_HELPER3_MASK(name, sz, field, fn)                             \
    DEF_HELPER_6(v##name##sz##_mask_zero, void, env, i32, i32, i32, i32, i32) \
    DEF_HELPER_6(v##name##sz##_mask_merge, void, env, i32, i32, i32, i32, i32)
#define GEN_VEC_HELPER3_IMM(name, sz, fn)                                \
    DEF_HELPER_6(v##name##sz##_p0, void, env, i32, i32, i32, i32, i32)   \
    DEF_HELPER_6(v##name##sz##_zero, void, env, i32, i32, i32, i32, i32) \
    DEF_HELPER_6(v##name##sz##_merge, void, env, i32, i32, i32, i32, i32)
#define GEN_VEC_HELPER3_IMM_LANE(name, sz, field, fn)                            \
    DEF_HELPER_6(v##name##sz##imm_lane_p0, void, env, i32, i32, i32, i32, i32)   \
    DEF_HELPER_6(v##name##sz##imm_lane_zero, void, env, i32, i32, i32, i32, i32) \
    DEF_HELPER_6(v##name##sz##imm_lane_merge, void, env, i32, i32, i32, i32, i32)
#define GEN_VEC_HELPER1_IM_VECTOR(name, sz, field)                          \
    DEF_HELPER_5(v##name##sz##imm_mask_zero, void, env, i32, i32, i32, i32) \
    DEF_HELPER_5(v##name##sz##imm_mask_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_HELPER1_VECTOR(name, sz, field)                         \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)

#define GEN_VEC_SHF(name, sz, lane)                                     \
    DEF_HELPER_5(name##_p0, void, env, i32, i32, i32, i32)              \
    DEF_HELPER_5(name##_zero, void, env, i32, i32, i32, i32)            \
    DEF_HELPER_5(name##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_SHF_TRIM(name, sz)                                      \
    DEF_HELPER_6(name##_p0, void, env, i32, i32, i32, i32, i32)         \
    DEF_HELPER_6(name##_zero, void, env, i32, i32, i32, i32, i32)       \
    DEF_HELPER_6(name##_merge, void, env, i32, i32, i32, i32, i32)
#define GEN_VEC_SHF_2(name, sz, lane)                                   \
    DEF_HELPER_7(name##_p0, void, env, i32, i32, i32, i32, i32, i32)    \
    DEF_HELPER_7(name##_zero, void, env, i32, i32, i32, i32, i32, i32)  \
    DEF_HELPER_7(name##_merge, void, env, i32, i32, i32, i32, i32, i32)
#define GEN_VEC_SHF_2_TRIM(name, sz)                                    \
    DEF_HELPER_7(name##_p0, void, env, i32, i32, i32, i32, i32, i32)    \
    DEF_HELPER_7(name##_zero, void, env, i32, i32, i32, i32, i32, i32)  \
    DEF_HELPER_7(name##_merge, void, env, i32, i32, i32, i32, i32, i32)
#define GEN_VEC_SHFL_IMM(name, sz)                                      \
    DEF_HELPER_5(name##_p0, void, env, i32, i32, i32, i32)              \
    DEF_HELPER_5(name##_zero, void, env, i32, i32, i32, i32)            \
    DEF_HELPER_5(name##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_SHFL_2_IMM(name, sz)                                    \
    DEF_HELPER_7(name##_p0, void, env, i32, i32, i32, i32, i32, i32)    \
    DEF_HELPER_7(name##_zero, void, env, i32, i32, i32, i32, i32, i32)  \
    DEF_HELPER_7(name##_merge, void, env, i32, i32, i32, i32, i32, i32)
#define GEN_VEC_VSHFQ_1(name, sz)                                       \
    DEF_HELPER_5(name##_p0, void, env, i32, i32, i32, i32)              \
    DEF_HELPER_5(name##_zero, void, env, i32, i32, i32, i32)            \
    DEF_HELPER_5(name##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VSHFQ(name, sz)                                         \
    DEF_HELPER_7(name##_p0, void, env, i32, i32, i32, i32, i32, i32)    \
    DEF_HELPER_7(name##_zero, void, env, i32, i32, i32, i32, i32, i32)  \
    DEF_HELPER_7(name##_merge, void, env, i32, i32, i32, i32, i32, i32)
#define GEN_VEC_VSHFLP(name, sz)                                        \
    DEF_HELPER_6(name##_p0, void, env, i32, i32, i32, i32, i32)         \
    DEF_HELPER_6(name##_zero, void, env, i32, i32, i32, i32, i32)       \
    DEF_HELPER_6(name##_merge, void, env, i32, i32, i32, i32, i32)
#define GEN_VEC_VSHFLP_NOMASK(name, sz)                                 \
    DEF_HELPER_5(name, void, env, i32, i32, i32, i32)

#define GEN_VEC_VPCK1(name, dst_sz, dst_field, src_sz, src_field)                 \
    DEF_HELPER_4(v##name##1_##dst_sz##_##src_sz##_p0, void, env, i32, i32, i32)   \
    DEF_HELPER_4(v##name##1_##dst_sz##_##src_sz##_zero, void, env, i32, i32, i32) \
    DEF_HELPER_4(v##name##1_##dst_sz##_##src_sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_VPCK(name, dst_sz, dst_field, src_sz, src_field)                   \
    DEF_HELPER_5(v##name##dst_sz##_##src_sz##_p0, void, env, i32, i32, i32, i32)   \
    DEF_HELPER_5(v##name##dst_sz##_##src_sz##_zero, void, env, i32, i32, i32, i32) \
    DEF_HELPER_5(v##name##dst_sz##_##src_sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VPCKL(name, dst_sz, dst_field, src_sz, src_field)                     \
    DEF_HELPER_5(v##name##l##dst_sz##_##src_sz##_p0, void, env, i32, i32, i32, i32)   \
    DEF_HELPER_5(v##name##l##dst_sz##_##src_sz##_zero, void, env, i32, i32, i32, i32) \
    DEF_HELPER_5(v##name##l##dst_sz##_##src_sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VZIPL(name, sz, field, is_h)                            \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VUNPK(name, dst_sz, dst_field, src_sz, src_field, is_h)       \
    DEF_HELPER_4(v##name##dst_sz##_##src_sz##_p0, void, env, i32, i32, i32)   \
    DEF_HELPER_4(v##name##dst_sz##_##src_sz##_zero, void, env, i32, i32, i32) \
    DEF_HELPER_4(v##name##dst_sz##_##src_sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_VSADMx(name)                                            \
    DEF_HELPER_5(v##name, void, env, i32, i32, i32, i32)
#define GEN_VEC_VSADTx(name)                                            \
    DEF_HELPER_5(v##name, void, env, i32, i32, i32, i32)
#define GEN_VEC_VCONFL(sz, field)                                       \
    DEF_HELPER_4(vconfl##sz##_p0, void, env, i32, i32, i32)             \
    DEF_HELPER_4(vconfl##sz##_zero, void, env, i32, i32, i32)           \
    DEF_HELPER_4(vconfl##sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_VLUT(sz, field)                                            \
    DEF_HELPER_7(vlut##sz##_p0, void, env, i32, i32, i32, i32, i32, i32)   \
    DEF_HELPER_7(vlut##sz##_zero, void, env, i32, i32, i32, i32, i32, i32) \
    DEF_HELPER_7(vlut##sz##_merge, void, env, i32, i32, i32, i32, i32, i32)
#define GEN_VEC_VFILL(sz, field)                                        \
    DEF_HELPER_4(vfill##sz##_zero, void, env, i32, i32, i32)            \
    DEF_HELPER_4(vfill##sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_VFILLI(sz, field)                                       \
    DEF_HELPER_4(vfilli##sz##_zero, void, env, i32, i32, i64)           \
    DEF_HELPER_4(vfilli##sz##_merge, void, env, i32, i32, i64)
#define GEN_VEC_VSQC(sz, field)                                         \
    DEF_HELPER_4(vsqc##sz##_zero, void, env, i32, i32, i32)             \
    DEF_HELPER_4(vsqc##sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_VMOVE(sz, field)                                            \
    DEF_HELPER_7(vmove##sz##_p0, void, env, i32, i32, i32, i32, i32, i32)   \
    DEF_HELPER_7(vmove##sz##_zero, void, env, i32, i32, i32, i32, i32, i32) \
    DEF_HELPER_7(vmove##sz##_merge, void, env, i32, i32, i32, i32, i32, i32)
#define GEN_VEC_VXPND(sz, field)                                        \
    DEF_HELPER_4(vxpnd##sz, void, env, i32, i32, i32)
#define GEN_VEC_VCMPRS(sz, field)                                       \
    DEF_HELPER_4(vcmprs##sz, void, env, i32, i32, i32)
#define GEN_VEC_VBGTHR(name, sz, field)                                 \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VBSCTR(name, sz, field)                                 \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VZIP(name, sz, field)                                   \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VZIPH(name, sz, field)                                  \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VEVN(name, sz, field)                                   \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VEVNL(name, sz, field)                                  \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VODD(name, sz, field)                                   \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VEVN1(name, sz, field)                                  \
    DEF_HELPER_4(v##name##_##sz##_p0, void, env, i32, i32, i32)         \
    DEF_HELPER_4(v##name##_##sz##_zero, void, env, i32, i32, i32)       \
    DEF_HELPER_4(v##name##_##sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_VODD1(name, sz, field)                                  \
    DEF_HELPER_4(v##name##_##sz##_p0, void, env, i32, i32, i32)         \
    DEF_HELPER_4(v##name##_##sz##_zero, void, env, i32, i32, i32)       \
    DEF_HELPER_4(v##name##_##sz##_merge, void, env, i32, i32, i32)
#define GEN_VEC_VODDL(name, sz, field)                                  \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_VSHLEI(name, sz, field)                                      \
    DEF_HELPER_6(v##name##sz##imm_p0, void, env, i32, i32, i32, i32, i32)    \
    DEF_HELPER_6(v##name##sz##imm_zero, void, env, i32, i32, i32, i32, i32)  \
    DEF_HELPER_6(v##name##sz##imm_merge, void, env, i32, i32, i32, i32, i32) \
    DEF_HELPER_5(v##name##sz##irf_p0, void, env, i32, i32, i32, i64)         \
    DEF_HELPER_5(v##name##sz##irf_zero, void, env, i32, i32, i32, i64)       \
    DEF_HELPER_5(v##name##sz##irf_merge, void, env, i32, i32, i32, i64)
#define GEN_CPLX_INT_HELPER2(name, sz, fn)                              \
    DEF_HELPER_5(v##name##sz##_p0, void, env, i32, i32, i32, i32)       \
    DEF_HELPER_5(v##name##sz##_zero, void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_MAT_INT_HELPER(name, doff, rfrom, rto, cols, inner, sz, fn) \
    DEF_HELPER_5(m##name, void, env, i32, i32, i32, i32)                \
    DEF_HELPER_4(m##name##k, void, env, i32, i32, i32)
#define GEN_VXTR(sz)                                                    \
    DEF_HELPER_5(vxtr##sz, void, env, i32, i32, i64, i32)
#define GEN_VXTRC(sz)                                                   \
    DEF_HELPER_6(vxtrc##sz, void, env, i32, i32, i32, i32, i32)
#define GEN_VXTRC_GPR(sz)                                               \
    DEF_HELPER_5(vxtrc_gpr##sz, void, env, i32, i32, i32, i32)
#endif

/* ---- invocation table (wrappers + table) ---- */

#define GEN_VEC_HELPER1_MASK_1248(name, signed, fn) \
    GEN_VEC_HELPER1_MASK(name,  8, signed##8,  fn)  \
    GEN_VEC_HELPER1_MASK(name, 16, signed##16, fn)  \
    GEN_VEC_HELPER1_MASK(name, 32, signed##32, fn)  \
    GEN_VEC_HELPER1_MASK(name, 64, signed##64, fn)

#define GEN_VEC_HELPER2_MASK_1248(name, signed, fn) \
    GEN_VEC_HELPER2_MASK(name,  8, signed##8,  fn)  \
    GEN_VEC_HELPER2_MASK(name, 16, signed##16, fn)  \
    GEN_VEC_HELPER2_MASK(name, 32, signed##32, fn)  \
    GEN_VEC_HELPER2_MASK(name, 64, signed##64, fn)

#define GEN_VEC_HELPER3_1248(name, signed, fn) \
    GEN_VEC_HELPER3(name,  8, signed##8,  fn)  \
    GEN_VEC_HELPER3(name, 16, signed##16, fn)  \
    GEN_VEC_HELPER3(name, 32, signed##32, fn)  \
    GEN_VEC_HELPER3(name, 64, signed##64, fn)

#define GEN_VEC_HELPER2_AVG_1248(name, signed, fn)             \
    GEN_VEC_HELPER2_AVG(name,  8, signed##8,  signed##16,  fn) \
    GEN_VEC_HELPER2_AVG(name, 16, signed##16, signed##32,  fn) \
    GEN_VEC_HELPER2_AVG(name, 32, signed##32, signed##64,  fn) \
    GEN_VEC_HELPER2_AVG(name, 64, signed##64, signed##128, fn)

#define GEN_VEC_PAIR_HELPER_1248(name, signed, fn) \
    GEN_VEC_PAIR_HELPER(name,  8, signed##8,  fn)  \
    GEN_VEC_PAIR_HELPER(name, 16, signed##16, fn)  \
    GEN_VEC_PAIR_HELPER(name, 32, signed##32, fn)  \
    GEN_VEC_PAIR_HELPER(name, 64, signed##64, fn)

#define GEN_VEC_HELPER3_MASK_1248(name, signed, fn) \
    GEN_VEC_HELPER3_MASK(name,  8, signed##8,  fn)  \
    GEN_VEC_HELPER3_MASK(name, 16, signed##16, fn)  \
    GEN_VEC_HELPER3_MASK(name, 32, signed##32, fn)  \
    GEN_VEC_HELPER3_MASK(name, 64, signed##64, fn)

#define GEN_VEC_HELPER2_IMM_1248(name, signed, fn) \
    GEN_VEC_HELPER2_IMM(name,  8, signed##8,  fn)  \
    GEN_VEC_HELPER2_IMM(name, 16, signed##16, fn)  \
    GEN_VEC_HELPER2_IMM(name, 32, signed##32, fn)  \
    GEN_VEC_HELPER2_IMM(name, 64, signed##64, fn)

#define GEN_VEC_HELPER2_IMM_MASK_1248(name, signed, fn) \
    GEN_VEC_HELPER2_IMM_MASK(name,  8, signed##8,  fn)  \
    GEN_VEC_HELPER2_IMM_MASK(name, 16, signed##16, fn)  \
    GEN_VEC_HELPER2_IMM_MASK(name, 32, signed##32, fn)  \
    GEN_VEC_HELPER2_IMM_MASK(name, 64, signed##64, fn)

/* shlr/shrr/sarr: the full-width (~0x0) shift-count trim at every size */
#define GEN_VEC_HELPER2_REG_1248(name, signed, fn)      \
    GEN_VEC_HELPER2_REG(name,  8, signed##8,  ~0x0, fn) \
    GEN_VEC_HELPER2_REG(name, 16, signed##16, ~0x0, fn) \
    GEN_VEC_HELPER2_REG(name, 32, signed##32, ~0x0, fn) \
    GEN_VEC_HELPER2_REG(name, 64, signed##64, ~0x0, fn)

#define GEN_VEC_HELPER3_IMM_1248(name, fn) \
    GEN_VEC_HELPER3_IMM(name,  8, fn)      \
    GEN_VEC_HELPER3_IMM(name, 16, fn)      \
    GEN_VEC_HELPER3_IMM(name, 32, fn)      \
    GEN_VEC_HELPER3_IMM(name, 64, fn)

/* apply GEN(sz, field) at all element sizes */
#define GEN_VEC_SZ_1248(GEN, signed) \
    GEN(8,  signed##8)               \
    GEN(16, signed##16)              \
    GEN(32, signed##32)              \
    GEN(64, signed##64)
#define GEN_VEC_SZ_ALL(GEN, signed) \
    GEN_VEC_SZ_1248(GEN, signed)    \
    GEN(128, signed##128)

/* apply GEN(name, sz, field) at all element sizes */
#define GEN_VEC_NAME_1248(GEN, name, signed) \
    GEN(name,  8, signed##8)                 \
    GEN(name, 16, signed##16)                \
    GEN(name, 32, signed##32)                \
    GEN(name, 64, signed##64)

/* apply GEN(name_<b|h|w|l>, sz[, lane]) at all element sizes */
#define GEN_VEC_BHWL(GEN, name) \
    GEN(name##_b,  8)           \
    GEN(name##_h, 16)           \
    GEN(name##_w, 32)           \
    GEN(name##_l, 64)
#define GEN_VEC_BHWL_LANE(GEN, name, lane) \
    GEN(name##_b,  8, lane)                \
    GEN(name##_h, 16, lane)                \
    GEN(name##_w, 32, lane)                \
    GEN(name##_l, 64, lane)

/* apply GEN(name, dsz, dfield, ssz, sfield) at the narrowing size pairs */
#define GEN_VEC_PCK_PAIRS(GEN, name, dsigned, ssigned) \
    GEN(name,  8, dsigned##8,  16, ssigned##16)        \
    GEN(name, 16, dsigned##16, 32, ssigned##32)        \
    GEN(name, 32, dsigned##32, 64, ssigned##64)

/* the three widening size pairs of one VUNPK flavor */
#define GEN_VEC_VUNPK_PAIRS(name, signed, is_h)               \
    GEN_VEC_VUNPK(name, 16, signed##16,  8, signed##8,  is_h) \
    GEN_VEC_VUNPK(name, 32, signed##32, 16, signed##16, is_h) \
    GEN_VEC_VUNPK(name, 64, signed##64, 32, signed##32, is_h)

#define GEN_VEC_VZIPL_1248(name, is_h) \
    GEN_VEC_VZIPL(name,  8, i8,  is_h) \
    GEN_VEC_VZIPL(name, 16, i16, is_h) \
    GEN_VEC_VZIPL(name, 32, i32, is_h) \
    GEN_VEC_VZIPL(name, 64, i64, is_h)

GEN_VEC_HELPER1_REVERS(reve,  8, u8, IDENT)
GEN_VEC_HELPER1_REVERS(reve, 16, u16, IDENT)
GEN_VEC_HELPER1_REVERS(reve, 32, u32, IDENT)
GEN_VEC_HELPER1_REVERS(reve, 64, u64, IDENT)

GEN_VEC_HELPER2_MASK_1248(add, u, ADD)
GEN_VEC_HELPER2_MASK_1248(sub, u, SUB)

GEN_VEC_HELPER2_IMM_MASK_1248(addi, i, ADD)

GEN_VEC_HELPER2_MASK_1248(ssadd, i, SSADD)
GEN_VEC_HELPER2_MASK_1248(usadd, u, USADD)

GEN_VEC_HELPER2_MASK_1248(sssub, i, SSSUB)
GEN_VEC_HELPER2_MASK_1248(ussub, u, USSUB)

GEN_VEC_HELPER2_AVG_1248(avg,   u, AVG)
GEN_VEC_HELPER2_AVG_1248(avgc,  u, AVGC)
GEN_VEC_HELPER2_AVG_1248(avgs,  i, AVG)
GEN_VEC_HELPER2_AVG_1248(avgcs, i, AVGC)

GEN_VEC_HELPER2_MASK_1248(mul,  u, MUL)

GEN_VEC_HELPER2_MASK_1248(umin, u, MIN)
GEN_VEC_HELPER2_MASK_1248(smin, i, MIN)
GEN_VEC_HELPER2_MASK_1248(umax, u, MAX)
GEN_VEC_HELPER2_MASK_1248(smax, i, MAX)

GEN_VEC_PAIR_HELPER_1248(add,  u, ADD)
GEN_VEC_PAIR_HELPER_1248(sub,  u, SUB)
GEN_VEC_PAIR_HELPER_1248(umin, u, MIN)
GEN_VEC_PAIR_HELPER_1248(smin, i, MIN)
GEN_VEC_PAIR_HELPER_1248(umax, u, MAX)
GEN_VEC_PAIR_HELPER_1248(smax, i, MAX)

#define GEN_VEC_PAIR_HELPER_WIDEN_ALL(name, fn)               \
    GEN_VEC_PAIR_HELPER_WIDEN(name##p_b2h,   8, u8,  u16, fn) \
    GEN_VEC_PAIR_HELPER_WIDEN(name##p_h2w,  16, u16, u32, fn) \
    GEN_VEC_PAIR_HELPER_WIDEN(name##p_w2l,  32, u32, u64, fn) \
    GEN_VEC_PAIR_HELPER_WIDEN(name##ps_b2h,  8, i8,  i16, fn) \
    GEN_VEC_PAIR_HELPER_WIDEN(name##ps_h2w, 16, i16, i32, fn) \
    GEN_VEC_PAIR_HELPER_WIDEN(name##ps_w2l, 32, i32, i64, fn)

GEN_VEC_PAIR_HELPER_WIDEN_ALL(add, ADD)
GEN_VEC_PAIR_HELPER_WIDEN_ALL(sub, SUB)

GEN_VEC_HELPER2_MASK_1248(and,  u, AND)
GEN_VEC_HELPER2_MASK_1248(or,   u, OR)
GEN_VEC_HELPER2_MASK_1248(andc, u, ANN)
GEN_VEC_HELPER2_MASK_1248(orc,  u, ORC)
GEN_VEC_HELPER2_MASK_1248(xor,  u, XOR)
GEN_VEC_HELPER2_MASK_1248(eqv,  u, EQV)
GEN_VEC_HELPER1_MASK_1248(not,  u, NOT)

GEN_VEC_HELPER2_IMM_1248(addltm, i, VADDLTM)
GEN_VEC_HELPER2_IMM_1248(andm,   u, VANDM)
GEN_VEC_HELPER2_IMM_1248(annm,   u, VANNM)
GEN_VEC_HELPER2_IMM_1248(orm,    u, VORM)
GEN_VEC_HELPER2_IMM_1248(ornm,   u, VORNM)
GEN_VEC_HELPER2_IMM_1248(xorm,   u, VXORM)
GEN_VEC_HELPER2_IMM_1248(xnrm,   u, VXNRM)

GEN_VEC_HELPER2_MASK_1248(shlv_nomod, u, SHL)
GEN_VEC_HELPER2_MASK_1248(shrv_nomod, u, SHR)
GEN_VEC_HELPER2_MASK_1248(sarv_nomod, i, SAR)
GEN_VEC_HELPER2_MASK(rotlv,  8,  u8, ROL8)
GEN_VEC_HELPER2_MASK(rotlv, 16, u16, ROL16)
GEN_VEC_HELPER2_MASK(rotlv, 32, u32, ROL32)
GEN_VEC_HELPER2_MASK(rotlv, 64, u64, ROL64)
GEN_VEC_HELPER2_MASK(rotrv,  8,  u8, ROR8)
GEN_VEC_HELPER2_MASK(rotrv, 16, u16, ROR16)
GEN_VEC_HELPER2_MASK(rotrv, 32, u32, ROR32)
GEN_VEC_HELPER2_MASK(rotrv, 64, u64, ROR64)

GEN_VEC_HELPER2_IMM_MASK_1248(shli, u, SHL)
GEN_VEC_HELPER2_IMM_MASK_1248(shri, u, SHR)
GEN_VEC_HELPER2_IMM_MASK_1248(sari, i, SAR)
GEN_VEC_HELPER2_IMM_MASK(rotli,  8,  u8, ROL8)
GEN_VEC_HELPER2_IMM_MASK(rotli, 16, u16, ROL16)
GEN_VEC_HELPER2_IMM_MASK(rotli, 32, u32, ROL32)
GEN_VEC_HELPER2_IMM_MASK(rotli, 64, u64, ROL64)

GEN_VEC_HELPER2_REG_1248(shlr, u, SHL)
GEN_VEC_HELPER2_REG_1248(shrr, u, SHR)
GEN_VEC_HELPER2_REG_1248(sarr, i, SAR)
GEN_VEC_HELPER2_REG(rorr,  8,  u8, 0x07, ROR8)
GEN_VEC_HELPER2_REG(rorr, 16, u16, 0x0F, ROR16)
GEN_VEC_HELPER2_REG(rorr, 32, u32, 0x1F, ROR32)
GEN_VEC_HELPER2_REG(rorr, 64, u64, 0x3F, ROR64)
GEN_VEC_HELPER2_REG(rolr,  8,  u8, 0x07, ROL8)
GEN_VEC_HELPER2_REG(rolr, 16, u16, 0x0F, ROL16)
GEN_VEC_HELPER2_REG(rolr, 32, u32, 0x1F, ROL32)
GEN_VEC_HELPER2_REG(rolr, 64, u64, 0x3F, ROL64)

GEN_VEC_HELPER2_MASK_1248(sign,  i, SIGN)
GEN_VEC_HELPER2_MASK_1248(nsign, i, NSIGN)

GEN_VEC_HELPER1_MASK(sx8_,  16, i16, SXB16)
GEN_VEC_HELPER1_MASK(sx8_,  32, i32, SXB32)
GEN_VEC_HELPER1_MASK(sx8_,  64, i64, SXB64)
GEN_VEC_HELPER1_MASK(sx16_, 32, i32, SXH32)
GEN_VEC_HELPER1_MASK(sx16_, 64, i64, SXH64)
GEN_VEC_HELPER1_MASK(sx32_, 64, i64, SXW64)

GEN_VEC_HELPER1_MASK_1248(abs,  i, ABS)
GEN_VEC_HELPER1_MASK_1248(neg,  i, NEG)
GEN_VEC_HELPER1_MASK_1248(mov,  u, MOV)

GEN_VEC_HELPER1_MASK(clz,    8,  u8, CLZ8)
GEN_VEC_HELPER1_MASK(clz,   16, u16, CLZ16)
GEN_VEC_HELPER1_MASK(clz,   32, u32, clz32)
GEN_VEC_HELPER1_MASK(clz,   64, u64, clz64)
GEN_VEC_HELPER1_MASK(ctz,    8,  u8, CTZ8)
GEN_VEC_HELPER1_MASK(ctz,   16, u16, CTZ16)
GEN_VEC_HELPER1_MASK(ctz,   32, u32, ctz32)
GEN_VEC_HELPER1_MASK(ctz,   64, u64, ctz64)
GEN_VEC_HELPER1_MASK(ctpop,  8,  u8, ctpop8)
GEN_VEC_HELPER1_MASK(ctpop, 16, u16, ctpop16)
GEN_VEC_HELPER1_MASK(ctpop, 32, u32, ctpop32)
GEN_VEC_HELPER1_MASK(ctpop, 64, u64, ctpop64)
GEN_VEC_HELPER1_MASK(par,    8,  u8, PAR8)
GEN_VEC_HELPER1_MASK(par,   16, u16, PAR16)
GEN_VEC_HELPER1_MASK(par,   32, u32, PAR32)
GEN_VEC_HELPER1_MASK(par,   64, u64, PAR64)

/*
 * Unpredicated widening-multiply / pairwise-product families (#461).  Names
 * are v<op><elem-bits>_<sub-bits> with a u/s/us read-signedness suffix where
 * the family has one; the saturating limits and their pairing with the read
 * signedness are the IR emitters' verbatim (see the generator comment).
 */
GEN_VEC_NOPRED_MULH(mulh8u,   u8, MULH8U)
GEN_VEC_NOPRED_MULH(mulh16u, u16, MULH16U)
GEN_VEC_NOPRED_MULH(mulh32u, u32, MULH32U)
GEN_VEC_NOPRED_MULH(mulh64u, u64, MULH64U)
GEN_VEC_NOPRED_MULH(mulh8s,   i8, MULH8S)
GEN_VEC_NOPRED_MULH(mulh16s, i16, MULH16S)
GEN_VEC_NOPRED_MULH(mulh32s, i32, MULH32S)
GEN_VEC_NOPRED_MULH(mulh64s, i64, MULH64S)

GEN_VEC_NOPRED_MULX(mulx16_8u,  u16,  u8,  u8)
GEN_VEC_NOPRED_MULX(mulx16_8s,  u16,  i8,  i8)
GEN_VEC_NOPRED_MULX(mulx32_16u, u32, u16, u16)
GEN_VEC_NOPRED_MULX(mulx32_16s, u32, i16, i16)
GEN_VEC_NOPRED_MULX(mulx64_32u, u64, u32, u32)
GEN_VEC_NOPRED_MULX(mulx64_32s, u64, i32, i32)
GEN_VEC_NOPRED_MULX128(mulx128_64u, mulu64)
GEN_VEC_NOPRED_MULX128(mulx128_64s, muls64)

GEN_VEC_NOPRED_PRODN(prod2_16_8u,   u16,  u8,  u8, 2)
GEN_VEC_NOPRED_PRODN(prod2_16_8s,   u16,  i8,  i8, 2)
GEN_VEC_NOPRED_PRODN(prod2_16_8us,  u16,  u8,  i8, 2)
GEN_VEC_NOPRED_PRODN(prod2_32_16u,  u32, u16, u16, 2)
GEN_VEC_NOPRED_PRODN(prod2_32_16s,  u32, i16, i16, 2)
GEN_VEC_NOPRED_PRODN(prod2_32_16us, u32, u16, i16, 2)
GEN_VEC_NOPRED_PRODN(prod2_64_32u,  u64, u32, u32, 2)
GEN_VEC_NOPRED_PRODN(prod2_64_32s,  u64, i32, i32, 2)
GEN_VEC_NOPRED_PRODN(prod2_64_32us, u64, u32, i32, 2)
GEN_VEC_NOPRED_PRODN(prod4_32_8u,   u32,  u8,  u8, 4)
GEN_VEC_NOPRED_PRODN(prod4_32_8s,   u32,  i8,  i8, 4)
GEN_VEC_NOPRED_PRODN(prod4_32_8us,  u32,  u8,  i8, 4)
GEN_VEC_NOPRED_PRODN(prod4_64_16u,  u64, u16, u16, 4)
GEN_VEC_NOPRED_PRODN(prod4_64_16s,  u64, i16, i16, 4)
GEN_VEC_NOPRED_PRODN(prod4_64_16us, u64, u16, i16, 4)

GEN_VEC_NOPRED_SPRODN(sprod2_16_8,  u16,  u8,  u8, 2, 0x7FFF)
GEN_VEC_NOPRED_SPRODN(sprod2_32_16, u32, u16, u16, 2, 0x7FFFFFFF)
GEN_VEC_NOPRED_SPROD64(sprod2_64_32, u32, u32, 0x7FFFFFFFFFFFFFFFULL)

GEN_VEC_NOPRED_PADDN(padd2_16_8u,   u16,  u8,  u8, 2)
GEN_VEC_NOPRED_PADDN(padd2_16_8s,   u16,  i8,  i8, 2)
GEN_VEC_NOPRED_PADDN(padd2_16_8us,  u16,  u8,  i8, 2)
GEN_VEC_NOPRED_PADDN(padd2_32_16u,  u32, u16, u16, 2)
GEN_VEC_NOPRED_PADDN(padd2_32_16s,  u32, i16, i16, 2)
GEN_VEC_NOPRED_PADDN(padd2_32_16us, u32, u16, i16, 2)
GEN_VEC_NOPRED_PADDN(padd2_64_32u,  u64, u32, u32, 2)
GEN_VEC_NOPRED_PADDN(padd2_64_32s,  u64, i32, i32, 2)
GEN_VEC_NOPRED_PADDN(padd2_64_32us, u64, u32, i32, 2)
GEN_VEC_NOPRED_PADDN(padd4_32_8u,   u32,  u8,  u8, 4)
GEN_VEC_NOPRED_PADDN(padd4_32_8s,   u32,  i8,  i8, 4)
GEN_VEC_NOPRED_PADDN(padd4_32_8us,  u32,  u8,  i8, 4)
GEN_VEC_NOPRED_PADDN(padd4_64_16u,  u64, u16, u16, 4)
GEN_VEC_NOPRED_PADDN(padd4_64_16s,  u64, i16, i16, 4)
GEN_VEC_NOPRED_PADDN(padd4_64_16us, u64, u16, i16, 4)

GEN_VEC_NOPRED_SPADDN(spadd2_16_8,    u16,  u8,  u8, 2, 0x7FFF)
GEN_VEC_NOPRED_SPADDN(spadds2_16_8,   u16,  i8,  i8, 2, 0xFFFF)
GEN_VEC_NOPRED_SPADDN(spaddus2_16_8,  u16,  u8,  i8, 2, 0xFFFF)
GEN_VEC_NOPRED_SPADDN(spadd2_32_16,   u32, u16, u16, 2, 0x7FFFFFFF)
GEN_VEC_NOPRED_SPADDN(spadds2_32_16,  u32, i16, i16, 2, 0x7FFFFFFF)
GEN_VEC_NOPRED_SPADDN(spaddus2_32_16, u32, u16, i16, 2, 0x7FFFFFFF)
GEN_VEC_NOPRED_SPADDN(spadd4_32_8,    u32,  u8,  u8, 4, 0x7FFFFFFF)
GEN_VEC_NOPRED_SPADDN(spadds4_32_8,   u32,  i8,  i8, 4, 0xFFFFFFFF)
GEN_VEC_NOPRED_SPADDN(spaddus4_32_8,  u32,  u8,  i8, 4, 0xFFFFFFFF)
GEN_VEC_NOPRED_SPADD64_2(spadd2_64_32,   u32, u32, 0x7FFFFFFFFFFFFFFFULL)
GEN_VEC_NOPRED_SPADD64_2(spadds2_64_32,  i32, i32, 0xFFFFFFFFFFFFFFFFULL)
GEN_VEC_NOPRED_SPADD64_2(spaddus2_64_32, u32, i32, 0xFFFFFFFFFFFFFFFFULL)
GEN_VEC_NOPRED_SPADD64_4(spadd4_64_16,   u16, u16, 0x7FFFFFFFFFFFFFFFULL)
GEN_VEC_NOPRED_SPADD64_4(spadds4_64_16,  i16, i16, 0xFFFFFFFFFFFFFFFFULL)
GEN_VEC_NOPRED_SPADD64_4(spaddus4_64_16, u16, i16, 0xFFFFFFFFFFFFFFFFULL)
GEN_VEC_HELPER1_MASK(rev,   16, u16, bswap16)
GEN_VEC_HELPER1_MASK(rev,   32, u32, bswap32)
GEN_VEC_HELPER1_MASK(rev,   64, u64, bswap64)
GEN_VEC_HELPER1(rbit,   8,  u8, revbit8)
GEN_VEC_HELPER1(rbit,  16, u16, revbit16)
GEN_VEC_HELPER1(rbit,  32, u32, revbit32)
GEN_VEC_HELPER1(rbit,  64, u64, revbit64)

GEN_VEC_HELPER1_IM_VECTOR(shle,  8,  u8)
GEN_VEC_HELPER1_IM_VECTOR(shle, 16, u16)
GEN_VEC_HELPER1_IM_VECTOR(shle, 32, u32)
GEN_VEC_HELPER1_IM_VECTOR(shle, 64, u64)

GEN_VEC_HELPER1_IM_VECTOR(shre,  8,  u8)
GEN_VEC_HELPER1_IM_VECTOR(shre, 16, u16)
GEN_VEC_HELPER1_IM_VECTOR(shre, 32, u32)
GEN_VEC_HELPER1_IM_VECTOR(shre, 64, u64)

GEN_VEC_HELPER1_IM_VECTOR(role,  8,  u8)
GEN_VEC_HELPER1_IM_VECTOR(role, 16, u16)
GEN_VEC_HELPER1_IM_VECTOR(role, 32, u32)
GEN_VEC_HELPER1_IM_VECTOR(role, 64, u64)

GEN_VEC_HELPER1_VECTOR(shle,  8,  u8)
GEN_VEC_HELPER1_VECTOR(shle, 16, u16)
GEN_VEC_HELPER1_VECTOR(shle, 32, u32)
GEN_VEC_HELPER1_VECTOR(shle, 64, u64)

GEN_VEC_HELPER1_VECTOR(shre,  8,  u8)
GEN_VEC_HELPER1_VECTOR(shre, 16, u16)
GEN_VEC_HELPER1_VECTOR(shre, 32, u32)
GEN_VEC_HELPER1_VECTOR(shre, 64, u64)

GEN_VEC_HELPER1_VECTOR(role,  8,  u8)
GEN_VEC_HELPER1_VECTOR(role, 16, u16)
GEN_VEC_HELPER1_VECTOR(role, 32, u32)
GEN_VEC_HELPER1_VECTOR(role, 64, u64)

GEN_VEC_HELPER1_VECTOR(rore,  8,  u8)
GEN_VEC_HELPER1_VECTOR(rore, 16, u16)
GEN_VEC_HELPER1_VECTOR(rore, 32, u32)
GEN_VEC_HELPER1_VECTOR(rore, 64, u64)

/* in-lane 1 source shuffles */
GEN_VEC_BHWL_LANE(GEN_VEC_SHF, vshfl, true)

GEN_VEC_SHFL_IMM(vshfl_i_h, 16)
GEN_VEC_SHFL_IMM(vshfl_i_w, 32)
GEN_VEC_SHFL_IMM(vshfl_i_l, 64)

/* out-of-lane 1 source shuffles */
GEN_VEC_BHWL_LANE(GEN_VEC_SHF, vshf, false)

/* 1 source shuffles with "trim control" */
GEN_VEC_BHWL(GEN_VEC_SHF_TRIM, vshf_i)

/* in-lane 2 source shuffles */
GEN_VEC_BHWL_LANE(GEN_VEC_SHF_2, vshfl_2, true)

GEN_VEC_SHFL_2_IMM(vshfl_i_2_w, 32)
GEN_VEC_SHFL_2_IMM(vshfl_i_2_l, 64)

/* 1 source shuffles in quarter-vlen chunks */
GEN_VEC_VSHFQ_1(vshfq_1_b,  8)
GEN_VEC_VSHFQ_1(vshfq_1_h, 16)
GEN_VEC_VSHFQ_1(vshfq_1_w, 32)
GEN_VEC_VSHFQ_1(vshfq_1_l, 64)

/* 2 source shuffles in quarter-vlen chunks */
GEN_VEC_VSHFQ(vshfq_b,  8)
GEN_VEC_VSHFQ(vshfq_h, 16)
GEN_VEC_VSHFQ(vshfq_w, 32)
GEN_VEC_VSHFQ(vshfq_l, 64)

/* 2 source shuffles of element pairs */
GEN_VEC_BHWL(GEN_VEC_VSHFLP, vshflp)

GEN_VEC_BHWL(GEN_VEC_VSHFLP_NOMASK, vshflp_nomask)

/* out-of-lane 2 source shuffles */
GEN_VEC_BHWL_LANE(GEN_VEC_SHF_2, vshf_2, false)

/* 2 source shuffles with "trim control" */
GEN_VEC_BHWL(GEN_VEC_SHF_2_TRIM, vshf_i_2)

GEN_VEC_PCK_PAIRS(GEN_VEC_VPCK1, pck,   u, u)
GEN_VEC_PCK_PAIRS(GEN_VEC_VPCK1, pcks,  i, i)
GEN_VEC_PCK_PAIRS(GEN_VEC_VPCK1, pcksu, u, i)

GEN_VEC_PCK_PAIRS(GEN_VEC_VPCK, pck,   u, u)
GEN_VEC_PCK_PAIRS(GEN_VEC_VPCK, pcks,  i, i)
GEN_VEC_PCK_PAIRS(GEN_VEC_VPCK, pcksu, u, i)

GEN_VEC_PCK_PAIRS(GEN_VEC_VPCKL, pck,   u, u)
GEN_VEC_PCK_PAIRS(GEN_VEC_VPCKL, pcks,  i, i)
GEN_VEC_PCK_PAIRS(GEN_VEC_VPCKL, pcksu, u, i)

GEN_VEC_VZIPL_1248(zipl,  0)
GEN_VEC_VZIPL_1248(ziplh, 1)

GEN_VEC_VUNPK_PAIRS(unpk,   u, 0)
GEN_VEC_VUNPK_PAIRS(unpks,  i, 0)
GEN_VEC_VUNPK_PAIRS(unpkh,  u, 1)
GEN_VEC_VUNPK_PAIRS(unpkhs, i, 1)

GEN_VEC_HELPER2_MASK(sad,  64, u64, SAD64)
GEN_VEC_HELPER3_MASK(sada, 64, u64, SADA64)

GEN_VEC_VSADMx(sadm16_8)
GEN_VEC_VSADMx(sadma16_8)

GEN_VEC_VSADTx(sadt16_8)
GEN_VEC_VSADTx(sadta16_8)

GEN_VEC_SZ_ALL(GEN_VEC_VFILL, i)
GEN_VEC_SZ_ALL(GEN_VEC_VFILLI, i)

GEN_VEC_SZ_1248(GEN_VEC_VSQC, u)

GEN_VEC_SZ_ALL(GEN_VEC_VMOVE, u)

GEN_VEC_SZ_1248(GEN_VEC_VCMPRS, u)

GEN_VEC_SZ_1248(GEN_VEC_VXPND, u)

GEN_VEC_NAME_1248(GEN_VEC_VZIP, zip, u)
GEN_VEC_NAME_1248(GEN_VEC_VZIPH, ziph, u)

GEN_VEC_NAME_1248(GEN_VEC_VEVN, evn, u)
GEN_VEC_NAME_1248(GEN_VEC_VODD, odd, u)

GEN_VEC_NAME_1248(GEN_VEC_VEVN1, evn1, u)
GEN_VEC_NAME_1248(GEN_VEC_VODD1, odd1, u)

GEN_VEC_NAME_1248(GEN_VEC_VEVNL, evnl, u)
GEN_VEC_NAME_1248(GEN_VEC_VODDL, oddl, u)

GEN_VEC_NAME_1248(GEN_VEC_VSHLEI, shlei, u)

GEN_VEC_HELPER2_MASK(addco,  8, u8,  ADDCO8)
GEN_VEC_HELPER2_MASK(addco, 16, u16, ADDCO16)
GEN_VEC_HELPER2_MASK(addco, 32, u32, ADDCO32)
GEN_VEC_HELPER2_MASK(addco, 64, u64, ADDCO64)

GEN_VEC_HELPER3_MASK(addco_x,  8, u8,  ADDCO_X8)
GEN_VEC_HELPER3_MASK(addco_x, 16, u16, ADDCO_X16)
GEN_VEC_HELPER3_MASK(addco_x, 32, u32, ADDCO_X32)
GEN_VEC_HELPER3_MASK(addco_x, 64, u64, ADDCO_X64)

GEN_VEC_HELPER3_MASK_1248(addc, u, ADDC)

GEN_VEC_HELPER2_MASK(subco,  8, u8,  SUBCO8)
GEN_VEC_HELPER2_MASK(subco, 16, u16, SUBCO16)
GEN_VEC_HELPER2_MASK(subco, 32, u32, SUBCO32)
GEN_VEC_HELPER2_MASK(subco, 64, u64, SUBCO64)

GEN_VEC_HELPER3_MASK(subco_x,  8, u8,  SUBCO_X8)
GEN_VEC_HELPER3_MASK(subco_x, 16, u16, SUBCO_X16)
GEN_VEC_HELPER3_MASK(subco_x, 32, u32, SUBCO_X32)
GEN_VEC_HELPER3_MASK(subco_x, 64, u64, SUBCO_X64)

GEN_VEC_HELPER3_MASK_1248(subc, u, SUBC)

GEN_VEC_HELPER3_MASK_1248(madd, u, MADD)
GEN_VEC_HELPER3_MASK_1248(msub, u, MSUB)
GEN_VEC_HELPER3_1248(nmadd, u, NMADD)

GEN_VEC_HELPER3_IMM_1248(maddi,  MADD)
GEN_VEC_HELPER3_IMM_1248(nmaddi, NMADD)

GEN_VEC_HELPER3(madds,  8, u8,  signed_sat_madd8)
GEN_VEC_HELPER3(madds, 16, u16, signed_sat_madd16)
GEN_VEC_HELPER3(madds, 32, u32, signed_sat_madd32)
GEN_VEC_HELPER3(madds, 64, u64, signed_sat_madd64)

GEN_VEC_HELPER3(maddu,  8, u8,  unsigned_sat_madd8)
GEN_VEC_HELPER3(maddu, 16, u16, unsigned_sat_madd16)
GEN_VEC_HELPER3(maddu, 32, u32, unsigned_sat_madd32)
GEN_VEC_HELPER3(maddu, 64, u64, unsigned_sat_madd64)

GEN_VEC_VCONFL(32, u32)
GEN_VEC_VCONFL(64, u64)

GEN_VEC_SZ_1248(GEN_VEC_VLUT, u)

GEN_VEC_HELPER2(mulhrsc,  8, i8,  MULHRSC8)
GEN_VEC_HELPER2(mulhrsc, 16, i16, MULHRSC16)

GEN_VEC_HELPER3(madd52l, 64, u64, MADD52L)
GEN_VEC_HELPER3(madd52h, 64, u64, MADD52H)

GEN_VEC_NAME_1248(GEN_VEC_VBGTHR, bgthr, i)

GEN_VEC_NAME_1248(GEN_VEC_VBSCTR, bsctr, i)

GEN_CPLX_INT_HELPER2(xiaddsub,  u8p, XADDSUB)
GEN_CPLX_INT_HELPER2(xiaddsub, u16p, XADDSUB)
GEN_CPLX_INT_HELPER2(xiaddsub, u32p, XADDSUB)
GEN_CPLX_INT_HELPER2(xiaddsub, u64p, XADDSUB)
GEN_CPLX_INT_HELPER2(xisubadd,  u8p, XSUBADD)
GEN_CPLX_INT_HELPER2(xisubadd, u16p, XSUBADD)
GEN_CPLX_INT_HELPER2(xisubadd, u32p, XSUBADD)
GEN_CPLX_INT_HELPER2(xisubadd, u64p, XSUBADD)

GEN_MAT_INT_HELPER(maddi8,    0, 0, 4, 8, 16, i32, MMADD_I8)
GEN_MAT_INT_HELPER(maddhi8,   0, 4, 8, 8, 16, i32, MMADD_I8)
GEN_MAT_INT_HELPER(maddsi8,   0, 0, 4, 8, 16, i32, MMADDS_I8)
GEN_MAT_INT_HELPER(maddhsi8,  0, 4, 8, 8, 16, i32, MMADDS_I8)
GEN_MAT_INT_HELPER(maddsui8,  0, 0, 4, 8, 16, i32, MMADDSU_I8)
GEN_MAT_INT_HELPER(maddhsui8, 0, 4, 8, 8, 16, i32, MMADDSU_I8)
GEN_MAT_INT_HELPER(maddusi8,  0, 0, 4, 8, 16, i32, MMADDUS_I8)
GEN_MAT_INT_HELPER(maddhusi8, 0, 4, 8, 8, 16, i32, MMADDUS_I8)

GEN_VEC_HELPER2_IMM(class, 16, u16, fclass_bf)
GEN_VEC_HELPER2_IMM(class, 32, u32, fclass_f)
GEN_VEC_HELPER2_IMM(class, 64, u64, fclass_d)

GEN_VEC_HELPER2_IMM(class2h, 16, u16, fclass_bf_h)
GEN_VEC_HELPER2_IMM(class2w, 32, u32, fclass_f_w)
GEN_VEC_HELPER2_IMM(class2l, 64, u64, fclass_d_l)

GEN_VEC_CLASS_PRED(class_p, 16, u16, fclass_bf_h)
GEN_VEC_CLASS_PRED(class_p, 32, u32, fclass_f_w)
GEN_VEC_CLASS_PRED(class_p, 64, u64, fclass_d_l)

GEN_VEC_HELPER3_IMM_LANE(shrel, 8,  u8,  SHREL128_3OP)
GEN_VEC_HELPER3_IMM_LANE(shrel, 16, u16, SHREL128_3OP)
GEN_VEC_HELPER3_IMM_LANE(shrel, 32, u32, SHREL128_3OP)
GEN_VEC_HELPER3_IMM_LANE(shrel, 64, u64, SHREL128_3OP)

GEN_VXTR(8)
GEN_VXTR(16)
GEN_VXTR(32)
GEN_VXTR(64)

GEN_VXTRC(8)
GEN_VXTRC(16)
GEN_VXTRC(32)
GEN_VXTRC(64)

GEN_VXTRC_GPR(8)
GEN_VXTRC_GPR(16)
GEN_VXTRC_GPR(32)
GEN_VXTRC_GPR(64)

/* ---- self-clean: undef everything defined above, then the shared bracket ---- */
#undef GEN_VEC_CLASS_PRED
#undef GEN_VEC_HELPER1
#undef GEN_VEC_HELPER1_REVERS
#undef GEN_VEC_HELPER2_AVG
#undef GEN_VEC_PAIR_HELPER
#undef GEN_VEC_PAIR_HELPER_WIDEN
#undef GEN_VEC_HELPER2_REG
#undef GEN_VEC_HELPER2_IMM_MASK
#undef GEN_VEC_HELPER3_IMM
#undef GEN_VEC_HELPER3_IMM_LANE
#undef GEN_VEC_HELPER3_IMM_LANE_STAGE
#undef GEN_VEC_HELPER3_MASK
#undef GEN_shle
#undef GEN_shre
#undef GEN_role
#undef GEN_rore
#undef GEN_VEC_HELPER1_IM_VECTOR
#undef GEN_VEC_HELPER1_VECTOR
#undef GEN_VEC_SHF
#undef GEN_VEC_SHF_TRIM
#undef GEN_VEC_SHF_2
#undef GEN_VEC_SHF_2_TRIM
#undef GEN_VEC_SHFL_IMM
#undef GEN_VEC_SHFL_2_IMM
#undef GEN_VEC_VSHFQ_1
#undef GEN_VEC_VSHFQ_1_STAGE
#undef GEN_VEC_VSHFQ
#undef GEN_VEC_VSHFQ_STAGE
#undef GEN_VEC_VSHFLP
#undef GEN_VEC_VSHFLP_STAGE
#undef GEN_VEC_VSHFLP_NOMASK
#undef GEN_VEC_VPCK_pck
#undef GEN_VEC_VPCK_pcks
#undef GEN_VEC_VPCK_pcksu
#undef PREDICATE_IS_ENABLED
#undef GEN_VEC_VPCK1
#undef GEN_VEC_VPCK
#undef GEN_VEC_VPCKL
#undef GEN_VEC_VZIPL
#undef GEN_VEC_VZIPL_STAGE
#undef GEN_VEC_VUNPK
#undef GEN_VEC_VCONFL
#undef GEN_VEC_VLUT
#undef GEN_VEC_VLUT_STAGE
#undef GEN_VEC_VFILL
#undef GEN_VEC_VFILLI
#undef GEN_VEC_VSQC
#undef SAD_ABS
#undef VSADMx_DST_sadm16_8
#undef VSADMx_TMP_sadm16_8
#undef VSADMx_DST_sadma16_8
#undef VSADMx_TMP_sadma16_8
#undef GEN_VEC_VSADMx
#undef VSADTx_sadt16_8
#undef VSADTx_sadta16_8
#undef GEN_VEC_VSADTx
#undef GEN_VEC_VMOVE
#undef GEN_VEC_VMOVE_STAGE
#undef GEN_VEC_VXPND
#undef GEN_VEC_VCMPRS
#undef GEN_VEC_VBGTHR
#undef GEN_VEC_VBGTHR_ELEM
#undef GEN_VEC_VBSCTR_ELEM
#undef GEN_VEC_VBITPERM
#undef GEN_VEC_VBSCTR
#undef GEN_VEC_VZIP
#undef GEN_VEC_VZIPH
#undef GEN_VEC_VEVN
#undef GEN_VEC_VEVN1
#undef GEN_VEC_VEVNL
#undef GEN_VEC_VODD
#undef GEN_VEC_VODD1
#undef GEN_VEC_VODDL
#undef GEN_VEC_COMMIT_P0
#undef GEN_VEC_COMMIT_ZERO
#undef GEN_VEC_COMMIT_MERGE
#undef GEN_VEC_VEVN_STAGE
#undef GEN_VEC_VEVNODD
#undef GEN_VEC_VEVNODD1
#undef GEN_VEC_VEVNODDL_STAGE
#undef GEN_VEC_VEVNODDL
#undef GEN_VEC_VSHLEI
#undef GEN_VEC_VSHLEI_IMM_STAGE
#undef GEN_VEC_VSHLEI_IRF_STAGE
#undef GEN_CPLX_INT_HELPER2
#undef GEN_CPLX_INT_HELPER2_STAGE
#undef GEN_MAT_INT_HELPER
#undef GEN_VEC_HELPER2_AVG_1248
#undef GEN_VEC_PAIR_HELPER_1248
#undef GEN_VEC_HELPER3_MASK_1248
#undef GEN_VEC_PAIR_HELPER_WIDEN_ALL
#undef GEN_VEC_HELPER2_IMM_1248
#undef GEN_VEC_HELPER2_IMM_MASK_1248
#undef GEN_VEC_HELPER2_REG_1248
#undef GEN_VEC_HELPER3_IMM_1248
#undef GEN_VEC_SZ_1248
#undef GEN_VEC_SZ_ALL
#undef GEN_VEC_NAME_1248
#undef GEN_VEC_BHWL
#undef GEN_VEC_BHWL_LANE
#undef GEN_VEC_PCK_PAIRS
#undef GEN_VEC_VUNPK_PAIRS
#undef GEN_VEC_VZIPL_1248
/*
 * These eight were undone by vrf-common-undef.h.inc back when they lived in
 * vrf-common.h.inc.  They moved into this file with the per-mode split; their
 * #undefs belong here too, or the decl-mode expansion pulled in via helper.h
 * collides with the body-mode one when the .c re-includes this table.
 */
#undef GEN_VEC_HELPER1_MASK
#undef GEN_VEC_HELPER1_MASK_1248
#undef GEN_VEC_HELPER2_MASK
#undef GEN_VEC_HELPER2_MASK_1248
#undef GEN_VEC_NOPRED_MULH
#undef GEN_VEC_NOPRED_MULX
#undef GEN_VEC_NOPRED_MULX128
#undef GEN_VEC_NOPRED_PRODN
#undef GEN_VEC_NOPRED_PADDN
#undef GEN_VEC_NOPRED_SPRODN
#undef GEN_VEC_NOPRED_SPADDN
#undef GEN_VEC_NOPRED_SPROD64
#undef GEN_VEC_NOPRED_SPADD64_2
#undef GEN_VEC_NOPRED_SPADD64_4
#ifdef VRF_EXT
#undef VRF_EXT
#endif
#undef GEN_VEC_HELPER3_1248
#undef GEN_VEC_HELPER2
#undef GEN_VEC_HELPER2_IMM
#undef GEN_VEC_HELPER3

/* The extract family, moved here from vrf-horiz.h.inc. */
#undef VXTR_LANES
#undef GEN_VXTR
#undef GEN_VXTRC
#undef GEN_VXTRC_GPR
