/*
 * Tachyum predicate vector helpers — X-macro table.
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
#define GEN_VEC_HELPER_PMASK_LESS2(name, sz, type, adj)                            \
    void HELPER(name##sz)(CPUTACHYUMState *env, const uint32_t dst,                \
                          const uint32_t src1, const uint32_t src2,                \
                          const uint32_t val, const uint32_t LIMIT)                \
    {                                                                              \
        PRED_T res;                                                                \
        type s1 = (type)env->gpr[src1];                                            \
        type s2 = (type)env->gpr[src2];                                            \
        unsigned limit = 0;                                                        \
        const unsigned ELEN = sz, VCR = tachyum_vec_size_to_vl(env->vec_size);     \
        const unsigned VAL = LIMIT == 2 ? env->gpr[val] : val;                     \
                                                                                   \
        if (s1 < s2 || (adj && s1 == s2)) {                                        \
            uint64_t len = (s2 - s1 + adj) * (ELEN/8);                             \
            unsigned plen, limit1, limit2;                                         \
                                                                                   \
            plen = PLEN_BITS >> (LIMIT == 1 ? ((VAL & 7) < VCR ? (VAL & 7) : VCR) : 0); \
                                                                                   \
            limit1 = plen < len ? plen : len;                                      \
            limit2 = plen - (LIMIT == 2 ? ((VAL & ~(ELEN/8 - 1)) % plen) : 0);     \
            limit = limit1 < limit2 ? limit1 : limit2;                             \
        }                                                                          \
        res = limit ? ~(PRED_T)0 >> (PLEN_BITS - limit) : 0;                       \
        env->predr[dst & PRED_mask] = res;                                         \
    }

// XXX - Use a single helper function for cds and cds_r with an extra argument?
#define GEN_VEC_HELPER_PCSD_PCDS(sz)                                          \
    void HELPER(csd##sz)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1)                                 \
    {                                                                         \
        const unsigned n_dense_els = env->vec_size/sz;                        \
        PRED_T sparse = env->predr[src1 & PRED_mask];                         \
        PRED_T dense = 0;                                                     \
                                                                              \
        for (unsigned i = 0; i < n_dense_els; i++)                            \
            if ((sparse >> (i * sz)) & 1)                                     \
                dense |= (PRED_T)1 << i;                                      \
        env->predr[dst & PRED_mask] = dense;                                  \
    }                                                                         \
                                                                              \
    void HELPER(csd##sz##_2)(CPUTACHYUMState *env, const uint32_t dst,        \
                         const uint32_t src1, const uint32_t src2)            \
    {                                                                         \
        const unsigned n_dense_els = env->vec_size/sz;                        \
        PRED_T sparse = env->predr[src1 & PRED_mask];                         \
        PRED_T dense = 0;                                                     \
                                                                              \
        for (unsigned i = 0; i < n_dense_els; i++)                            \
            if ((sparse >> (i * sz)) & 1)                                     \
                dense |= (PRED_T)1 << i;                                      \
        sparse = env->predr[src2 & PRED_mask];                                \
        for (unsigned i = 0; i < n_dense_els; i++)                            \
            if ((sparse >> (i * sz)) & 1)                                     \
                dense |= (PRED_T)1 << (i + n_dense_els);                      \
        env->predr[dst & PRED_mask] = dense;                                  \
    }                                                                         \
                                                                              \
    void HELPER(cds##sz)(CPUTACHYUMState *env, const uint32_t dst,            \
                         const uint32_t src1)                                 \
    {                                                                         \
        const unsigned n_sparse_els = env->vec_size/sz;                       \
        PRED_T dense = env->predr[src1 & PRED_mask];                          \
        PRED_T sparse = 0;                                                    \
        PRED_T elem_mask = ((PRED_T)1 << sz) - 1;                             \
                                                                              \
        for (unsigned i = 0; i < n_sparse_els; i++)                           \
            if ((dense >> i) & 1)                                             \
                sparse |= elem_mask << (i * sz);                              \
        env->predr[dst & PRED_mask] = sparse;                                 \
    }                                                                         \
                                                                              \
    void HELPER(cds_r##sz)(CPUTACHYUMState *env, const uint32_t dst,          \
                           const uint32_t src1)                               \
    {                                                                         \
        const unsigned n_sparse_els = env->vec_size/sz;                       \
        PRED_T dense = env->gpr[src1];                                        \
        PRED_T sparse = 0;                                                    \
        PRED_T elem_mask = ((PRED_T)1 << sz) - 1;                             \
                                                                              \
        for (unsigned i = 0; i < n_sparse_els; i++)                           \
            if ((dense >> i) & 1)                                             \
                sparse |= elem_mask << (i * sz);                              \
        env->predr[dst & PRED_mask] = sparse;                                 \
    }
#else
/* ---- decl-mode macros: expand to DEF_HELPER_* ---- */
#define GEN_VEC_HELPER_PMASK_LESS2(name, sz, type, adj)                 \
    DEF_HELPER_6(name##sz, void, env, i32, i32, i32, i32, i32)
#define GEN_VEC_HELPER_PCSD_PCDS(sz)                                    \
    DEF_HELPER_3(csd##sz, void, env, i32, i32)                          \
    DEF_HELPER_4(csd##sz##_2, void, env, i32, i32, i32)                 \
    DEF_HELPER_3(cds##sz, void, env, i32, i32)                          \
    DEF_HELPER_3(cds_r##sz, void, env, i32, i32)
#endif

/* ---- mode-independent convenience wrappers + invocation table ---- */
#define GEN_VEC_HELPER_PMASK_LESS2_1248(name, type, adj) \
    GEN_VEC_HELPER_PMASK_LESS2(name, 8,  type, adj)      \
    GEN_VEC_HELPER_PMASK_LESS2(name, 16, type, adj)      \
    GEN_VEC_HELPER_PMASK_LESS2(name, 32, type, adj)      \
    GEN_VEC_HELPER_PMASK_LESS2(name, 64, type, adj)

GEN_VEC_HELPER_PMASK_LESS2_1248(pmasklt_rr, i64, false)
GEN_VEC_HELPER_PMASK_LESS2_1248(pmasklt_ww, i32, false)

GEN_VEC_HELPER_PMASK_LESS2_1248(pmaskle_rr, i64, true)
GEN_VEC_HELPER_PMASK_LESS2_1248(pmaskle_ww, i32, true)

GEN_VEC_HELPER_PMASK_LESS2_1248(pmasklo_rr, u64, false)
GEN_VEC_HELPER_PMASK_LESS2_1248(pmasklo_ww, u32, false)

GEN_VEC_HELPER_PMASK_LESS2_1248(pmaskls_rr, u64, true)
GEN_VEC_HELPER_PMASK_LESS2_1248(pmaskls_ww, u32, true)

#define GEN_VEC_HELPER_PCSD_PCDS_248() \
    GEN_VEC_HELPER_PCSD_PCDS(2)        \
    GEN_VEC_HELPER_PCSD_PCDS(4)        \
    GEN_VEC_HELPER_PCSD_PCDS(8)

GEN_VEC_HELPER_PCSD_PCDS_248()

/* ---- self-clean: undef everything defined above ---- */
#undef GEN_VEC_HELPER_PMASK_LESS2
#undef GEN_VEC_HELPER_PMASK_LESS2_1248
#undef GEN_VEC_HELPER_PCSD_PCDS
#undef GEN_VEC_HELPER_PCSD_PCDS_248
