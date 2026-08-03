/*
 * Tachyum integer-compare vector helpers -- DEF_HELPER declarations + table.
 *
 * Pulled by helper.h (decl mode) to emit DEF_HELPER_* declarations, and by
 * vrf_cmp_int_helper.c (with GEN_VEC_HELPER_DEFINES) after that .c has defined
 * the body-generating GEN_* macros -- so the helper *bodies* live in the .c
 * and this file supplies only the declarations plus the shared invocation
 * table.  Mask-producing and select compares use compare-local macros; the
 * predicate producers likewise.  No include guard: re-included once per mode.
 */

#ifndef GEN_VEC_HELPER_DEFINES
/* ---- decl-mode: DEF_HELPER_* declarations (bodies live in the .c) ---- */
#define GEN_VEC_HELPER1_PRED(name, sz, field, fn)                             \
    DEF_HELPER_4(v##name##sz##_p_p0,    void, env, i32, i32, i32)             \
    DEF_HELPER_4(v##name##sz##_p_zero,  void, env, i32, i32, i32)             \
    DEF_HELPER_4(v##name##sz##_p_merge, void, env, i32, i32, i32)
#define GEN_VEC_HELPER2_PRED(name, sz, field, fn)                             \
    DEF_HELPER_5(v##name##sz##_p_p0,    void, env, i32, i32, i32, i32)        \
    DEF_HELPER_5(v##name##sz##_p_zero,  void, env, i32, i32, i32, i32)        \
    DEF_HELPER_5(v##name##sz##_p_merge, void, env, i32, i32, i32, i32)
#define GEN_VCMP1_MASK(name, sz, field, fn)                             \
    DEF_HELPER_4(v##name##sz##_mask_zero,  void, env, i32, i32, i32)    \
    DEF_HELPER_4(v##name##sz##_mask_merge, void, env, i32, i32, i32)
#define GEN_VCMP2_MASK(name, sz, field, fn)                             \
    DEF_HELPER_5(v##name##sz##_mask_zero,  void, env, i32, i32, i32, i32) \
    DEF_HELPER_5(v##name##sz##_mask_merge, void, env, i32, i32, i32, i32)
#define GEN_VSEL(name, sz, field, fn)                                   \
    DEF_HELPER_6(v##name##sz##_zero,  void, env, i32, i32, i32, i32, i32) \
    DEF_HELPER_6(v##name##sz##_merge, void, env, i32, i32, i32, i32, i32)
#endif

/* ---- predicate-producing compares (compare-exclusive wrappers + table) ---- */
#define GEN_VEC_HELPER1_PRED_1248(name, signed, fn) \
    GEN_VEC_HELPER1_PRED(name,  8, signed##8,  fn)  \
    GEN_VEC_HELPER1_PRED(name, 16, signed##16, fn)  \
    GEN_VEC_HELPER1_PRED(name, 32, signed##32, fn)  \
    GEN_VEC_HELPER1_PRED(name, 64, signed##64, fn)

GEN_VEC_HELPER1_PRED_1248(eqz, u, EQZ)
GEN_VEC_HELPER1_PRED_1248(gez, i, GEZ)
GEN_VEC_HELPER1_PRED_1248(gtz, i, GTZ)
GEN_VEC_HELPER1_PRED_1248(lez, i, LEZ)
GEN_VEC_HELPER1_PRED_1248(ltz, i, LTZ)
GEN_VEC_HELPER1_PRED_1248(nez, i, NEZ)

#define GEN_VEC_HELPER2_PRED_1248(name, signed, fn) \
    GEN_VEC_HELPER2_PRED(name,  8, signed##8,  fn)  \
    GEN_VEC_HELPER2_PRED(name, 16, signed##16, fn)  \
    GEN_VEC_HELPER2_PRED(name, 32, signed##32, fn)  \
    GEN_VEC_HELPER2_PRED(name, 64, signed##64, fn)

GEN_VEC_HELPER2_PRED_1248(eq, u, EQ)
GEN_VEC_HELPER2_PRED_1248(ne, u, NE)
GEN_VEC_HELPER2_PRED_1248(lt, i, LT)
GEN_VEC_HELPER2_PRED_1248(ge, i, GE)
GEN_VEC_HELPER2_PRED_1248(lo, u, LT)
GEN_VEC_HELPER2_PRED_1248(hs, u, GE)

/* ---- mask-producing compares (compare-local zero/merge split) ---- */
#define GEN_VCMP2_MASK_1248(name, signed, fn) \
    GEN_VCMP2_MASK(name,  8, signed##8,  fn)  \
    GEN_VCMP2_MASK(name, 16, signed##16, fn)  \
    GEN_VCMP2_MASK(name, 32, signed##32, fn)  \
    GEN_VCMP2_MASK(name, 64, signed##64, fn)
#define GEN_VCMP1_MASK_1248(name, signed, fn) \
    GEN_VCMP1_MASK(name,  8, signed##8,  fn)  \
    GEN_VCMP1_MASK(name, 16, signed##16, fn)  \
    GEN_VCMP1_MASK(name, 32, signed##32, fn)  \
    GEN_VCMP1_MASK(name, 64, signed##64, fn)

GEN_VCMP2_MASK_1248(eq, u, EQ)
GEN_VCMP2_MASK_1248(ne, u, NE)
GEN_VCMP2_MASK_1248(lt, i, LT)
GEN_VCMP2_MASK_1248(ge, i, GE)
GEN_VCMP2_MASK_1248(lo, u, LT)
GEN_VCMP2_MASK_1248(hs, u, GE)

GEN_VCMP1_MASK_1248(eqz, u,  EQZ)
GEN_VCMP1_MASK_1248(gez, i,  GEZ)
GEN_VCMP1_MASK_1248(gtz, i,  GTZ)
GEN_VCMP1_MASK_1248(lez, i,  LEZ)
GEN_VCMP1_MASK_1248(ltz, i,  LTZ)
GEN_VCMP1_MASK_1248(nez, i,  NEZ)

#define GEN_VSEL_1248(name, signed, fn) \
    GEN_VSEL(name,  8, signed##8,  fn)  \
    GEN_VSEL(name, 16, signed##16, fn)  \
    GEN_VSEL(name, 32, signed##32, fn)  \
    GEN_VSEL(name, 64, signed##64, fn)

GEN_VSEL_1248(meq, i, MEQ)
GEN_VSEL_1248(mne, i, MNE)
GEN_VSEL_1248(mlt, i, MLT)
GEN_VSEL_1248(mle, i, MLE)

/* ---- self-clean: compare-exclusive macros, then the shared bracket ---- */
#undef GEN_VEC_HELPER1_PRED
#undef GEN_VEC_HELPER1_PRED_1248
#undef GEN_VEC_HELPER2_PRED
#undef GEN_VEC_HELPER2_PRED_1248
#undef GEN_VCMP1_MASK
#undef GEN_VCMP1_MASK_1248
#undef GEN_VCMP2_MASK
#undef GEN_VCMP2_MASK_1248
#undef GEN_VSEL
#undef GEN_VSEL_1248
