/*
 * Tachyum floating-point-compare vector helpers -- DEF_HELPER declarations
 * + table.
 *
 * Pulled by helper.h (decl mode) to emit DEF_HELPER_* declarations, and by
 * vrf_cmp_fp_helper.c (with GEN_VEC_HELPER_DEFINES) after that .c has defined
 * the body-generating GEN_* macros -- so the helper *bodies* live in the .c and
 * this file supplies only the declarations plus the shared invocation table.
 * All three families use compare-local split macros with a dedicated _p0
 * flavor, as does the FP-arith family in vrf-fp.h.inc.  No include guard.
 */

#ifndef GEN_VEC_HELPER_DEFINES
/* ---- decl-mode: DEF_HELPER_* declarations (bodies live in the .c) ---- */
#define GEN_VEC_FP_CMP_PRED(name, sz, fn)                                     \
    DEF_HELPER_5(v##name##f##sz##_p_p0,    void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##f##sz##_p_zero,  void, env, i32, i32, i32, i32)     \
    DEF_HELPER_5(v##name##f##sz##_p_merge, void, env, i32, i32, i32, i32)
#define GEN_VEC_FP_CMPZ_PRED(name, sz, fn)                                    \
    DEF_HELPER_4(v##name##f##sz##_p_p0,    void, env, i32, i32, i32)          \
    DEF_HELPER_4(v##name##f##sz##_p_zero,  void, env, i32, i32, i32)          \
    DEF_HELPER_4(v##name##f##sz##_p_merge, void, env, i32, i32, i32)
#define GEN_VFCMP2_MASK(name, sz, fn)                                         \
    DEF_HELPER_5(v##name##f##sz##_mask_p0,    void, env, i32, i32, i32, i32)  \
    DEF_HELPER_5(v##name##f##sz##_mask_zero,  void, env, i32, i32, i32, i32)  \
    DEF_HELPER_5(v##name##f##sz##_mask_merge, void, env, i32, i32, i32, i32)
#define GEN_VFCMP1_MASK(name, sz, fn)                                         \
    DEF_HELPER_4(v##name##f##sz##_mask_p0,    void, env, i32, i32, i32)       \
    DEF_HELPER_4(v##name##f##sz##_mask_zero,  void, env, i32, i32, i32)       \
    DEF_HELPER_4(v##name##f##sz##_mask_merge, void, env, i32, i32, i32)
#define GEN_VFSEL(name, sz, fn)                                               \
    DEF_HELPER_6(v##name##f##sz##_p0,    void, env, i32, i32, i32, i32, i32)  \
    DEF_HELPER_6(v##name##f##sz##_zero,  void, env, i32, i32, i32, i32, i32)  \
    DEF_HELPER_6(v##name##f##sz##_merge, void, env, i32, i32, i32, i32, i32)
#define GEN_VFCMP2_FLOAT(name, sz, field, fn)                                 \
    DEF_HELPER_5(v##name##sz##_p0,    void, env, i32, i32, i32, i32)          \
    DEF_HELPER_5(v##name##sz##_zero,  void, env, i32, i32, i32, i32)          \
    DEF_HELPER_5(v##name##sz##_merge, void, env, i32, i32, i32, i32)
#define GEN_VFCMP1_FLOAT(name, sz, field, fn)                                 \
    DEF_HELPER_4(v##name##sz##_p0,    void, env, i32, i32, i32)               \
    DEF_HELPER_4(v##name##sz##_zero,  void, env, i32, i32, i32)               \
    DEF_HELPER_4(v##name##sz##_merge, void, env, i32, i32, i32)
#define GEN_FCMP2_SCALAR(cc, BASE, SQ, fsz, isz, T, W)                    \
    DEF_HELPER_FLAGS_3(fcmp_##cc##_##fsz,                                 \
                       TCG_CALL_NO_WG, tl, env, i64, i64)                \
    DEF_HELPER_FLAGS_3(fcmp_##cc##_##isz,                                 \
                       TCG_CALL_NO_WG, tl, env, i64, i64)                \
    DEF_HELPER_FLAGS_3(fcmp_##cc##_##fsz##_z,                             \
                       TCG_CALL_NO_WG, tl, env, i64, i64)
#define GEN_FCMP1_SCALAR(cc, BASE, SQ, fsz, isz, T, W)                        \
    DEF_HELPER_FLAGS_2(fcmp_##cc##_##fsz,     TCG_CALL_NO_WG, tl, env, i64)  \
    DEF_HELPER_FLAGS_2(fcmp_##cc##_##isz,     TCG_CALL_NO_WG, tl, env, i64)  \
    DEF_HELPER_FLAGS_2(fcmp_##cc##_##fsz##_z, TCG_CALL_NO_WG, tl, env, i64)
#endif

/*
 * ---- one condition code -> every flavor it exists in ----
 *
 * A compare CC exists in three result shapes, and each shape splits three ways
 * by predication mode.  Listing a CC once per shape is what let the to-float
 * family drift out of this file entirely, so instead a CC is named ONCE below
 * and the macro fans it out over
 *      {predicate result, mask/integer result, FP 1.0-or-0.0 result}
 *    x {bf16, f32, f64}
 *    x {p0, zero, merge}
 * = 27 helpers per signaling flavor, 54 per line.  A CC that reaches this table
 * cannot be half-implemented.
 *
 * The spellings are not uniform across the shapes, so the CC is passed split
 * into a lowercase half (helper names) and an uppercase half (value macros)
 * rather than as one token:
 *   - the mask helper infixes _u_ (v<base>_u_<sq>f<sz>) where the predicate and
 *     to-float helpers do not (v<base>_<sq>f<sz>, vc<base>_<sq><sz>);
 *   - the value macros differ in both shape and stem -- FCMP_<BASE>_<SQ>_<W>
 *     vs F<BASE>_<SQ>_U_<W> -- and ord/uno spell their stem OR/UN (ordz/unoz
 *     spell it ORZ/UNZ), which no case conversion would produce.
 *
 * Select-by-compare (VM<cc>) is not folded into this macro: it takes a third
 * source, exists for only 8 of the 16 CCs, and has no compare-against-zero
 * form, so including it would reintroduce the per-CC exceptions this grouping
 * exists to remove.  It gets the same one-line-per-CC treatment in its own
 * table below.
 */

/* ---- two-operand compares: V<cc> / V<cc>U / predicate / scalar F<cc> ---- */
#define GEN_FP_CMP2_W(vec, scl, BASE, sq, SQ, sz, fsz, isz, T, W)             \
    GEN_VEC_FP_CMP_PRED(vec##_##sq,    sz,        FCMP_##BASE##_##SQ##_##W)   \
    GEN_VFCMP2_MASK(vec##_u_##sq,      sz,        F##BASE##_##SQ##_U_##W)     \
    GEN_VFCMP2_FLOAT(c##vec##_##sq,    sz, u##sz, FCMP_##BASE##_##SQ##_##W)   \
    GEN_FCMP2_SCALAR(scl##_##sq, BASE, SQ, fsz, isz, T, W)

#define GEN_FP_CMP2_SQ(vec, scl, BASE, sq, SQ)                        \
    GEN_FP_CMP2_W(vec, scl, BASE, sq, SQ, 16, bf, h, bfloat16, BF)    \
    GEN_FP_CMP2_W(vec, scl, BASE, sq, SQ, 32, f,  w, float32,  F)     \
    GEN_FP_CMP2_W(vec, scl, BASE, sq, SQ, 64, d,  l, float64,  D)

#define GEN_FP_CMP2_ALL(vec, scl, BASE)  \
    GEN_FP_CMP2_SQ(vec, scl, BASE, s, S) \
    GEN_FP_CMP2_SQ(vec, scl, BASE, q, Q)

GEN_FP_CMP2_ALL(eq,   eq,  EQ)
GEN_FP_CMP2_ALL(ne,   ne,  NE)
GEN_FP_CMP2_ALL(lt,   lt,  LT)
GEN_FP_CMP2_ALL(ge,   ge,  GE)
GEN_FP_CMP2_ALL(lg,   lg,  LG)
GEN_FP_CMP2_ALL(gu,   gu,  GU)
GEN_FP_CMP2_ALL(ord,  or,  OR)
GEN_FP_CMP2_ALL(uno,  un,  UN)
GEN_FP_CMP2_ALL(aeq,  aeq, AEQ)
GEN_FP_CMP2_ALL(ane,  ane, ANE)
GEN_FP_CMP2_ALL(alt,  alt, ALT)
GEN_FP_CMP2_ALL(age,  age, AGE)
GEN_FP_CMP2_ALL(alg,  alg, ALG)
GEN_FP_CMP2_ALL(agu,  agu, AGU)
GEN_FP_CMP2_ALL(eu,   eu,  EU)
GEN_FP_CMP2_ALL(ng,   ng,  NG)

/*
 * ---- compare against zero: V<cc>Z / V<cc>ZU / predicate / scalar F<cc>Z ----
 * The zero-compare CCs spell identically on the vector and scalar sides
 * (eqz, ordz, unoz, ...), so one lowercase token serves both.
 */
#define GEN_FP_CMP1_W(base, BASE, sq, SQ, sz, fsz, isz, T, W)                 \
    GEN_VEC_FP_CMPZ_PRED(base##_##sq,  sz,        FCMP_##BASE##_##SQ##_##W)   \
    GEN_VFCMP1_MASK(base##_u_##sq,     sz,        F##BASE##_##SQ##_U_##W)     \
    GEN_VFCMP1_FLOAT(c##base##_##sq,   sz, u##sz, FCMP_##BASE##_##SQ##_##W)   \
    GEN_FCMP1_SCALAR(base##_##sq, BASE, SQ, fsz, isz, T, W)

#define GEN_FP_CMP1_SQ(base, BASE, sq, SQ)                        \
    GEN_FP_CMP1_W(base, BASE, sq, SQ, 16, bf, h, bfloat16, BF)    \
    GEN_FP_CMP1_W(base, BASE, sq, SQ, 32, f,  w, float32,  F)     \
    GEN_FP_CMP1_W(base, BASE, sq, SQ, 64, d,  l, float64,  D)

#define GEN_FP_CMP1_ALL(base, BASE)  \
    GEN_FP_CMP1_SQ(base, BASE, s, S) \
    GEN_FP_CMP1_SQ(base, BASE, q, Q)

GEN_FP_CMP1_ALL(eqz,  EQZ)
GEN_FP_CMP1_ALL(gez,  GEZ)
GEN_FP_CMP1_ALL(guz,  GUZ)
GEN_FP_CMP1_ALL(lgz,  LGZ)
GEN_FP_CMP1_ALL(ltz,  LTZ)
GEN_FP_CMP1_ALL(nez,  NEZ)
GEN_FP_CMP1_ALL(ordz, ORZ)
GEN_FP_CMP1_ALL(unoz, UNZ)

/*
 * ---- select-by-compare (VM<cc>) ----
 *
 * Same s/q x width fold as the compares above, but it stays a separate table:
 * VM<cc> takes a third source, exists for only 8 of the 16 CCs, and has no
 * compare-against-zero form, so folding it into GEN_VEC_FP_CMP2_ALL would mean
 * per-CC exceptions.  Within its own shape it is still named once per CC and
 * fanned out over {bf16, f32, f64} x {s, q} x {p0, zero, merge}.
 */
#define GEN_VFSEL_W(base, BASE, sq, SQ, sz, W) \
    GEN_VFSEL(base##_##sq, sz, F##BASE##_##SQ##_##W)

#define GEN_VFSEL_SQ(base, BASE, sq, SQ)    \
    GEN_VFSEL_W(base, BASE, sq, SQ, 16, BF) \
    GEN_VFSEL_W(base, BASE, sq, SQ, 32, F)  \
    GEN_VFSEL_W(base, BASE, sq, SQ, 64, D)

#define GEN_VFSEL_ALL(base, BASE)  \
    GEN_VFSEL_SQ(base, BASE, s, S) \
    GEN_VFSEL_SQ(base, BASE, q, Q)

GEN_VFSEL_ALL(meq,  MEQ)
GEN_VFSEL_ALL(mne,  MNE)
GEN_VFSEL_ALL(mlt,  MLT)
GEN_VFSEL_ALL(mge,  MGE)
GEN_VFSEL_ALL(mlg,  MLG)
GEN_VFSEL_ALL(mgu,  MGU)
GEN_VFSEL_ALL(mord, MOR)
GEN_VFSEL_ALL(muno, MUN)

/* ---- self-clean: compare-exclusive macros, then the shared bracket ---- */
#undef GEN_VEC_FP_CMP_PRED
#undef GEN_VEC_FP_CMPZ_PRED
#undef GEN_VFCMP1_MASK
#undef GEN_VFCMP2_MASK
#undef GEN_VFSEL
#undef GEN_VFSEL_W
#undef GEN_VFSEL_SQ
#undef GEN_VFSEL_ALL
#undef GEN_VFCMP1_FLOAT
#undef GEN_VFCMP2_FLOAT
#undef GEN_FCMP1_SCALAR
#undef GEN_FCMP2_SCALAR
#undef GEN_FP_CMP2_W
#undef GEN_FP_CMP2_SQ
#undef GEN_FP_CMP2_ALL
#undef GEN_FP_CMP1_W
#undef GEN_FP_CMP1_SQ
#undef GEN_FP_CMP1_ALL
