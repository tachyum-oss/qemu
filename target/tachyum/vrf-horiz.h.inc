/*
 * Tachyum horizontal (reduction) vector helpers -- X-macro table.
 *
 * Included twice, in two modes:
 *   - bare (from helper.h)                  -> DEF_HELPER_* declarations
 *   - with GEN_VEC_HELPER_DEFINES defined   -> function bodies
 *
 * Deliberately has no include guard: it is re-includable, and it #undefs
 * every macro it defines at the end, so no consumer needs an #undef wall.
 */

#ifdef GEN_VEC_HELPER_DEFINES
/* ---- body-mode macros: expand to C function bodies ---- */

/*
 * Number of sz-bit lanes at the *runtime* vector width.
 *
 * A reduction must fold exactly the lanes that exist at the current UVCR.VL.
 * VRF_SZ##sz is the compile-time VLEN_BITS maximum, so bounding a fold by it
 * mixes the storage above env->vec_size into the result: whatever a wider
 * predecessor left there, or the zeros a narrow masked load wrote.  Either way
 * the answer is wrong at VL < 3 -- e.g. hmaxs over all-negative data returns 0
 * once the zeroed tail is folded in.  See issue #408.
 *
 * Bounding the loop also subsumes clamp_pred_to_vec_size(): the predicate bit
 * for lane i sits at bit i * (sz / 8), so i < HZ_LANES keeps every bit tested
 * below env->vec_size and the stale high bits of a mask built at a wider VL
 * are never reached.
 *
 * The result is always even and a power of two (vec_size is 32, 64 or 128
 * bytes; sz is 8..64), which the recursive FP reductions below rely on.
 */
#define HZ_LANES(env, sz) VEC_LANES(env, sz)

///////////////////// HORIZONTAL /////////////////////

// XXX - Create some sort of helper macro to reduce the duplication in
//       these next 4 helpers?

// XXX - See if there is a better way to handle the elen/sz issue

#define GEN_VEC_HORIZONTAL(name, sz, field, field1, fn, ival)       \
    void HELPER(name##sz)(CPUTACHYUMState *env, const uint32_t dst, \
                          const uint32_t src1, const uint32_t pred) \
    {                                                               \
        uint64_t elen __attribute__ ((unused)) = sz;                \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                 \
                                                                    \
        if (pred == PRED_p0) {                                      \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)        \
                tmp = fn(tmp, env->vfpr[src1].field1[i]);           \
        } else {                                                    \
            const PRED_T mask = env->predr[pred & PRED_mask];       \
                                                                    \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)        \
                if (is_elem_selected(pred, mask, i, sz))            \
                    tmp = fn(tmp, env->vfpr[src1].field1[i]);       \
        }                                                           \
        memset(&env->vfpr[dst], 0, SLEN);                           \
        env->vfpr[dst].field[0] = tmp;                              \
    }

#define GEN_VEC_HORIZONTAL_WITH_ACC(name, name_a, sz, field, field1, fn, ival) \
    void HELPER(name##sz)(CPUTACHYUMState *env, const uint32_t dst, \
                          const uint32_t src1, const uint32_t pred) \
    {                                                               \
        uint64_t elen __attribute__ ((unused)) = sz;                \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                 \
                                                                    \
        if (pred == PRED_p0) {                                      \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)        \
                tmp = fn(tmp, env->vfpr[src1].field1[i]);           \
        } else {                                                    \
            const PRED_T mask = env->predr[pred & PRED_mask];       \
                                                                    \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)        \
                if (is_elem_selected(pred, mask, i, sz))            \
                    tmp = fn(tmp, env->vfpr[src1].field1[i]);       \
        }                                                           \
        memset(&env->vfpr[dst], 0, SLEN);                           \
        env->vfpr[dst].field[0] = tmp;                              \
    }                                                               \
                                                                    \
    void HELPER(name_a##sz)(CPUTACHYUMState *env, const uint32_t dst,       \
                            const uint32_t src1, const uint32_t pred)       \
    {                                                                       \
        uint64_t elen __attribute__ ((unused)) = sz;                        \
        typeof(env->vfpr[dst].field[0]) tmp = env->vfpr[dst].field[0];      \
                                                                            \
        if (pred == PRED_p0) {                                              \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                \
                tmp = fn(tmp, (typeof(tmp)) env->vfpr[src1].field1[i]);     \
        } else {                                                            \
            const PRED_T mask = env->predr[pred & PRED_mask];               \
                                                                            \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                \
                if (is_elem_selected(pred, mask, i, sz))                    \
                    tmp = fn(tmp, (typeof(tmp)) env->vfpr[src1].field1[i]); \
        }                                                                   \
        memset(&env->vfpr[dst], 0, SLEN);                                   \
        env->vfpr[dst].field[0] = tmp;                                      \
    }

// XXX - Note that the type of tmp in the accumulating case is based on a VFR field

#define GEN_VEC_R_HORIZONTAL(name, sz, field, field1, fn, ival)     \
    void HELPER(name##sz)(CPUTACHYUMState *env, const uint32_t dst, \
                          const uint32_t src1, const uint32_t pred) \
    {                                                               \
        uint64_t elen __attribute__ ((unused)) = sz;                \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                 \
                                                                    \
        if (pred == PRED_p0) {                                      \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)        \
                tmp = fn(tmp, env->vfpr[src1].field1[i]);           \
        } else {                                                    \
            const PRED_T mask = env->predr[pred & PRED_mask];       \
                                                                    \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)        \
                if (is_elem_selected(pred, mask, i, sz))            \
                    tmp = fn(tmp, env->vfpr[src1].field1[i]);       \
        }                                                           \
        env->gpr[dst] = (u##sz)tmp;                                 \
    }

#define GEN_VEC_HORIZONTAL_PAIR(name, name_a, sz, field, field1, fn, ival) \
    void HELPER(name##sz)(CPUTACHYUMState *env, const uint32_t dst, \
                          const uint32_t src, const uint32_t pred)  \
    {                                                               \
        uint64_t elen __attribute__ ((unused)) = sz;                \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                 \
                                                                    \
        if (pred == PRED_p0) {                                      \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i+=2)       \
                tmp = fn((typeof(tmp)) env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp); \
        } else {                                                    \
            const PRED_T mask = env->predr[pred & PRED_mask];       \
                                                                    \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i+=2)       \
                if (is_elem_selected(pred, mask, i, sz) && is_elem_selected(pred, mask, i+1, sz)) \
                    tmp = fn((typeof(tmp)) env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp); \
        }                                                           \
        memset(&env->vfpr[dst], 0, SLEN);                           \
        env->vfpr[dst].field[0] = tmp;                              \
    }                                                               \
                                                                    \
    void HELPER(name_a##sz)(CPUTACHYUMState *env, const uint32_t dst, \
                            const uint32_t src, const uint32_t pred)  \
    {                                                               \
        uint64_t elen __attribute__ ((unused)) = sz;                \
        typeof(env->vfpr[dst].field[0]) tmp = env->vfpr[dst].field[0]; \
                                                                    \
        if (pred == PRED_p0) {                                      \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i+=2)       \
                tmp = fn((typeof(tmp)) env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp); \
        } else {                                                    \
            const PRED_T mask = env->predr[pred & PRED_mask];       \
                                                                    \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i+=2)       \
                if (is_elem_selected(pred, mask, i, sz) && is_elem_selected(pred, mask, i+1, sz)) \
                    tmp = fn((typeof(tmp)) env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp); \
        }                                                           \
        memset(&env->vfpr[dst], 0, SLEN);                           \
        env->vfpr[dst].field[0] = tmp;                              \
    }

#define GEN_VEC_R_HORIZONTAL_PAIR(name, name_a, sz, field, field1, fn, ival) \
    void HELPER(name##sz)(CPUTACHYUMState *env, const uint32_t dst, \
                          const uint32_t src, const uint32_t pred)  \
    {                                                               \
        uint64_t elen __attribute__ ((unused)) = sz;                \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                 \
                                                                    \
        if (pred == PRED_p0) {                                      \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i+=2)       \
                tmp = fn((typeof(tmp)) env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp); \
        } else {                                                    \
            const PRED_T mask = env->predr[pred & PRED_mask];       \
                                                                    \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i+=2)       \
                if (is_elem_selected(pred, mask, i, sz) && is_elem_selected(pred, mask, i+1, sz)) \
                    tmp = fn((typeof(tmp)) env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp); \
        }                                                           \
        env->gpr[dst] = (u##sz)tmp;                                 \
    }                                                               \
                                                                    \
    void HELPER(name_a##sz)(CPUTACHYUMState *env, const uint32_t dst, \
                            const uint32_t src1, const uint32_t pred) \
    {                                                               \
        uint64_t elen __attribute__ ((unused)) = sz;                \
        typeof(env->vfpr[dst].field[0]) tmp = env->gpr[dst];        \
                                                                    \
        if (pred == PRED_p0) {                                      \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i+=2)       \
                tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i], env->vfpr[src1].field1[i+1], tmp); \
        } else {                                                    \
            const PRED_T mask = env->predr[pred & PRED_mask];       \
                                                                    \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i+=2)       \
                if (is_elem_selected(pred, mask, i, sz) && is_elem_selected(pred, mask, i+1, sz)) \
                    tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i], env->vfpr[src1].field1[i+1], tmp); \
        }                                                           \
        env->gpr[dst] = (u##sz)tmp;                                 \
    }

#define GEN_VEC_HORIZONTAL_2OP(name, name_a, sz, field, field1, fn, ival) \
    void HELPER(name##sz)(CPUTACHYUMState *env, const uint32_t dst,    \
                          const uint32_t src1, const uint32_t src2,    \
                          const uint32_t pred)                         \
    {                                                                  \
        uint64_t elen __attribute__ ((unused)) = sz;                   \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                    \
                                                                       \
        if (pred == PRED_p0) {                                         \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)           \
                tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i],      \
                         env->vfpr[src2].field1[i], tmp);              \
        } else {                                                       \
            const PRED_T mask = env->predr[pred & PRED_mask];          \
                                                                       \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)           \
                if (is_elem_selected(pred, mask, i, sz))               \
                    tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i],  \
                             env->vfpr[src2].field1[i], tmp);          \
        }                                                              \
        memset(&env->vfpr[dst], 0, SLEN);                              \
        env->vfpr[dst].field[0] = tmp;                                 \
    }                                                                  \
                                                                       \
    void HELPER(name_a##sz)(CPUTACHYUMState *env, const uint32_t dst,  \
                            const uint32_t src1, const uint32_t src2,  \
                            const uint32_t pred)                       \
    {                                                                  \
        uint64_t elen __attribute__ ((unused)) = sz;                   \
        typeof(env->vfpr[dst].field[0]) tmp = env->vfpr[dst].field[0]; \
                                                                       \
        if (pred == PRED_p0) {                                         \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)           \
                tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i],      \
                         env->vfpr[src2].field1[i], tmp);              \
        } else {                                                       \
            const PRED_T mask = env->predr[pred & PRED_mask];          \
                                                                       \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)           \
                if (is_elem_selected(pred, mask, i, sz))               \
                    tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i],  \
                             env->vfpr[src2].field1[i], tmp);          \
        }                                                              \
        memset(&env->vfpr[dst], 0, SLEN);                              \
        env->vfpr[dst].field[0] = tmp;                                 \
    }

#define GEN_VEC_R_HORIZONTAL_2OP(name, name_a, sz, field, field1, fn, ival) \
    void HELPER(name##sz)(CPUTACHYUMState *env, const uint32_t dst,    \
                          const uint32_t src1, const uint32_t src2,    \
                          const uint32_t pred)                         \
    {                                                                  \
        uint64_t elen __attribute__ ((unused)) = sz;                   \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                    \
                                                                       \
        if (pred == PRED_p0) {                                         \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)           \
                tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i],      \
                         env->vfpr[src2].field1[i], tmp);              \
        } else {                                                       \
            const PRED_T mask = env->predr[pred & PRED_mask];          \
                                                                       \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)           \
                if (is_elem_selected(pred, mask, i, sz))               \
                    tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i],  \
                             env->vfpr[src2].field1[i], tmp);          \
        }                                                              \
        env->gpr[dst] = (u##sz)tmp;                                    \
    }                                                                  \
                                                                       \
    void HELPER(name_a##sz)(CPUTACHYUMState *env, const uint32_t dst,  \
                            const uint32_t src1, const uint32_t src2,  \
                            const uint32_t pred)                       \
    {                                                                  \
        uint64_t elen __attribute__ ((unused)) = sz;                   \
        typeof(env->vfpr[dst].field[0]) tmp = env->gpr[dst];           \
                                                                       \
        if (pred == PRED_p0) {                                         \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)           \
                tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i],      \
                         env->vfpr[src2].field1[i], tmp);              \
        } else {                                                       \
            const PRED_T mask = env->predr[pred & PRED_mask];          \
                                                                       \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)           \
                if (is_elem_selected(pred, mask, i, sz))               \
                    tmp = fn((typeof(tmp)) env->vfpr[src1].field1[i],  \
                             env->vfpr[src2].field1[i], tmp);          \
        }                                                              \
        env->gpr[dst] = (u##sz)tmp;                                    \
    }

#define GEN_VEC_FP_HORIZONTAL(name, sz, field, field1, fn, dval)               \
    static field                                                               \
    reduce_##name##f##sz(CPUTACHYUMState *env,                                 \
                         const uint32_t src1, const uint32_t pred,             \
                         const uint32_t i, const uint32_t n)                   \
    {                                                                          \
        field v1, v2;                                                          \
                                                                               \
        if (n > 2) {                                                           \
            v1 = reduce_##name##f##sz(env, src1, pred, i,     n/2);            \
            v2 = reduce_##name##f##sz(env, src1, pred, i+n/2, n/2);            \
        } else {                                                               \
            const PRED_T mask = env->predr[pred & PRED_mask];                  \
                                                                               \
            v1 = is_elem_selected(pred, mask, i, sz)                           \
                     ? env->vfpr[src1].field1[i]                               \
                     : dval;                                                   \
            v2 = is_elem_selected(pred, mask, i+1, sz)                         \
                     ? env->vfpr[src1].field1[i+1]                             \
                     : dval;                                                   \
        }                                                                      \
        return fn(v1, v2, &env->fp_status);                                    \
    }                                                                          \
                                                                               \
    void HELPER(name##f##sz)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t src1, const uint32_t pred)         \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp =                                  \
            reduce_##name##f##sz(env, src1, pred, 0, HZ_LANES(env, sz));       \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }

#define GEN_VEC_FP_HORIZONTAL_WITH_ACC(name, name_a, sz, field, field1, fn, dval) \
    static field                                                               \
    reduce_##name##f##sz(CPUTACHYUMState *env,                                 \
                         const uint32_t src1, const uint32_t pred,             \
                         const uint32_t i, const uint32_t n)                   \
    {                                                                          \
        field v1, v2;                                                          \
                                                                               \
        if (n > 2) {                                                           \
            v1 = reduce_##name##f##sz(env, src1, pred, i,     n/2);            \
            v2 = reduce_##name##f##sz(env, src1, pred, i+n/2, n/2);            \
        } else {                                                               \
            const PRED_T mask = env->predr[pred & PRED_mask];                  \
                                                                               \
            v1 = is_elem_selected(pred, mask, i, sz)                           \
                     ? env->vfpr[src1].field1[i]                               \
                     : dval;                                                   \
            v2 = is_elem_selected(pred, mask, i+1, sz)                         \
                     ? env->vfpr[src1].field1[i+1]                             \
                     : dval;                                                   \
        }                                                                      \
        return fn(v1, v2, &env->fp_status);                                    \
    }                                                                          \
                                                                               \
    void HELPER(name##f##sz)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t src1, const uint32_t pred)         \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp =                                  \
            reduce_##name##f##sz(env, src1, pred, 0, HZ_LANES(env, sz));       \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }                                                                          \
                                                                               \
    void HELPER(name_a##f##sz)(CPUTACHYUMState *env, const uint32_t dst,       \
                               const uint32_t src1, const uint32_t pred)       \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp =                                  \
            reduce_##name##f##sz(env, src1, pred, 0, HZ_LANES(env, sz));       \
        tmp = fn(env->vfpr[dst].field[0], tmp, &env->fp_status);               \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }

#define GEN_VEC_FP_HORIZONTAL_SO(name, name_a, sz, field, field1, fn, dval)    \
    void HELPER(name##f##sz)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t src1, const uint32_t pred)         \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp = dval;                            \
                                                                               \
        if (pred == PRED_p0) {                                                 \
            tmp = env->vfpr[src1].field1[0];                                   \
            for (unsigned i = 1; i < HZ_LANES(env, sz); i++)                   \
                tmp = fn(tmp, env->vfpr[src1].field1[i], &env->fp_status);     \
        } else {                                                               \
            const PRED_T mask = env->predr[pred & PRED_mask];                  \
            bool tmp_set = false;                                              \
                                                                               \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                   \
                if (is_elem_selected(pred, mask, i, sz)) {                     \
                    if (tmp_set)                                               \
                        tmp = fn(tmp, env->vfpr[src1].field1[i], &env->fp_status); \
                    else {                                                     \
                        tmp = env->vfpr[src1].field1[i];                       \
                        tmp_set = true;                                        \
                    }                                                          \
                }                                                              \
        }                                                                      \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }                                                                          \
                                                                               \
    void HELPER(name_a##f##sz)(CPUTACHYUMState *env, const uint32_t dst,       \
                               const uint32_t src1, const uint32_t pred)       \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp = env->vfpr[dst].field1[0];        \
                                                                               \
        if (pred == PRED_p0) {                                                 \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                   \
                tmp = fn(tmp, env->vfpr[src1].field1[i], &env->fp_status);     \
        } else {                                                               \
            const PRED_T mask = env->predr[pred & PRED_mask];                  \
                                                                               \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                   \
                if (is_elem_selected(pred, mask, i, sz))                       \
                    tmp = fn(tmp, env->vfpr[src1].field1[i], &env->fp_status); \
        }                                                                      \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }

#define GEN_VEC_FP_HORIZONTAL_X(name, sz, field, field1, fn, ival)             \
    void HELPER(name##f##sz)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t src1, const uint32_t pred)         \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp0 = ival, tmp1 = ival;              \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (unsigned i = 0; i < HZ_LANES(env, sz); i += 2) {                  \
            if (is_elem_selected(pred, mask, i, sz))                           \
                tmp0 = fn(tmp0, env->vfpr[src1].field1[i], &env->fp_status);   \
            if (is_elem_selected(pred, mask, i+1, sz))                         \
                tmp1 = fn(tmp1, env->vfpr[src1].field1[i+1], &env->fp_status); \
        }                                                                      \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp0;                                        \
        env->vfpr[dst].field[1] = tmp1;                                        \
    }

#define GEN_VEC_FP_HORIZONTAL_ACC_X(name, sz, field, field1, fn)               \
    void HELPER(name##f##sz)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t src1, const uint32_t pred)         \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp0 = env->vfpr[dst].field[0],        \
                                        tmp1 = env->vfpr[dst].field[1];        \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
                                                                               \
        for (unsigned i = 0; i < HZ_LANES(env, sz); i += 2) {                  \
            if (is_elem_selected(pred, mask, i, sz))                           \
                tmp0 = fn(tmp0, env->vfpr[src1].field1[i], &env->fp_status);   \
            if (is_elem_selected(pred, mask, i+1, sz))                         \
                tmp1 = fn(tmp1, env->vfpr[src1].field1[i+1], &env->fp_status); \
        }                                                                      \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp0;                                        \
        env->vfpr[dst].field[1] = tmp1;                                        \
    }

#define GEN_VEC_FP_HORIZONTAL_PAIR(name, name_a, sz, field, field1, fn, ival)  \
    void HELPER(name##f##sz)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t src, const uint32_t pred)          \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                            \
                                                                               \
        if (pred == PRED_p0) {                                                 \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i += 2)                \
                tmp = fn(env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp, 0, &env->fp_status); \
        } else {                                                               \
            const PRED_T mask = env->predr[pred & PRED_mask];                  \
                                                                               \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i += 2)                \
                if (is_elem_selected(pred, mask, i, sz))                       \
                    tmp = fn(env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp, 0, &env->fp_status); \
        }                                                                      \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }                                                                          \
                                                                               \
    void HELPER(name_a##f##sz)(CPUTACHYUMState *env, const uint32_t dst,       \
                               const uint32_t src, const uint32_t pred)        \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp = env->vfpr[dst].field[0];         \
                                                                               \
        if (pred == PRED_p0) {                                                 \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i += 2)                \
                tmp = fn(env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp, 0, &env->fp_status); \
        } else {                                                               \
            const PRED_T mask = env->predr[pred & PRED_mask];                  \
                                                                               \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i += 2)                \
                if (is_elem_selected(pred, mask, i, sz))                       \
                    tmp = fn(env->vfpr[src].field1[i], env->vfpr[src].field1[i+1], tmp, 0, &env->fp_status); \
        }                                                                      \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }

#define GEN_VEC_FP_HORIZONTAL_2OP(name, name_a, sz, field, field1, fn, ival)   \
    void HELPER(name##f##sz)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t src1, const uint32_t src2,         \
                             const uint32_t pred)                              \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp = ival;                            \
                                                                               \
        if (pred == PRED_p0) {                                                 \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                   \
                tmp = fn(env->vfpr[src1].field1[i], env->vfpr[src2].field1[i], tmp, 0, &env->fp_status); \
        } else {                                                               \
            const PRED_T mask = env->predr[pred & PRED_mask];                  \
                                                                               \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                   \
                if (is_elem_selected(pred, mask, i, sz))                       \
                    tmp = fn(env->vfpr[src1].field1[i], env->vfpr[src2].field1[i], tmp, 0, &env->fp_status); \
        }                                                                      \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }                                                                          \
                                                                               \
    void HELPER(name_a##f##sz)(CPUTACHYUMState *env, const uint32_t dst,       \
                               const uint32_t src1, const uint32_t src2,       \
                               const uint32_t pred)                            \
    {                                                                          \
        typeof(env->vfpr[dst].field[0]) tmp = env->vfpr[dst].field[0];         \
                                                                               \
        if (pred == PRED_p0) {                                                 \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                   \
                tmp = fn(env->vfpr[src1].field1[i], env->vfpr[src2].field1[i], tmp, 0, &env->fp_status); \
        } else {                                                               \
            const PRED_T mask = env->predr[pred & PRED_mask];                  \
                                                                               \
            for (unsigned i = 0; i < HZ_LANES(env, sz); i++)                   \
                if (is_elem_selected(pred, mask, i, sz))                       \
                    tmp = fn(env->vfpr[src1].field1[i], env->vfpr[src2].field1[i], tmp, 0, &env->fp_status); \
        }                                                                      \
        memset(&env->vfpr[dst], 0, SLEN);                                      \
        env->vfpr[dst].field[0] = tmp;                                         \
    }

#else
/* ---- decl-mode macros: expand to DEF_HELPER_* ---- */
#define GEN_VEC_HORIZONTAL(name, sz, field, field1, fn, ival)           \
    DEF_HELPER_4(name##sz, void, env, i32, i32, i32)
#define GEN_VEC_HORIZONTAL_WITH_ACC(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_4(name##sz, void, env, i32, i32, i32)                    \
    DEF_HELPER_4(name_a##sz, void, env, i32, i32, i32)
#define GEN_VEC_R_HORIZONTAL(name, sz, field, field1, fn, ival)         \
    DEF_HELPER_4(name##sz, void, env, i32, i32, i32)
#define GEN_VEC_HORIZONTAL_PAIR(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_4(name##sz, void, env, i32, i32, i32)                    \
    DEF_HELPER_4(name_a##sz, void, env, i32, i32, i32)
#define GEN_VEC_R_HORIZONTAL_PAIR(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_4(name##sz, void, env, i32, i32, i32)                    \
    DEF_HELPER_4(name_a##sz, void, env, i32, i32, i32)
#define GEN_VEC_HORIZONTAL_2OP(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_5(name##sz, void, env, i32, i32, i32, i32)               \
    DEF_HELPER_5(name_a##sz, void, env, i32, i32, i32, i32)
#define GEN_VEC_R_HORIZONTAL_2OP(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_5(name##sz, void, env, i32, i32, i32, i32)               \
    DEF_HELPER_5(name_a##sz, void, env, i32, i32, i32, i32)
#define GEN_VEC_FP_HORIZONTAL(name, sz, field, field1, fn, ival)        \
    DEF_HELPER_4(name##f##sz, void, env, i32, i32, i32)
#define GEN_VEC_FP_HORIZONTAL_WITH_ACC(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_4(name##f##sz, void, env, i32, i32, i32)                 \
    DEF_HELPER_4(name_a##f##sz, void, env, i32, i32, i32)
#define GEN_VEC_FP_HORIZONTAL_SO(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_4(name##f##sz, void, env, i32, i32, i32)                 \
    DEF_HELPER_4(name_a##f##sz, void, env, i32, i32, i32)
#define GEN_VEC_FP_HORIZONTAL_X(name, sz, field, field1, fn, ival)      \
    DEF_HELPER_4(name##f##sz, void, env, i32, i32, i32)
#define GEN_VEC_FP_HORIZONTAL_ACC_X(name, sz, field, field1, fn)        \
    DEF_HELPER_4(name##f##sz, void, env, i32, i32, i32)
#define GEN_VEC_FP_HORIZONTAL_PAIR(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_4(name##f##sz, void, env, i32, i32, i32)                 \
    DEF_HELPER_4(name_a##f##sz, void, env, i32, i32, i32)
#define GEN_VEC_FP_HORIZONTAL_2OP(name, name_a, sz, field, field1, fn, ival) \
    DEF_HELPER_5(name##f##sz, void, env, i32, i32, i32, i32)            \
    DEF_HELPER_5(name_a##f##sz, void, env, i32, i32, i32, i32)

#endif

/* ---- invocation table ---- */
///////////////////// HORIZONTAL /////////////////////
#define GEN_VEC_HORIZONTAL_1248(name, signed, fn, ival)            \
    GEN_VEC_HORIZONTAL(name, 8,  signed##8,  signed##8,  fn, ival) \
    GEN_VEC_HORIZONTAL(name, 16, signed##16, signed##16, fn, ival) \
    GEN_VEC_HORIZONTAL(name, 32, signed##32, signed##32, fn, ival) \
    GEN_VEC_HORIZONTAL(name, 64, signed##64, signed##64, fn, ival)

GEN_VEC_HORIZONTAL_1248(hadd, u, ADD, 0)
GEN_VEC_HORIZONTAL_1248(hmul, u, MUL, 1)
GEN_VEC_HORIZONTAL_1248(hand, u, AND, ~0)
GEN_VEC_HORIZONTAL_1248(hor, u, OR, 0)
GEN_VEC_HORIZONTAL_1248(hxor, u, XOR, 0)
GEN_VEC_HORIZONTAL_1248(hmin, u, MIN, ~0)
GEN_VEC_HORIZONTAL_1248(hmax, u, MAX, 0)
GEN_VEC_HORIZONTAL_1248(hmins, i, MIN, ((1L << (elen - 1)) - 1))
GEN_VEC_HORIZONTAL_1248(hmaxs, i, MAX, (1L << (elen - 1)))

#define GEN_VEC_R_HORIZONTAL_1248(name, signed, fn, ival)            \
    GEN_VEC_R_HORIZONTAL(name, 8,  signed##8,  signed##8,  fn, ival) \
    GEN_VEC_R_HORIZONTAL(name, 16, signed##16, signed##16, fn, ival) \
    GEN_VEC_R_HORIZONTAL(name, 32, signed##32, signed##32, fn, ival) \
    GEN_VEC_R_HORIZONTAL(name, 64, signed##64, signed##64, fn, ival)

GEN_VEC_R_HORIZONTAL_1248(hadd_r, u, ADD, 0)
GEN_VEC_R_HORIZONTAL_1248(hmul_r, u, MUL, 1)
GEN_VEC_R_HORIZONTAL_1248(hand_r, u, AND, ~0)
GEN_VEC_R_HORIZONTAL_1248(hor_r, u, OR, 0)
GEN_VEC_R_HORIZONTAL_1248(hxor_r, u, XOR, 0)
GEN_VEC_R_HORIZONTAL_1248(hmin_r, u, MIN, ~0)
GEN_VEC_R_HORIZONTAL_1248(hmax_r, u, MAX, 0)
GEN_VEC_R_HORIZONTAL_1248(hmins_r, i, MIN, ((1L << (elen - 1)) - 1))
GEN_VEC_R_HORIZONTAL_1248(hmaxs_r, i, MAX, (1L << (elen - 1)))

GEN_VEC_HORIZONTAL_WITH_ACC(hadd_h_b, hadda_h_b,  8, u16,  u8, ADD, 0)
GEN_VEC_HORIZONTAL_WITH_ACC(hadd_w_h, hadda_w_h, 16, u32, u16, ADD, 0)
GEN_VEC_HORIZONTAL_WITH_ACC(hadd_l_w, hadda_l_w, 32, u64, u32, ADD, 0)

GEN_VEC_HORIZONTAL_WITH_ACC(hadds_h_b, haddsa_h_b,  8, i16,  i8, ADD, 0)
GEN_VEC_HORIZONTAL_WITH_ACC(hadds_w_h, haddsa_w_h, 16, i32, i16, ADD, 0)
GEN_VEC_HORIZONTAL_WITH_ACC(hadds_l_w, haddsa_l_w, 32, i64, i32, ADD, 0)

GEN_VEC_HORIZONTAL_WITH_ACC(hmul_h_b, hmula_h_b,  8, u16,  u8, MUL, 1)
GEN_VEC_HORIZONTAL_WITH_ACC(hmul_w_h, hmula_w_h, 16, u32, u16, MUL, 1)
GEN_VEC_HORIZONTAL_WITH_ACC(hmul_l_w, hmula_l_w, 32, u64, u32, MUL, 1)
GEN_VEC_HORIZONTAL_WITH_ACC(hmul_w_b, hmula_w_b,  8, u32,  u8, MUL, 1)
GEN_VEC_HORIZONTAL_WITH_ACC(hmul_l_h, hmula_l_h, 16, u64, u16, MUL, 1)

GEN_VEC_HORIZONTAL_WITH_ACC(hmuls_h_b, hmulsa_h_b,  8, i16,  i8, MUL, 1)
GEN_VEC_HORIZONTAL_WITH_ACC(hmuls_w_h, hmulsa_w_h, 16, i32, i16, MUL, 1)
GEN_VEC_HORIZONTAL_WITH_ACC(hmuls_l_w, hmulsa_l_w, 32, i64, i32, MUL, 1)
GEN_VEC_HORIZONTAL_WITH_ACC(hmuls_w_b, hmulsa_w_b,  8, i32,  i8, MUL, 1)
GEN_VEC_HORIZONTAL_WITH_ACC(hmuls_l_h, hmulsa_l_h, 16, i64, i16, MUL, 1)

#define GEN_VEC_HORIZONTAL_2OP_1248(name, signed, fn, ival)            \
    GEN_VEC_HORIZONTAL_2OP(name, name##a,  8,  signed##8,  signed##8, fn, ival) \
    GEN_VEC_HORIZONTAL_2OP(name, name##a, 16, signed##16, signed##16, fn, ival) \
    GEN_VEC_HORIZONTAL_2OP(name, name##a, 32, signed##32, signed##32, fn, ival) \
    GEN_VEC_HORIZONTAL_2OP(name, name##a, 64, signed##64, signed##64, fn, ival)

GEN_VEC_HORIZONTAL_2OP_1248(hmadd, u, MADD, 0)

#define GEN_VEC_R_HORIZONTAL_2OP_1248(name, signed, fn, ival)            \
    GEN_VEC_R_HORIZONTAL_2OP(name, name##a,  8,  signed##8,  signed##8, fn, ival) \
    GEN_VEC_R_HORIZONTAL_2OP(name, name##a, 16, signed##16, signed##16, fn, ival) \
    GEN_VEC_R_HORIZONTAL_2OP(name, name##a, 32, signed##32, signed##32, fn, ival) \
    GEN_VEC_R_HORIZONTAL_2OP(name, name##a, 64, signed##64, signed##64, fn, ival)

GEN_VEC_R_HORIZONTAL_2OP_1248(hmadd_r, u, MADD, 0)

GEN_VEC_HORIZONTAL_2OP(hmadd_h_b, hmadda_h_b,  8, u16,  u8, MADD, 0)
GEN_VEC_HORIZONTAL_2OP(hmadd_w_b, hmadda_w_b,  8, u32,  u8, MADD, 0)
GEN_VEC_HORIZONTAL_2OP(hmadd_w_h, hmadda_w_h, 16, u32, u16, MADD, 0)
GEN_VEC_HORIZONTAL_2OP(hmadd_l_h, hmadda_l_h, 16, u64, u16, MADD, 0)
GEN_VEC_HORIZONTAL_2OP(hmadd_l_w, hmadda_l_w, 32, u64, u32, MADD, 0)

GEN_VEC_HORIZONTAL_2OP(hmadds_h_b, hmaddsa_h_b,  8, i16,  i8, MADD, 0)
GEN_VEC_HORIZONTAL_2OP(hmadds_w_b, hmaddsa_w_b,  8, i32,  i8, MADD, 0)
GEN_VEC_HORIZONTAL_2OP(hmadds_w_h, hmaddsa_w_h, 16, i32, i16, MADD, 0)
GEN_VEC_HORIZONTAL_2OP(hmadds_l_h, hmaddsa_l_h, 16, i64, i16, MADD, 0)
GEN_VEC_HORIZONTAL_2OP(hmadds_l_w, hmaddsa_l_w, 32, i64, i32, MADD, 0)

#define GEN_VEC_HORIZONTAL_PAIR_1248(name, signed, fn, ival)            \
    GEN_VEC_HORIZONTAL_PAIR(name, name##a,  8,  signed##8,  signed##8, fn, ival) \
    GEN_VEC_HORIZONTAL_PAIR(name, name##a, 16, signed##16, signed##16, fn, ival) \
    GEN_VEC_HORIZONTAL_PAIR(name, name##a, 32, signed##32, signed##32, fn, ival) \
    GEN_VEC_HORIZONTAL_PAIR(name, name##a, 64, signed##64, signed##64, fn, ival)

GEN_VEC_HORIZONTAL_PAIR_1248(hmpadd, u, MADD, 0)

#define GEN_VEC_R_HORIZONTAL_PAIR_1248(name, signed, fn, ival)            \
    GEN_VEC_R_HORIZONTAL_PAIR(name, name##a,  8,  signed##8,  signed##8, fn, ival) \
    GEN_VEC_R_HORIZONTAL_PAIR(name, name##a, 16, signed##16, signed##16, fn, ival) \
    GEN_VEC_R_HORIZONTAL_PAIR(name, name##a, 32, signed##32, signed##32, fn, ival) \
    GEN_VEC_R_HORIZONTAL_PAIR(name, name##a, 64, signed##64, signed##64, fn, ival)

GEN_VEC_R_HORIZONTAL_PAIR_1248(hmpadd_r, u, MADD, 0)

GEN_VEC_HORIZONTAL_PAIR(hmpadd_h_b, hmpadda_h_b,  8, u16,  u8, MADD, 0)
GEN_VEC_HORIZONTAL_PAIR(hmpadd_w_b, hmpadda_w_b,  8, u32,  u8, MADD, 0)
GEN_VEC_HORIZONTAL_PAIR(hmpadd_w_h, hmpadda_w_h, 16, u32, u16, MADD, 0)
GEN_VEC_HORIZONTAL_PAIR(hmpadd_l_h, hmpadda_l_h, 16, u64, u16, MADD, 0)
GEN_VEC_HORIZONTAL_PAIR(hmpadd_l_w, hmpadda_l_w, 32, u64, u32, MADD, 0)

GEN_VEC_HORIZONTAL_PAIR(hmpadds_h_b, hmpaddsa_h_b,  8, i16,  i8, MADD, 0)
GEN_VEC_HORIZONTAL_PAIR(hmpadds_w_b, hmpaddsa_w_b,  8, i32,  i8, MADD, 0)
GEN_VEC_HORIZONTAL_PAIR(hmpadds_w_h, hmpaddsa_w_h, 16, i32, i16, MADD, 0)
GEN_VEC_HORIZONTAL_PAIR(hmpadds_l_h, hmpaddsa_l_h, 16, i64, i16, MADD, 0)
GEN_VEC_HORIZONTAL_PAIR(hmpadds_l_w, hmpaddsa_l_w, 32, i64, i32, MADD, 0)

GEN_VEC_FP_HORIZONTAL_WITH_ACC(hadd,      hadda,      16, u16, u16, bfloat16_add, 0)
GEN_VEC_FP_HORIZONTAL_WITH_ACC(hadd,      hadda,      32, u32, u32,  float32_add, 0)
GEN_VEC_FP_HORIZONTAL_WITH_ACC(hadd,      hadda,      64, u64, u64,  float64_add, 0)
GEN_VEC_FP_HORIZONTAL_WITH_ACC(hadd_f_bf, hadda_f_bf, 16, u32, u16,     ADD_F_BF, 0)
GEN_VEC_FP_HORIZONTAL_WITH_ACC(hadd_d_f,  hadda_d_f,  32, u64, u32,      ADD_D_F, 0)

GEN_VEC_FP_HORIZONTAL_SO(haddso,      haddsoa,      16, u16, u16, bfloat16_add, 0)
GEN_VEC_FP_HORIZONTAL_SO(haddso,      haddsoa,      32, u32, u32,  float32_add, 0)
GEN_VEC_FP_HORIZONTAL_SO(haddso,      haddsoa,      64, u64, u64,  float64_add, 0)
GEN_VEC_FP_HORIZONTAL_SO(haddso_f_bf, haddsoa_f_bf, 16, u32, u16,     ADD_F_BF, 0)
GEN_VEC_FP_HORIZONTAL_SO(haddso_d_f,  haddsoa_d_f,  32, u64, u32,      ADD_D_F, 0)

GEN_VEC_FP_HORIZONTAL(hmul,      16, u16, u16, bfloat16_mul, bfloat16_one)
GEN_VEC_FP_HORIZONTAL(hmul,      32, u32, u32,  float32_mul,  float32_one)
GEN_VEC_FP_HORIZONTAL(hmul,      64, u64, u64,  float64_mul,  float64_one)
GEN_VEC_FP_HORIZONTAL_WITH_ACC(hmul_f_bf, hmula_f_bf, 16, u32, u16,     MUL_F_BF,  float32_one)
GEN_VEC_FP_HORIZONTAL_WITH_ACC(hmul_d_f,  hmula_d_f,  32, u64, u32,      MUL_D_F,  float64_one)

GEN_VEC_FP_HORIZONTAL_SO(hmulso,      hmulsoa,      16, u16, u16, bfloat16_mul, bfloat16_one)
GEN_VEC_FP_HORIZONTAL_SO(hmulso,      hmulsoa,      32, u32, u32,  float32_mul,  float32_one)
GEN_VEC_FP_HORIZONTAL_SO(hmulso,      hmulsoa,      64, u64, u64,  float64_mul,  float64_one)
GEN_VEC_FP_HORIZONTAL_SO(hmulso_f_bf, hmulsoa_f_bf, 16, u32, u16,     MUL_F_BF,  float32_one)
GEN_VEC_FP_HORIZONTAL_SO(hmulso_d_f,  hmulsoa_d_f,  32, u64, u32,      MUL_D_F,  float64_one)

GEN_VEC_FP_HORIZONTAL_X(hxadd,      16, u16, u16, bfloat16_add, 0)
GEN_VEC_FP_HORIZONTAL_X(hxadd,      32, u32, u32,  float32_add, 0)
GEN_VEC_FP_HORIZONTAL_X(hxadd,      64, u64, u64,  float64_add, 0)
GEN_VEC_FP_HORIZONTAL_X(hxadd_d_f,  32, u64, u32,      ADD_D_F, 0)
GEN_VEC_FP_HORIZONTAL_X(hxadd_f_bf, 16, u32, u16,     ADD_F_BF, 0)

GEN_VEC_FP_HORIZONTAL_ACC_X(hxadda,      16, u16, u16, bfloat16_add)
GEN_VEC_FP_HORIZONTAL_ACC_X(hxadda,      32, u32, u32,  float32_add)
GEN_VEC_FP_HORIZONTAL_ACC_X(hxadda,      64, u64, u64,  float64_add)
GEN_VEC_FP_HORIZONTAL_ACC_X(hxadda_d_f,  32, u64, u32,      ADD_D_F)
GEN_VEC_FP_HORIZONTAL_ACC_X(hxadda_f_bf, 16, u32, u16,     ADD_F_BF)

GEN_VEC_FP_HORIZONTAL_2OP(hmadd,      hmadda,      16, u16, u16, MADD_BF,   0)
GEN_VEC_FP_HORIZONTAL_2OP(hmadd,      hmadda,      32, u32, u32, MADD_F,    0)
GEN_VEC_FP_HORIZONTAL_2OP(hmadd,      hmadda,      64, u64, u64, MADD_D,    0)
GEN_VEC_FP_HORIZONTAL_2OP(hmadd_f_bf, hmadda_f_bf, 16, u32, u16, MADD_F_BF, 0)
GEN_VEC_FP_HORIZONTAL_2OP(hmadd_d_f,  hmadda_d_f,  32, u64, u32, MADD_D_F,  0)

GEN_VEC_FP_HORIZONTAL_PAIR(hmpadd,      hmpadda,      16, u16, u16, MADD_BF,   0)
GEN_VEC_FP_HORIZONTAL_PAIR(hmpadd,      hmpadda,      32, u32, u32, MADD_F,    0)
GEN_VEC_FP_HORIZONTAL_PAIR(hmpadd,      hmpadda,      64, u64, u64, MADD_D,    0)
GEN_VEC_FP_HORIZONTAL_PAIR(hmpadd_f_bf, hmpadda_f_bf, 16, u32, u16, MADD_F_BF, 0)
GEN_VEC_FP_HORIZONTAL_PAIR(hmpadd_d_f,  hmpadda_d_f,  32, u64, u32, MADD_D_F,  0)

GEN_VEC_FP_HORIZONTAL(hmin,   16, u16, u16, MIN_BF,                               bfloat16_infinity)
GEN_VEC_FP_HORIZONTAL(hmin,   32, u32, u32, MIN_F,                                 float32_infinity)
GEN_VEC_FP_HORIZONTAL(hmin,   64, u64, u64, MIN_D,                                 float64_infinity)
GEN_VEC_FP_HORIZONTAL(hamin,  16, u16, u16, AMIN_BF,                              bfloat16_infinity)
GEN_VEC_FP_HORIZONTAL(hamin,  32, u32, u32, AMIN_F,                                float32_infinity)
GEN_VEC_FP_HORIZONTAL(hamin,  64, u64, u64, AMIN_D,                                float64_infinity)
// XXX - These should use bfloat16_default_nan, etc., but that's a function and takes an FP status arg
GEN_VEC_FP_HORIZONTAL(hminn,  16, u16, u16, my_bfloat16_minimum_number,           bfloat16_infinity)
GEN_VEC_FP_HORIZONTAL(hminn,  32, u32, u32, my_float32_minimum_number,             float32_infinity)
GEN_VEC_FP_HORIZONTAL(hminn,  64, u64, u64, my_float64_minimum_number,             float64_infinity)
GEN_VEC_FP_HORIZONTAL(hminmn, 16, u16, u16, my_bfloat16_minimum_magnitude_number, bfloat16_infinity)
GEN_VEC_FP_HORIZONTAL(hminmn, 32, u32, u32, my_float32_minimum_magnitude_number,   float32_infinity)
GEN_VEC_FP_HORIZONTAL(hminmn, 64, u64, u64, my_float64_minimum_magnitude_number,   float64_infinity)

GEN_VEC_FP_HORIZONTAL(hmax,   16, u16, u16, MAX_BF,                               bfloat16_chs(bfloat16_infinity))
GEN_VEC_FP_HORIZONTAL(hmax,   32, u32, u32, MAX_F,                                 float32_chs( float32_infinity))
GEN_VEC_FP_HORIZONTAL(hmax,   64, u64, u64, MAX_D,                                 float64_chs( float64_infinity))
GEN_VEC_FP_HORIZONTAL(hamax,  16, u16, u16, AMAX_BF,                              bfloat16_zero)
GEN_VEC_FP_HORIZONTAL(hamax,  32, u32, u32, AMAX_F,                                float32_zero)
GEN_VEC_FP_HORIZONTAL(hamax,  64, u64, u64, AMAX_D,                                float64_zero)
GEN_VEC_FP_HORIZONTAL(hmaxn,  16, u16, u16, my_bfloat16_maximum_number,           bfloat16_chs(bfloat16_infinity))
GEN_VEC_FP_HORIZONTAL(hmaxn,  32, u32, u32, my_float32_maximum_number,             float32_chs( float32_infinity))
GEN_VEC_FP_HORIZONTAL(hmaxn,  64, u64, u64, my_float64_maximum_number,             float64_chs( float64_infinity))
GEN_VEC_FP_HORIZONTAL(hmaxmn, 16, u16, u16, my_bfloat16_maximum_magnitude_number, bfloat16_zero)
GEN_VEC_FP_HORIZONTAL(hmaxmn, 32, u32, u32, my_float32_maximum_magnitude_number,   float32_zero)
GEN_VEC_FP_HORIZONTAL(hmaxmn, 64, u64, u64, my_float64_maximum_magnitude_number,   float64_zero)

/* ---- self-clean: undef everything defined above ---- */
#undef HZ_LANES
#undef GEN_VEC_HORIZONTAL
#undef GEN_VEC_HORIZONTAL_WITH_ACC
#undef GEN_VEC_R_HORIZONTAL
#undef GEN_VEC_HORIZONTAL_PAIR
#undef GEN_VEC_R_HORIZONTAL_PAIR
#undef GEN_VEC_HORIZONTAL_2OP
#undef GEN_VEC_R_HORIZONTAL_2OP
#undef GEN_VEC_FP_HORIZONTAL
#undef GEN_VEC_FP_HORIZONTAL_WITH_ACC
#undef GEN_VEC_FP_HORIZONTAL_SO
#undef GEN_VEC_FP_HORIZONTAL_X
#undef GEN_VEC_FP_HORIZONTAL_ACC_X
#undef GEN_VEC_FP_HORIZONTAL_PAIR
#undef GEN_VEC_FP_HORIZONTAL_2OP
#undef GEN_VEC_HORIZONTAL_1248
#undef GEN_VEC_R_HORIZONTAL_1248
#undef GEN_VEC_HORIZONTAL_2OP_1248
#undef GEN_VEC_R_HORIZONTAL_2OP_1248
#undef GEN_VEC_HORIZONTAL_PAIR_1248
#undef GEN_VEC_R_HORIZONTAL_PAIR_1248
