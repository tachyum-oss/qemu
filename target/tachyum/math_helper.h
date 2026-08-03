#include <stdio.h>
#include <stdlib.h>
#include <math.h>

/* FreeBSD_13 with old Clang_10 */
#ifdef __FreeBSD__
#ifndef UINT_WIDTH
#define UINT_WIDTH  32
#endif
#ifndef ULONG_WIDTH
#define ULONG_WIDTH 64
#endif
#endif

#include "fpu/softfloat.h"
#include "fpconstants.h"
#include "predicate.h"

#define FCMP_EQ_S_BF(x, y, fp_status)  ( bfloat16_eq(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_NE_S_BF(x, y, fp_status)  (!bfloat16_eq(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_LT_S_BF(x, y, fp_status)  ( bfloat16_lt(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_GE_S_BF(x, y, fp_status)  ( bfloat16_le(y, x, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_LG_S_BF(x, y, fp_status)  ( !bfloat16_unordered(x, y, fp_status) && !bfloat16_eq(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_GU_S_BF(x, y, fp_status)  ( bfloat16_unordered(x, y, fp_status) || bfloat16_lt(y, x, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_OR_S_BF(x, y, fp_status)  (!bfloat16_unordered(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_UN_S_BF(x, y, fp_status)  ( bfloat16_unordered(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_AEQ_S_BF(x, y, fp_status) ( bfloat16_eq(bfloat16_abs(x), bfloat16_abs(y), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_ANE_S_BF(x, y, fp_status) (!bfloat16_eq(bfloat16_abs(x), bfloat16_abs(y), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_ALT_S_BF(x, y, fp_status) ( bfloat16_lt(bfloat16_abs(x), bfloat16_abs(y), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_AGE_S_BF(x, y, fp_status) ( bfloat16_le(bfloat16_abs(y), bfloat16_abs(x), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_ALG_S_BF(x, y, fp_status) ( !bfloat16_unordered(x, y, fp_status) && !bfloat16_eq(bfloat16_abs(x), bfloat16_abs(y), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_AGU_S_BF(x, y, fp_status) ( bfloat16_unordered(x, y, fp_status) || bfloat16_lt(bfloat16_abs(y), bfloat16_abs(x), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_EU_S_BF(x, y, fp_status)  ( bfloat16_unordered(x, y, fp_status) || bfloat16_eq(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_NG_S_BF(x, y, fp_status)  ( bfloat16_unordered(x, y, fp_status) || bfloat16_le(x, y, fp_status) ? bfloat16_one : bfloat16_zero )

#define FCMP_EQ_Q_BF(x, y, fp_status)  ( bfloat16_eq_quiet(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_NE_Q_BF(x, y, fp_status)  (!bfloat16_eq_quiet(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_LT_Q_BF(x, y, fp_status)  ( bfloat16_lt_quiet(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_GE_Q_BF(x, y, fp_status)  ( bfloat16_le_quiet(y, x, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_LG_Q_BF(x, y, fp_status)  ( !bfloat16_unordered_quiet(x, y, fp_status) && !bfloat16_eq_quiet(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_GU_Q_BF(x, y, fp_status)  ( bfloat16_unordered_quiet(x, y, fp_status) || bfloat16_lt_quiet(y, x, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_OR_Q_BF(x, y, fp_status)  (!bfloat16_unordered_quiet(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_UN_Q_BF(x, y, fp_status)  ( bfloat16_unordered_quiet(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_AEQ_Q_BF(x, y, fp_status) ( bfloat16_eq_quiet(bfloat16_abs(x), bfloat16_abs(y), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_ANE_Q_BF(x, y, fp_status) (!bfloat16_eq_quiet(bfloat16_abs(x), bfloat16_abs(y), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_ALT_Q_BF(x, y, fp_status) ( bfloat16_lt_quiet(bfloat16_abs(x), bfloat16_abs(y), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_AGE_Q_BF(x, y, fp_status) ( bfloat16_le_quiet(bfloat16_abs(y), bfloat16_abs(x), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_ALG_Q_BF(x, y, fp_status) ( !bfloat16_unordered_quiet(x, y, fp_status) && !bfloat16_eq_quiet(bfloat16_abs(x), bfloat16_abs(y), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_AGU_Q_BF(x, y, fp_status) ( bfloat16_unordered_quiet(x, y, fp_status) || bfloat16_lt_quiet(bfloat16_abs(y), bfloat16_abs(x), fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_EU_Q_BF(x, y, fp_status)  ( bfloat16_unordered_quiet(x, y, fp_status) || bfloat16_eq_quiet(x, y, fp_status) ? bfloat16_one : bfloat16_zero )
#define FCMP_NG_Q_BF(x, y, fp_status)  ( bfloat16_unordered_quiet(x, y, fp_status) || bfloat16_le_quiet(x, y, fp_status) ? bfloat16_one : bfloat16_zero )

#define FCMP_EQ_S_F(x, y, fp_status)   ( float32_eq(x, y, fp_status) )
#define FCMP_NE_S_F(x, y, fp_status)   (!float32_eq(x, y, fp_status) )
#define FCMP_LT_S_F(x, y, fp_status)   ( float32_lt(x, y, fp_status) )
#define FCMP_GE_S_F(x, y, fp_status)   ( float32_le(y, x, fp_status) )
#define FCMP_LG_S_F(x, y, fp_status)   ( !float32_unordered(x, y, fp_status) && !float32_eq(x, y, fp_status) )
#define FCMP_GU_S_F(x, y, fp_status)   ( float32_unordered(x, y, fp_status) || float32_lt(y, x, fp_status) )
#define FCMP_OR_S_F(x, y, fp_status)   (!float32_unordered(x, y, fp_status) )
#define FCMP_UN_S_F(x, y, fp_status)   ( float32_unordered(x, y, fp_status) )
#define FCMP_AEQ_S_F(x, y, fp_status)  ( float32_eq(float32_abs(x), float32_abs(y), fp_status) )
#define FCMP_ANE_S_F(x, y, fp_status)  (!float32_eq(float32_abs(x), float32_abs(y), fp_status) )
#define FCMP_ALT_S_F(x, y, fp_status)  ( float32_lt(float32_abs(x), float32_abs(y), fp_status) )
#define FCMP_AGE_S_F(x, y, fp_status)  ( float32_le(float32_abs(y), float32_abs(x), fp_status) )
#define FCMP_ALG_S_F(x, y, fp_status)  ( !float32_unordered(x, y, fp_status) && !float32_eq(float32_abs(x), float32_abs(y), fp_status) )
#define FCMP_AGU_S_F(x, y, fp_status)  ( float32_unordered(x, y, fp_status) || float32_lt(float32_abs(y), float32_abs(x), fp_status) )
#define FCMP_EU_S_F(x, y, fp_status)   ( float32_unordered(x, y, fp_status) || float32_eq(x, y, fp_status) )
#define FCMP_NG_S_F(x, y, fp_status)   ( float32_unordered(x, y, fp_status) || float32_le(x, y, fp_status) )

#define FCMP_EQ_Q_F(x, y, fp_status)   ( float32_eq_quiet(x, y, fp_status) )
#define FCMP_NE_Q_F(x, y, fp_status)   (!float32_eq_quiet(x, y, fp_status) )
#define FCMP_LT_Q_F(x, y, fp_status)   ( float32_lt_quiet(x, y, fp_status) )
#define FCMP_GE_Q_F(x, y, fp_status)   ( float32_le_quiet(y, x, fp_status) )
#define FCMP_LG_Q_F(x, y, fp_status)   ( !float32_unordered_quiet(x, y, fp_status) && !float32_eq_quiet(x, y, fp_status) )
#define FCMP_GU_Q_F(x, y, fp_status)   ( float32_unordered_quiet(x, y, fp_status) || float32_lt_quiet(y, x, fp_status) )
#define FCMP_OR_Q_F(x, y, fp_status)   (!float32_unordered_quiet(x, y, fp_status) )
#define FCMP_UN_Q_F(x, y, fp_status)   ( float32_unordered_quiet(x, y, fp_status) )
#define FCMP_AEQ_Q_F(x, y, fp_status)  ( float32_eq_quiet(float32_abs(x), float32_abs(y), fp_status) )
#define FCMP_ANE_Q_F(x, y, fp_status)  (!float32_eq_quiet(float32_abs(x), float32_abs(y), fp_status) )
#define FCMP_ALT_Q_F(x, y, fp_status)  ( float32_lt_quiet(float32_abs(x), float32_abs(y), fp_status) )
#define FCMP_AGE_Q_F(x, y, fp_status)  ( float32_le_quiet(float32_abs(y), float32_abs(x), fp_status) )
#define FCMP_ALG_Q_F(x, y, fp_status)  ( !float32_unordered_quiet(x, y, fp_status) && !float32_eq_quiet(float32_abs(x), float32_abs(y), fp_status) )
#define FCMP_AGU_Q_F(x, y, fp_status)  ( float32_unordered_quiet(x, y, fp_status) || float32_lt_quiet(float32_abs(y), float32_abs(x), fp_status) )
#define FCMP_EU_Q_F(x, y, fp_status)   ( float32_unordered_quiet(x, y, fp_status) || float32_eq_quiet(x, y, fp_status) )
#define FCMP_NG_Q_F(x, y, fp_status)   ( float32_unordered_quiet(x, y, fp_status) || float32_le_quiet(x, y, fp_status) )

#define FCMP_EQ_S_D(x, y, fp_status)   ( float64_eq(x, y, fp_status) )
#define FCMP_NE_S_D(x, y, fp_status)   (!float64_eq(x, y, fp_status) )
#define FCMP_LT_S_D(x, y, fp_status)   ( float64_lt(x, y, fp_status) )
#define FCMP_GE_S_D(x, y, fp_status)   ( float64_le(y, x, fp_status) )
#define FCMP_LG_S_D(x, y, fp_status)   ( !float64_unordered(x, y, fp_status) && !float64_eq(x, y, fp_status) )
#define FCMP_GU_S_D(x, y, fp_status)   ( float64_unordered(x, y, fp_status) || float64_lt(y, x, fp_status) )
#define FCMP_OR_S_D(x, y, fp_status)   (!float64_unordered(x, y, fp_status) )
#define FCMP_UN_S_D(x, y, fp_status)   ( float64_unordered(x, y, fp_status) )
#define FCMP_AEQ_S_D(x, y, fp_status)  ( float64_eq(float64_abs(x), float64_abs(y), fp_status) )
#define FCMP_ANE_S_D(x, y, fp_status)  (!float64_eq(float64_abs(x), float64_abs(y), fp_status) )
#define FCMP_ALT_S_D(x, y, fp_status)  ( float64_lt(float64_abs(x), float64_abs(y), fp_status) )
#define FCMP_AGE_S_D(x, y, fp_status)  ( float64_le(float64_abs(y), float64_abs(x), fp_status) )
#define FCMP_ALG_S_D(x, y, fp_status)  ( !float64_unordered(x, y, fp_status) && !float64_eq(float64_abs(x), float64_abs(y), fp_status) )
#define FCMP_AGU_S_D(x, y, fp_status)  ( float64_unordered(x, y, fp_status) || float64_lt(float64_abs(y), float64_abs(x), fp_status) )
#define FCMP_EU_S_D(x, y, fp_status)   ( float64_unordered(x, y, fp_status) || float64_eq(x, y, fp_status) )
#define FCMP_NG_S_D(x, y, fp_status)   ( float64_unordered(x, y, fp_status) || float64_le(x, y, fp_status) )

#define FCMP_EQ_Q_D(x, y, fp_status)   ( float64_eq_quiet(x, y, fp_status) )
#define FCMP_NE_Q_D(x, y, fp_status)   (!float64_eq_quiet(x, y, fp_status) )
#define FCMP_LT_Q_D(x, y, fp_status)   ( float64_lt_quiet(x, y, fp_status) )
#define FCMP_GE_Q_D(x, y, fp_status)   ( float64_le_quiet(y, x, fp_status) )
#define FCMP_LG_Q_D(x, y, fp_status)   ( !float64_unordered_quiet(x, y, fp_status) && !float64_eq_quiet(x, y, fp_status) )
#define FCMP_GU_Q_D(x, y, fp_status)   ( float64_unordered_quiet(x, y, fp_status) || float64_lt_quiet(y, x, fp_status) )
#define FCMP_OR_Q_D(x, y, fp_status)   (!float64_unordered_quiet(x, y, fp_status) )
#define FCMP_UN_Q_D(x, y, fp_status)   ( float64_unordered_quiet(x, y, fp_status) )
#define FCMP_AEQ_Q_D(x, y, fp_status)  ( float64_eq_quiet(float64_abs(x), float64_abs(y), fp_status) )
#define FCMP_ANE_Q_D(x, y, fp_status)  (!float64_eq_quiet(float64_abs(x), float64_abs(y), fp_status) )
#define FCMP_ALT_Q_D(x, y, fp_status)  ( float64_lt_quiet(float64_abs(x), float64_abs(y), fp_status) )
#define FCMP_AGE_Q_D(x, y, fp_status)  ( float64_le_quiet(float64_abs(y), float64_abs(x), fp_status) )
#define FCMP_ALG_Q_D(x, y, fp_status)  ( !float64_unordered_quiet(x, y, fp_status) && !float64_eq_quiet(float64_abs(x), float64_abs(y), fp_status) )
#define FCMP_AGU_Q_D(x, y, fp_status)  ( float64_unordered_quiet(x, y, fp_status) || float64_lt_quiet(float64_abs(y), float64_abs(x), fp_status) )
#define FCMP_EU_Q_D(x, y, fp_status)   ( float64_unordered_quiet(x, y, fp_status) || float64_eq_quiet(x, y, fp_status) )
#define FCMP_NG_Q_D(x, y, fp_status)   ( float64_unordered_quiet(x, y, fp_status) || float64_le_quiet(x, y, fp_status) )

#define FCMP_EQZ_S_BF(x, fp_status)    FCMP_EQ_S_BF(x, bfloat16_zero, fp_status)
#define FCMP_NEZ_S_BF(x, fp_status)    FCMP_NE_S_BF(x, bfloat16_zero, fp_status)
#define FCMP_LTZ_S_BF(x, fp_status)    FCMP_LT_S_BF(x, bfloat16_zero, fp_status)
#define FCMP_GEZ_S_BF(x, fp_status)    FCMP_GE_S_BF(x, bfloat16_zero, fp_status)
#define FCMP_LGZ_S_BF(x, fp_status)    FCMP_LG_S_BF(x, bfloat16_zero, fp_status)
#define FCMP_GUZ_S_BF(x, fp_status)    FCMP_GU_S_BF(x, bfloat16_zero, fp_status)
#define FCMP_ORZ_S_BF(x, fp_status)    FCMP_OR_S_BF(x, bfloat16_zero, fp_status)
#define FCMP_UNZ_S_BF(x, fp_status)    FCMP_UN_S_BF(x, bfloat16_zero, fp_status)

#define FCMP_EQZ_Q_BF(x, fp_status)    FCMP_EQ_Q_BF(x, bfloat16_zero, fp_status)
#define FCMP_NEZ_Q_BF(x, fp_status)    FCMP_NE_Q_BF(x, bfloat16_zero, fp_status)
#define FCMP_LTZ_Q_BF(x, fp_status)    FCMP_LT_Q_BF(x, bfloat16_zero, fp_status)
#define FCMP_GEZ_Q_BF(x, fp_status)    FCMP_GE_Q_BF(x, bfloat16_zero, fp_status)
#define FCMP_LGZ_Q_BF(x, fp_status)    FCMP_LG_Q_BF(x, bfloat16_zero, fp_status)
#define FCMP_GUZ_Q_BF(x, fp_status)    FCMP_GU_Q_BF(x, bfloat16_zero, fp_status)
#define FCMP_ORZ_Q_BF(x, fp_status)    FCMP_OR_Q_BF(x, bfloat16_zero, fp_status)
#define FCMP_UNZ_Q_BF(x, fp_status)    FCMP_UN_Q_BF(x, bfloat16_zero, fp_status)

#define FCMP_EQZ_S_F(x, fp_status)     FCMP_EQ_S_F(x, float32_zero, fp_status)
#define FCMP_NEZ_S_F(x, fp_status)     FCMP_NE_S_F(x, float32_zero, fp_status)
#define FCMP_LTZ_S_F(x, fp_status)     FCMP_LT_S_F(x, float32_zero, fp_status)
#define FCMP_GEZ_S_F(x, fp_status)     FCMP_GE_S_F(x, float32_zero, fp_status)
#define FCMP_LGZ_S_F(x, fp_status)     FCMP_LG_S_F(x, float32_zero, fp_status)
#define FCMP_GUZ_S_F(x, fp_status)     FCMP_GU_S_F(x, float32_zero, fp_status)
#define FCMP_ORZ_S_F(x, fp_status)     FCMP_OR_S_F(x, float32_zero, fp_status)
#define FCMP_UNZ_S_F(x, fp_status)     FCMP_UN_S_F(x, float32_zero, fp_status)

#define FCMP_EQZ_Q_F(x, fp_status)     FCMP_EQ_Q_F(x, float32_zero, fp_status)
#define FCMP_NEZ_Q_F(x, fp_status)     FCMP_NE_Q_F(x, float32_zero, fp_status)
#define FCMP_LTZ_Q_F(x, fp_status)     FCMP_LT_Q_F(x, float32_zero, fp_status)
#define FCMP_GEZ_Q_F(x, fp_status)     FCMP_GE_Q_F(x, float32_zero, fp_status)
#define FCMP_LGZ_Q_F(x, fp_status)     FCMP_LG_Q_F(x, float32_zero, fp_status)
#define FCMP_GUZ_Q_F(x, fp_status)     FCMP_GU_Q_F(x, float32_zero, fp_status)
#define FCMP_ORZ_Q_F(x, fp_status)     FCMP_OR_Q_F(x, float32_zero, fp_status)
#define FCMP_UNZ_Q_F(x, fp_status)     FCMP_UN_Q_F(x, float32_zero, fp_status)

#define FCMP_EQZ_S_D(x, fp_status)     FCMP_EQ_S_D(x, float64_zero, fp_status)
#define FCMP_NEZ_S_D(x, fp_status)     FCMP_NE_S_D(x, float64_zero, fp_status)
#define FCMP_LTZ_S_D(x, fp_status)     FCMP_LT_S_D(x, float64_zero, fp_status)
#define FCMP_GEZ_S_D(x, fp_status)     FCMP_GE_S_D(x, float64_zero, fp_status)
#define FCMP_LGZ_S_D(x, fp_status)     FCMP_LG_S_D(x, float64_zero, fp_status)
#define FCMP_GUZ_S_D(x, fp_status)     FCMP_GU_S_D(x, float64_zero, fp_status)
#define FCMP_ORZ_S_D(x, fp_status)     FCMP_OR_S_D(x, float64_zero, fp_status)
#define FCMP_UNZ_S_D(x, fp_status)     FCMP_UN_S_D(x, float64_zero, fp_status)

#define FCMP_EQZ_Q_D(x, fp_status)     FCMP_EQ_Q_D(x, float64_zero, fp_status)
#define FCMP_NEZ_Q_D(x, fp_status)     FCMP_NE_Q_D(x, float64_zero, fp_status)
#define FCMP_LTZ_Q_D(x, fp_status)     FCMP_LT_Q_D(x, float64_zero, fp_status)
#define FCMP_GEZ_Q_D(x, fp_status)     FCMP_GE_Q_D(x, float64_zero, fp_status)
#define FCMP_LGZ_Q_D(x, fp_status)     FCMP_LG_Q_D(x, float64_zero, fp_status)
#define FCMP_GUZ_Q_D(x, fp_status)     FCMP_GU_Q_D(x, float64_zero, fp_status)
#define FCMP_ORZ_Q_D(x, fp_status)     FCMP_OR_Q_D(x, float64_zero, fp_status)
#define FCMP_UNZ_Q_D(x, fp_status)     FCMP_UN_Q_D(x, float64_zero, fp_status)

#define FEQZ_S_U_BF(x, fp_status)     (FCMP_EQZ_S_BF(x, fp_status) ? -1 : 0)
#define FGEZ_S_U_BF(x, fp_status)     (FCMP_GEZ_S_BF(x, fp_status) ? -1 : 0)
#define FGUZ_S_U_BF(x, fp_status)     (FCMP_GUZ_S_BF(x, fp_status) ? -1 : 0)
#define FLGZ_S_U_BF(x, fp_status)     (FCMP_LGZ_S_BF(x, fp_status) ? -1 : 0)
#define FLTZ_S_U_BF(x, fp_status)     (FCMP_LTZ_S_BF(x, fp_status) ? -1 : 0)
#define FNEZ_S_U_BF(x, fp_status)     (FCMP_NEZ_S_BF(x, fp_status) ? -1 : 0)
#define FORZ_S_U_BF(x, fp_status)     (FCMP_ORZ_S_BF(x, fp_status) ? -1 : 0)
#define FUNZ_S_U_BF(x, fp_status)     (FCMP_UNZ_S_BF(x, fp_status) ? -1 : 0)

#define FEQZ_Q_U_BF(x, fp_status)     (FCMP_EQZ_Q_BF(x, fp_status) ? -1 : 0)
#define FGEZ_Q_U_BF(x, fp_status)     (FCMP_GEZ_Q_BF(x, fp_status) ? -1 : 0)
#define FGUZ_Q_U_BF(x, fp_status)     (FCMP_GUZ_Q_BF(x, fp_status) ? -1 : 0)
#define FLGZ_Q_U_BF(x, fp_status)     (FCMP_LGZ_Q_BF(x, fp_status) ? -1 : 0)
#define FLTZ_Q_U_BF(x, fp_status)     (FCMP_LTZ_Q_BF(x, fp_status) ? -1 : 0)
#define FNEZ_Q_U_BF(x, fp_status)     (FCMP_NEZ_Q_BF(x, fp_status) ? -1 : 0)
#define FORZ_Q_U_BF(x, fp_status)     (FCMP_ORZ_Q_BF(x, fp_status) ? -1 : 0)
#define FUNZ_Q_U_BF(x, fp_status)     (FCMP_UNZ_Q_BF(x, fp_status) ? -1 : 0)

#define FEQZ_S_U_F(x, fp_status)      (FCMP_EQZ_S_F(x, fp_status)  ? -1 : 0)
#define FGEZ_S_U_F(x, fp_status)      (FCMP_GEZ_S_F(x, fp_status)  ? -1 : 0)
#define FGUZ_S_U_F(x, fp_status)      (FCMP_GUZ_S_F(x, fp_status)  ? -1 : 0)
#define FLGZ_S_U_F(x, fp_status)      (FCMP_LGZ_S_F(x, fp_status)  ? -1 : 0)
#define FLTZ_S_U_F(x, fp_status)      (FCMP_LTZ_S_F(x, fp_status)  ? -1 : 0)
#define FNEZ_S_U_F(x, fp_status)      (FCMP_NEZ_S_F(x, fp_status)  ? -1 : 0)
#define FORZ_S_U_F(x, fp_status)      (FCMP_ORZ_S_F(x, fp_status)  ? -1 : 0)
#define FUNZ_S_U_F(x, fp_status)      (FCMP_UNZ_S_F(x, fp_status)  ? -1 : 0)

#define FEQZ_Q_U_F(x, fp_status)      (FCMP_EQZ_Q_F(x, fp_status)  ? -1 : 0)
#define FGEZ_Q_U_F(x, fp_status)      (FCMP_GEZ_Q_F(x, fp_status)  ? -1 : 0)
#define FGUZ_Q_U_F(x, fp_status)      (FCMP_GUZ_Q_F(x, fp_status)  ? -1 : 0)
#define FLGZ_Q_U_F(x, fp_status)      (FCMP_LGZ_Q_F(x, fp_status)  ? -1 : 0)
#define FLTZ_Q_U_F(x, fp_status)      (FCMP_LTZ_Q_F(x, fp_status)  ? -1 : 0)
#define FNEZ_Q_U_F(x, fp_status)      (FCMP_NEZ_Q_F(x, fp_status)  ? -1 : 0)
#define FORZ_Q_U_F(x, fp_status)      (FCMP_ORZ_Q_F(x, fp_status)  ? -1 : 0)
#define FUNZ_Q_U_F(x, fp_status)      (FCMP_UNZ_Q_F(x, fp_status)  ? -1 : 0)

#define FEQZ_S_U_D(x, fp_status)      (FCMP_EQZ_S_D(x, fp_status)  ? -1 : 0)
#define FGEZ_S_U_D(x, fp_status)      (FCMP_GEZ_S_D(x, fp_status)  ? -1 : 0)
#define FGUZ_S_U_D(x, fp_status)      (FCMP_GUZ_S_D(x, fp_status)  ? -1 : 0)
#define FLGZ_S_U_D(x, fp_status)      (FCMP_LGZ_S_D(x, fp_status)  ? -1 : 0)
#define FLTZ_S_U_D(x, fp_status)      (FCMP_LTZ_S_D(x, fp_status)  ? -1 : 0)
#define FNEZ_S_U_D(x, fp_status)      (FCMP_NEZ_S_D(x, fp_status)  ? -1 : 0)
#define FORZ_S_U_D(x, fp_status)      (FCMP_ORZ_S_D(x, fp_status)  ? -1 : 0)
#define FUNZ_S_U_D(x, fp_status)      (FCMP_UNZ_S_D(x, fp_status)  ? -1 : 0)

#define FEQZ_Q_U_D(x, fp_status)      (FCMP_EQZ_Q_D(x, fp_status)  ? -1 : 0)
#define FGEZ_Q_U_D(x, fp_status)      (FCMP_GEZ_Q_D(x, fp_status)  ? -1 : 0)
#define FGUZ_Q_U_D(x, fp_status)      (FCMP_GUZ_Q_D(x, fp_status)  ? -1 : 0)
#define FLGZ_Q_U_D(x, fp_status)      (FCMP_LGZ_Q_D(x, fp_status)  ? -1 : 0)
#define FLTZ_Q_U_D(x, fp_status)      (FCMP_LTZ_Q_D(x, fp_status)  ? -1 : 0)
#define FNEZ_Q_U_D(x, fp_status)      (FCMP_NEZ_Q_D(x, fp_status)  ? -1 : 0)
#define FORZ_Q_U_D(x, fp_status)      (FCMP_ORZ_Q_D(x, fp_status)  ? -1 : 0)
#define FUNZ_Q_U_D(x, fp_status)      (FCMP_UNZ_Q_D(x, fp_status)  ? -1 : 0)

#define FLOAT64_PI  0x400921fb54442d18
#define FLOAT32_PI  0x40490fdb
#define BFLOAT16_PI 0x4049

#define BFLOAT_EXP_SIZE   8
#define BFLOAT_EXP_BIAS   ((1 << (BFLOAT_EXP_SIZE  - 1)) - 1)
#define BFLOAT_MANT_SIZE  7
#define BFLOAT_MANT_MASK  ((1 << BFLOAT_MANT_SIZE) - 1)

#define FLOAT_EXP_SIZE    8
#define FLOAT_EXP_BIAS   ((1 << (FLOAT_EXP_SIZE  - 1)) - 1)
#define FLOAT_MANT_SIZE  23
#define FLOAT_MANT_MASK  ((1 << FLOAT_MANT_SIZE) - 1)

#define DOUBLE_EXP_SIZE  11
#define DOUBLE_EXP_BIAS  ((1 << (DOUBLE_EXP_SIZE - 1)) - 1)
#define DOUBLE_MANT_SIZE 52
#define DOUBLE_MANT_MASK ((1UL << DOUBLE_MANT_SIZE) - 1)

typedef union {
    uint16_t int_value;
    struct {
        uint16_t mantissa : BFLOAT_MANT_SIZE;
        uint16_t exponent : BFLOAT_EXP_SIZE;
        uint16_t sign : 1;
    } parts;
} fp_uint16;

typedef union {
    uint32_t int_value;
    float fp_value;
    struct {
        uint32_t mantissa : FLOAT_MANT_SIZE;
        uint32_t exponent : FLOAT_EXP_SIZE;
        uint32_t sign : 1;
    } parts;
} fp_uint32;
typedef union {
    uint64_t int_value;
    double fp_value;
    struct {
        uint64_t mantissa : DOUBLE_MANT_SIZE;
        uint64_t exponent : DOUBLE_EXP_SIZE;
        uint64_t sign : 1;
    } parts;
} fp_uint64;

#define GEN_MADDS(sz, T_HI)                                                     \
   static inline int##sz##_t signed_sat_madd##sz(int##sz##_t a, int##sz##_t b, int##sz##_t c) { \
        T_HI res = (T_HI)a * b + c;                                             \
                                                                                \
        if (res > INT##sz##_MAX)                                                \
            return INT##sz##_MAX;                                               \
        else if (res < INT##sz##_MIN)                                           \
            return INT##sz##_MIN;                                               \
        return res;                                                             \
    }

#define GEN_MADDU(sz, T_HI)                                                     \
   static inline uint##sz##_t unsigned_sat_madd##sz(uint##sz##_t a, uint##sz##_t b, uint##sz##_t c) { \
        T_HI res = (T_HI)a * b + c;                                             \
                                                                                \
        if (res > UINT##sz##_MAX)                                               \
            return UINT##sz##_MAX;                                              \
        return res;                                                             \
    }

// static inline uint64_t my_round(uint64_t val, uint32_t dp) {
//     return val & (0xffffffffffffffff << (64 - dp));
// }

static inline uint16_t fclassify_bf(bfloat16 f, uint32_t imm)
{
    bool negative = bfloat16_is_neg(f);
    bool positive = !negative;

    if (!(negative && (imm & 0x1)) && !(positive && (imm & 0x2)))
        return false;
    if (bfloat16_is_zero(f) && (imm & 0x4))
        return true;
    if (bfloat16_is_denormal(f) && (imm & 0x8))
        return true;
    if (bfloat16_is_normal(f) && (imm & 0x10))
        return true;
    if (bfloat16_is_infinity(f) && (imm & 0x20))
        return true;
    if (bfloat16_is_any_nan(f)) {
        float_status s = {}; /* for snan_bit_is_one */
        if (bfloat16_is_quiet_nan(f, &s) && (imm & 0x40))
            return true;
        if (!bfloat16_is_quiet_nan(f, &s) && (imm & 0x80))
            return true;
    }
    return false;
}

static inline bfloat16 fclass_bf(float32 f, uint32_t imm)
{
    return fclassify_bf(f, imm) ? bfloat16_one : bfloat16_zero;
}

static inline uint16_t fclass_bf_h(float32 f, uint32_t imm)
{
    return fclassify_bf(f, imm) ? -1 : 0;
}

static inline uint16_t fclass_bf_z(float32 f, uint32_t imm)
{
    return fclassify_bf(f, imm) ? 1 : 0;
}

static inline uint32_t fclassify_f(float32 f, uint32_t imm)
{
    bool negative = float32_is_neg(f);
    bool positive = !negative;

    if (!(negative && (imm & 0x1)) && !(positive && (imm & 0x2)))
        return false;
    if (float32_is_zero(f) && (imm & 0x4))
        return true;
    if (float32_is_denormal(f) && (imm & 0x8))
        return true;
    if (float32_is_normal(f) && (imm & 0x10))
        return true;
    if (float32_is_infinity(f) && (imm & 0x20))
        return true;
    if (float32_is_any_nan(f)) {
        float_status s = {}; /* for snan_bit_is_one */
        if (float32_is_quiet_nan(f, &s) && (imm & 0x40))
            return true;
        if (!float32_is_quiet_nan(f, &s) && (imm & 0x80))
            return true;
    }
    return false;
}

static inline float32 fclass_f(float32 f, uint32_t imm)
{
    return fclassify_f(f, imm) ? float32_one : float32_zero;
}

static inline uint32_t fclass_f_w(float32 f, uint32_t imm)
{
    return fclassify_f(f, imm) ? -1 : 0;
}

static inline uint32_t fclass_f_z(float32 f, uint32_t imm)
{
    return fclassify_f(f, imm) ? 1 : 0;
}

static inline uint64_t fclassify_d(float64 f, uint32_t imm)
{
    bool negative = float64_is_neg(f);
    bool positive = !negative;

    if (!(negative && (imm & 0x1)) && !(positive && (imm & 0x2)))
        return false;
    if (float64_is_zero(f) && (imm & 0x4))
        return true;
    if (float64_is_denormal(f) && (imm & 0x8))
        return true;
    if (float64_is_normal(f) && (imm & 0x10))
        return true;
    if (float64_is_infinity(f) && (imm & 0x20))
        return true;
    if (float64_is_any_nan(f)) {
        float_status s = {}; /* for snan_bit_is_one */
        if (float64_is_quiet_nan(f, &s) && (imm & 0x40))
            return true;
        if (!float64_is_quiet_nan(f, &s) && (imm & 0x80))
            return true;
    }
    return false;
}

static inline float64 fclass_d(float64 f, uint32_t imm)
{
    return fclassify_d(f, imm) ? float64_one : float64_zero;
}

static inline uint64_t fclass_d_l(float64 f, uint32_t imm)
{
    return fclassify_d(f, imm) ? -1 : 0;
}

static inline uint64_t fclass_d_z(float64 f, uint32_t imm)
{
    return fclassify_d(f, imm) ? 1 : 0;
}

static inline bfloat16 get_normalize_mantissa_bf(const bfloat16 val, const uint8_t imm, float_status *status)
{
    if (bfloat16_is_any_nan(val)) {
        if (bfloat16_is_signaling_nan(val, status))
            float_raise(float_flag_invalid, status);
        return bfloat16_silence_nan(val, status);
    }

    fp_uint16 src, dst;

    src.int_value = val;

    bool zero = !src.parts.exponent && (!src.parts.mantissa || get_flush_inputs_to_zero(status));
    bool inf = src.parts.exponent == 0xFF && !src.parts.mantissa; // XXX - use #define for 0xFF

    // Check for +0 or +Inf
    if (!src.parts.sign && (zero || inf)) {
        dst.parts.sign = 0;
        dst.parts.exponent = BFLOAT_EXP_BIAS;
        dst.parts.mantissa = 0;
        return dst.int_value;
    }

    const uint8_t sign_control = imm & 0xc;

    // If SC[1] is 1, generate a NaN for all negative inputs EXCEPT -0
    if (sign_control >= 0x8 && src.parts.sign && !zero) {
        float_raise(float_flag_invalid, status);
        return bfloat16_default_nan(status);
    }

    // Check for -0 or -Inf
    if (src.parts.sign && (zero || inf)) {
        dst.parts.sign = sign_control & 4 ? 0 : 1;
        dst.parts.exponent = BFLOAT_EXP_BIAS;
        dst.parts.mantissa = 0;
        return dst.int_value;
    }

    dst.int_value = sign_control ? bfloat16_set_sign(src.int_value, 0) : src.int_value;

    bool is_odd; // is unbiased exponent odd?

    // Check for denormals (only need to check exponent since zeros already handled)
    if (!src.parts.exponent) {
        float_raise(float_flag_input_denormal_used, status);
        is_odd = true;
        while (!(dst.parts.mantissa & 0x40)) { // XXX - magic number
            is_odd = !is_odd;
            dst.parts.mantissa <<= 1;
        }
        dst.parts.mantissa <<= 1;
    } else
        is_odd = (dst.parts.exponent - BFLOAT_EXP_BIAS) & 0x1;

    // Checking for exponent response
    const uint8_t signaling_bit = dst.parts.mantissa >> (BFLOAT_MANT_SIZE - 1);
    const uint8_t interv = imm & 0x3;

    switch (interv) {
    case 0x0:
        dst.parts.exponent = BFLOAT_EXP_BIAS;
        break;
    case 0x1:
        dst.parts.exponent = is_odd ? BFLOAT_EXP_BIAS-1 : BFLOAT_EXP_BIAS;
        break;
    case 0x2:
        dst.parts.exponent = BFLOAT_EXP_BIAS - 1;
        break;
    case 0x3:
        dst.parts.exponent = signaling_bit ? BFLOAT_EXP_BIAS-1 : BFLOAT_EXP_BIAS;
        break;
    }
    return dst.int_value;
}

static inline float32 get_normalize_mantissa_f(const float32 val, const uint8_t imm, float_status *status)
{
    if (float32_is_any_nan(val)) {
        if (float32_is_signaling_nan(val, status))
            float_raise(float_flag_invalid, status);
        return float32_silence_nan(val, status);
    }

    fp_uint32 src, dst;

    src.int_value = val;

    bool zero = !src.parts.exponent && (!src.parts.mantissa || get_flush_inputs_to_zero(status));
    bool inf = src.parts.exponent == 0xFF && !src.parts.mantissa; // XXX - use #define for 0xFF

    // Check for +0 or +Inf
    if (!src.parts.sign && (zero || inf)) {
        dst.parts.sign = 0;
        dst.parts.exponent = FLOAT_EXP_BIAS;
        dst.parts.mantissa = 0;
        return dst.int_value;
    }

    const uint8_t sign_control = imm & 0xc;

    // If SC[1] is 1, generate a NaN for all negative inputs EXCEPT -0
    if (sign_control >= 0x8 && src.parts.sign && !zero) {
        float_raise(float_flag_invalid, status);
        return float32_default_nan(status);
    }

    // Check for -0 or -Inf
    if (src.parts.sign && (zero || inf)) {
        dst.parts.sign = sign_control & 4 ? 0 : 1;
        dst.parts.exponent = FLOAT_EXP_BIAS;
        dst.parts.mantissa = 0;
        return dst.int_value;
    }

    dst.fp_value = sign_control ? __builtin_copysignf(src.fp_value, 0.0) : src.fp_value;

    bool is_odd; // is unbiased exponent odd?

    // Check for denormals (only need to check exponent since zeros already handled)
    if (!src.parts.exponent && src.parts.mantissa) {
        float_raise(float_flag_input_denormal_used, status);
        is_odd = true;
        while (!(dst.parts.mantissa & 0x400000)) { // XXX - magic number
            is_odd = !is_odd;
            dst.parts.mantissa <<= 1;
        }
        dst.parts.mantissa <<= 1;
    } else
        is_odd = (dst.parts.exponent - FLOAT_EXP_BIAS) & 0x1;

    // Checking for exponent response
    const uint8_t signaling_bit = dst.parts.mantissa >> (FLOAT_MANT_SIZE - 1);
    const uint8_t interv = imm & 0x3;

    switch (interv) {
    case 0x0:
        dst.parts.exponent = FLOAT_EXP_BIAS;
        break;
    case 0x1:
        dst.parts.exponent = is_odd ? FLOAT_EXP_BIAS-1 : FLOAT_EXP_BIAS;
        break;
    case 0x2:
        dst.parts.exponent = FLOAT_EXP_BIAS - 1;
        break;
    case 0x3:
        dst.parts.exponent = signaling_bit ? FLOAT_EXP_BIAS-1 : FLOAT_EXP_BIAS;
        break;
    }
    return dst.int_value;
}

static inline float64 get_normalize_mantissa_d(const float64 val, const uint8_t imm, float_status *status)
{
    if (float64_is_any_nan(val)) {
        if (float64_is_signaling_nan(val, status))
            float_raise(float_flag_invalid, status);
        return float64_silence_nan(val, status);
    }

    fp_uint64 src, dst;

    src.int_value = val;

    bool zero = !src.parts.exponent && (!src.parts.mantissa || get_flush_inputs_to_zero(status));
    bool inf = src.parts.exponent == 0x7FF && !src.parts.mantissa; // XXX - use #define for 0x7FF

    // Check for +0 or +Inf
    if (!src.parts.sign && (zero || inf)) {
        dst.parts.sign = 0;
        dst.parts.exponent = DOUBLE_EXP_BIAS;
        dst.parts.mantissa = 0;
        return dst.int_value;
    }

    const uint8_t sign_control = imm & 0xc;

    // If SC[1] is 1, generate a NaN for all negative inputs EXCEPT -0
    if (sign_control >= 0x8 && src.parts.sign && !zero) {
        float_raise(float_flag_invalid, status);
        return float64_default_nan(status);
    }

    // Check for -0 or -Inf
    if (src.parts.sign && (zero || inf)) {
        dst.parts.sign = sign_control & 4 ? 0 : 1;
        dst.parts.exponent = DOUBLE_EXP_BIAS;
        dst.parts.mantissa = 0;
        return dst.int_value;
    }

    dst.fp_value = sign_control ? __builtin_copysign(src.fp_value, 0.0) : src.fp_value;

    bool is_odd; // is unbiased exponent odd?

    // Check for denormals (only need to check exponent since zeros already handled)
    if (!src.parts.exponent && src.parts.mantissa) {
        float_raise(float_flag_input_denormal_used, status);
        is_odd = true;
        while (!(dst.parts.mantissa & 0x8000000000000UL)) { // XXX - magic number
            is_odd = !is_odd;
            dst.parts.mantissa <<= 1;
        }
        dst.parts.mantissa <<= 1;
    } else
        is_odd = (dst.parts.exponent - DOUBLE_EXP_BIAS) & 0x1;

    // Checking for exponent response
    const uint8_t signaling_bit = dst.parts.mantissa >> (DOUBLE_MANT_SIZE - 1);
    const uint8_t interv = imm & 0x3;

    switch (interv) {
    case 0x0:
        dst.parts.exponent = DOUBLE_EXP_BIAS;
        break;
    case 0x1:
        dst.parts.exponent = is_odd ? DOUBLE_EXP_BIAS-1 : DOUBLE_EXP_BIAS;
        break;
    case 0x2:
        dst.parts.exponent = DOUBLE_EXP_BIAS-1;
        break;
    case 0x3:
        dst.parts.exponent = signaling_bit ? DOUBLE_EXP_BIAS-1 : DOUBLE_EXP_BIAS;
        break;
    }
    return dst.int_value;
}

static inline bfloat16 do_roundu32_bf(const uint32_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return uint32_to_bfloat16(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const bfloat16 tmp = uint32_to_bfloat16(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline bfloat16 do_roundi32_bf(const int32_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return int32_to_bfloat16(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const bfloat16 tmp = int32_to_bfloat16(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float32 do_roundu32_f(const uint32_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return uint32_to_float32(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float32 tmp = uint32_to_float32(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float32 do_roundi32_f(const int32_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return int32_to_float32(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float32 tmp = int32_to_float32(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float32 do_roundu64_f(const uint64_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return uint64_to_float32(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float32 tmp = uint64_to_float32(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float32 do_roundi64_f(const int64_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return int64_to_float32(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float32 tmp = int64_to_float32(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float64 do_roundu64_d(const uint64_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return uint64_to_float64(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float64 tmp = uint64_to_float64(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float64 do_roundi64_d(const int64_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return int64_to_float64(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float64 tmp = int64_to_float64(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float32 do_roundd_f(const float64 a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return float64_to_float32(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float32 tmp = float64_to_float32(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float16 do_roundf_n(const float32 a, const int rmode, const bool bfloat, float_status *status)
{
    if (rmode == -1)
        return bfloat ? float32_to_bfloat16(a, status) : float32_to_float16(a, true, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float16 tmp = bfloat ? float32_to_bfloat16(a, status) : float32_to_float16(a, true, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline hfloat8 do_roundbf_of(const bfloat16 a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return bfloat16_to_hfloat8(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const hfloat8 tmp = bfloat16_to_hfloat8(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline bfloat8 do_roundbf_og(const bfloat16 a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return bfloat16_to_bfloat8(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const bfloat8 tmp = bfloat16_to_bfloat8(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline hfloat8 do_roundf_of(const float32 a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return float32_to_hfloat8(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const hfloat8 tmp = float32_to_hfloat8(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline bfloat8 do_roundf_og(const float32 a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return float32_to_bfloat8(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const bfloat8 tmp = float32_to_bfloat8(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float16 do_roundu32_n(const uint32_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return uint32_to_float16(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float16 tmp = uint32_to_float16(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline float16 do_roundi32_n(const int32_t a, const int rmode, float_status *status)
{
    if (rmode == -1)
        return int32_to_float16(a, status);
    const int curr_rmode = get_float_rounding_mode(status);
    set_float_rounding_mode(rmode, status);
    const float16 tmp = int32_to_float16(a, status);
    set_float_rounding_mode(curr_rmode, status);
    return tmp;
}

static inline bfloat16 do_roundbf(const uint64_t a, const int rmode, float_status *status, bool suppress_inexact)
{
    float_status local_status = *status;
    if (rmode != -1)
      local_status.float_rounding_mode = rmode;
    local_status.float_exception_flags = 0;

    const float32 tmp = bfloat16_round_to_int(a, &local_status);

    if (suppress_inexact)
      local_status.float_exception_flags &= ~float_flag_inexact;

    float_raise(local_status.float_exception_flags, status);

    return tmp;
}

static inline float32 do_roundf(const uint64_t a, const int rmode, float_status *status, bool suppress_inexact)
{
    float_status local_status = *status;
    if (rmode != -1)
      local_status.float_rounding_mode = rmode;
    local_status.float_exception_flags = 0;

    const float32 tmp = float32_round_to_int(a, &local_status);

    if (suppress_inexact)
      local_status.float_exception_flags &= ~float_flag_inexact;

    float_raise(local_status.float_exception_flags, status);

    return tmp;
}

static inline float64 do_round(const int64_t a, const int rmode, float_status *status, bool suppress_inexact)
{
    float_status local_status = *status;
    if (rmode != -1)
      local_status.float_rounding_mode = rmode;
    local_status.float_exception_flags = 0;

    const float64 tmp = float64_round_to_int(a, &local_status);

    if (suppress_inexact)
      local_status.float_exception_flags &= ~float_flag_inexact;

    float_raise(local_status.float_exception_flags, status);

    return tmp;
}

static inline float64 do_rscale(const int64_t a, const int scale, const int rmode, float_status *status, bool suppress_inexact)
{
    float_status scalb_status = *status;

    set_flush_to_zero(false, &scalb_status);
    set_float_exception_flags(0, &scalb_status);

    float64 scalbn = float64_scalbn(a, scale, &scalb_status);
    int scalb_flags = get_float_exception_flags(&scalb_status);

    if (scalb_flags & float_flag_invalid) { // NaN input
        float_raise(float_flag_invalid, status);
        return scalbn;
    }

    if (scalb_flags & float_flag_input_denormal_used)
        float_raise(float_flag_input_denormal_used, status);

    if (scalb_flags & float_flag_overflow)
        return a;

    if (scalb_flags & float_flag_underflow)
        scalbn = float64_is_neg(a) ? 0x8000000000000001 : 0x0000000000000001;

    float_status round_status = *status;

    if (rmode != -1)
        set_float_rounding_mode(rmode, &round_status);
    set_flush_inputs_to_zero(false, &round_status);
    set_flush_to_zero(false, &round_status);
    float64 tmp_rnd = float64_round_to_int(scalbn, &round_status);

    if (!suppress_inexact) {
        int round_flags = get_float_exception_flags(&round_status);

        if (round_flags & float_flag_inexact)
            float_raise(float_flag_inexact, status);
    }

    scalb_status = *status;
    set_flush_inputs_to_zero(false, &scalb_status);
    float64 res = float64_scalbn(tmp_rnd, -scale, &scalb_status);

    return res;
}

static inline float32 do_rscalef(const uint32_t a, const int scale, const int rmode, float_status *status, bool suppress_inexact)
{
    float_status scalb_status = *status;

    set_flush_to_zero(false, &scalb_status);
    set_float_exception_flags(0, &scalb_status);

    float32 scalbn = float32_scalbn(a, scale, &scalb_status);
    int scalb_flags = get_float_exception_flags(&scalb_status);

    if (scalb_flags & float_flag_invalid) { // NaN input
        float_raise(float_flag_invalid, status);
        return scalbn;
    }

    if (scalb_flags & float_flag_input_denormal_used)
        float_raise(float_flag_input_denormal_used, status);

    if (scalb_flags & float_flag_overflow)
        return a;

    if (scalb_flags & float_flag_underflow)
        scalbn = float32_is_neg(a) ? 0x80000001 : 0x00000001;

    float_status round_status = *status;

    if (rmode != -1)
        set_float_rounding_mode(rmode, &round_status);
    set_flush_inputs_to_zero(false, &round_status);
    set_flush_to_zero(false, &round_status);
    float32 tmp_rnd = float32_round_to_int(scalbn, &round_status);

    if (!suppress_inexact) {
        int round_flags = get_float_exception_flags(&round_status);

        if (round_flags & float_flag_inexact)
            float_raise(float_flag_inexact, status);
    }

    scalb_status = *status;
    set_flush_inputs_to_zero(false, &scalb_status);
    float32 res = float32_scalbn(tmp_rnd, -scale, &scalb_status);

    return res;
}

static inline bfloat16 do_rscalebf(const uint16_t a, const int scale, const int rmode, float_status *status, bool suppress_inexact)
{
    float_status scalb_status = *status;

    set_flush_to_zero(false, &scalb_status);
    set_float_exception_flags(0, &scalb_status);

    bfloat16 scalbn = bfloat16_scalbn(a, scale, &scalb_status);
    int scalb_flags = get_float_exception_flags(&scalb_status);

    if (scalb_flags & float_flag_invalid) { // NaN input
        float_raise(float_flag_invalid, status);
        return scalbn;
    }

    if (scalb_flags & float_flag_input_denormal_used)
        float_raise(float_flag_input_denormal_used, status);

    if (scalb_flags & float_flag_overflow)
        return a;

    if (scalb_flags & float_flag_underflow)
        scalbn = bfloat16_is_neg(a) ? 0x8001 : 0x0001;

    float_status round_status = *status;

    if (rmode != -1)
        set_float_rounding_mode(rmode, &round_status);
    set_flush_inputs_to_zero(false, &round_status);
    set_flush_to_zero(false, &round_status);
    bfloat16 tmp_rnd = bfloat16_round_to_int(scalbn, &round_status);

    if (!suppress_inexact) {
        int round_flags = get_float_exception_flags(&round_status);

        if (round_flags & float_flag_inexact)
            float_raise(float_flag_inexact, status);
    }

    scalb_status = *status;
    set_flush_inputs_to_zero(false, &scalb_status);
    bfloat16 res = bfloat16_scalbn(tmp_rnd, -scale, &scalb_status);

    return res;
}

static inline float64 do_reduce(const int64_t a, const int32_t scale, const int rmode, float_status *status, bool suppress_inexact)
{
    if (float64_is_any_nan(a)) {
        if (float64_is_signaling_nan(a, status))
            float_raise(float_flag_invalid, status);
        return float64_silence_nan(a, status);
    }

    if (float64_is_infinity(a))
        return float64_zero;

    float_status scalb_status = *status;

    set_flush_to_zero(false, &scalb_status);
    set_float_exception_flags(0, &scalb_status);

    float64 tmp_mul = float64_scalbn(a, scale, &scalb_status);
    int scalb_flags = get_float_exception_flags(&scalb_status);

    if (scalb_flags & float_flag_input_denormal_used)
        float_raise(float_flag_input_denormal_used, status);

    if (scalb_flags & float_flag_overflow)
        return rmode == float_round_down ? float64_set_sign(float64_zero, 1) : float64_zero;

    if (scalb_flags & float_flag_underflow)
        tmp_mul = float64_is_neg(a) ? 0x8000000000000001 : 0x0000000000000001;

    float_status round_status = *status;

    if (rmode != -1)
        set_float_rounding_mode(rmode, &round_status);
    set_flush_inputs_to_zero(false, &round_status);
    set_flush_to_zero(false, &round_status);
    float64 tmp_rnd = float64_round_to_int(tmp_mul, &round_status);
    float64 tmp_integer = float64_scalbn(tmp_rnd, -scale, &scalb_status);

    round_status = *status;
    if (rmode != -1)
        set_float_rounding_mode(rmode, &round_status);
    set_float_exception_flags(0, &round_status);
    float64 res = float64_sub(a, tmp_integer, &round_status);
    int res_flags = get_float_exception_flags(&round_status);

    if (res_flags & float_flag_output_denormal_flushed)
        if (suppress_inexact)
            float_raise(float_flag_underflow, status);
        else
            float_raise(float_flag_output_denormal_flushed, status);
    else if (!suppress_inexact && res_flags & float_flag_inexact)
        float_raise(float_flag_inexact, status);

    return res;
}

static inline float32 do_reducef(const uint32_t a, const int scale, const int rmode, float_status *status, bool suppress_inexact)
{
    if (float32_is_any_nan(a)) {
        if (float32_is_signaling_nan(a, status))
            float_raise(float_flag_invalid, status);
        return float32_silence_nan(a, status);
    }

    if (float32_is_infinity(a))
        return float32_zero;

    float_status scalb_status = *status;

    set_flush_to_zero(false, &scalb_status);
    set_float_exception_flags(0, &scalb_status);

    float32 tmp_mul = float32_scalbn(a, scale, &scalb_status);
    int scalb_flags = get_float_exception_flags(&scalb_status);

    if (scalb_flags & float_flag_input_denormal_used)
        float_raise(float_flag_input_denormal_used, status);

    if (scalb_flags & float_flag_overflow)
        return rmode == float_round_down ? float32_set_sign(float32_zero, 1) : float32_zero;

    if (scalb_flags & float_flag_underflow)
        tmp_mul = float32_is_neg(a) ? 0x80000001 : 0x00000001;

    float_status round_status = *status;

    if (rmode != -1)
        set_float_rounding_mode(rmode, &round_status);
    set_flush_inputs_to_zero(false, &round_status);
    set_flush_to_zero(false, &round_status);
    float32 tmp_rnd = float32_round_to_int(tmp_mul, &round_status);
    float32 tmp_integer = float32_scalbn(tmp_rnd, -scale, &scalb_status);

    round_status = *status;
    if (rmode != -1)
        set_float_rounding_mode(rmode, &round_status);
    set_float_exception_flags(0, &round_status);
    float32 res = float32_sub(a, tmp_integer, &round_status);
    int res_flags = get_float_exception_flags(&round_status);

    if (res_flags & float_flag_output_denormal_flushed)
        if (suppress_inexact)
            float_raise(float_flag_underflow, status);
        else
            float_raise(float_flag_output_denormal_flushed, status);
    else if (!suppress_inexact && res_flags & float_flag_inexact)
        float_raise(float_flag_inexact, status);

    return res;
}

// XXX - Progably better to have a real do_reducebf rather than leveraging do_reduce
static inline bfloat16 do_reducebf(const uint16_t a, const int scale, const int rmode, float_status *status, bool suppress_inexact)
{
    float64 f64 = bfloat16_to_float64(a, status);
    float64 r64 = do_reduce(f64, scale, rmode, status, suppress_inexact);
    float_status cvt_status = *status;

    if (rmode != -1)
        set_float_rounding_mode(rmode, &cvt_status);

    bfloat16 r = float64_to_bfloat16(r64, &cvt_status);
    int cvt_flags = get_float_exception_flags(&cvt_status);

    if (cvt_flags & float_flag_output_denormal_flushed)
        if (suppress_inexact)
            float_raise(float_flag_underflow, status);
        else
            float_raise(float_flag_output_denormal_flushed, status);
    else if (!suppress_inexact && cvt_flags & float_flag_inexact)
        float_raise(float_flag_inexact, status);
    return r;
}

/*
 * Like floatN_squash_input_denormal(), but when the denormal is kept
 * (inputs are not flushed) report float_flag_input_denormal_used: the FCSR
 * denormal-input flag covers the raw-bits consumers below, which never go
 * through canonicalize.
 */
static inline bfloat16 tachyum_bfloat16_squash_input_denormal(bfloat16 a,
                                                              float_status *s)
{
    if (bfloat16_is_denormal(a) && !s->flush_inputs_to_zero) {
        float_raise(float_flag_input_denormal_used, s);
    }
    return bfloat16_squash_input_denormal(a, s);
}

static inline float32 tachyum_float32_squash_input_denormal(float32 a,
                                                            float_status *s)
{
    if (float32_is_denormal(a) && !s->flush_inputs_to_zero) {
        float_raise(float_flag_input_denormal_used, s);
    }
    return float32_squash_input_denormal(a, s);
}

static inline float64 tachyum_float64_squash_input_denormal(float64 a,
                                                            float_status *s)
{
    if (float64_is_denormal(a) && !s->flush_inputs_to_zero) {
        float_raise(float_flag_input_denormal_used, s);
    }
    return float64_squash_input_denormal(a, s);
}

static inline bfloat16 do_getexp_bf(uint16_t a, float_status *status)
{
    if (bfloat16_is_any_nan(a)) {
        if (bfloat16_is_signaling_nan(a, status))
            float_raise(float_flag_invalid, status);
        return bfloat16_silence_nan(a, status);
    }

    a = tachyum_bfloat16_squash_input_denormal(a, status);

    if (bfloat16_is_zero(a))
        return bfloat16_set_sign(bfloat16_infinity, 1);

    if (bfloat16_is_infinity(a))
        return bfloat16_infinity;

    fp_uint16 src;
    fp_uint32 dst;

    src.int_value = a;
    if (src.parts.exponent)
        dst.fp_value = (int)src.parts.exponent - BFLOAT_EXP_BIAS;
    else { // subnormal
        int nlz = __builtin_clz(src.parts.mantissa) - (UINT_WIDTH - BFLOAT_MANT_SIZE);
        dst.fp_value = - nlz - BFLOAT_EXP_BIAS;
    }
    return float32_to_bfloat16(dst.int_value, status);
}

static inline float32 do_getexp_f(uint32_t a, float_status *status)
{
    if (float32_is_any_nan(a)) {
        if (float32_is_signaling_nan(a, status))
            float_raise(float_flag_invalid, status);
        return float32_silence_nan(a, status);
    }

    a = tachyum_float32_squash_input_denormal(a, status);

    if (float32_is_zero(a))
        return float32_set_sign(float32_infinity, 1);

    if (float32_is_infinity(a))
        return float32_infinity;

    fp_uint32 src, dst;

    src.int_value = a;
    if (src.parts.exponent)
        dst.fp_value = (int)src.parts.exponent - FLOAT_EXP_BIAS;
    else { // subnormal
        int nlz = __builtin_clz(src.parts.mantissa) - (UINT_WIDTH - FLOAT_MANT_SIZE);
        dst.fp_value = - nlz - FLOAT_EXP_BIAS;
    }
    return dst.int_value;
}

static inline float64 do_getexp_d(uint64_t a, float_status *status)
{
    if (float64_is_any_nan(a)) {
        if (float64_is_signaling_nan(a, status))
            float_raise(float_flag_invalid, status);
        return float64_silence_nan(a, status);
    }

    a = tachyum_float64_squash_input_denormal(a, status);

    if (float64_is_zero(a))
        return float64_set_sign(float64_infinity, 1);

    if (float64_is_infinity(a))
        return float64_infinity;

    fp_uint64 src, dst;

    src.int_value = a;
    if (src.parts.exponent)
        dst.fp_value = (int)src.parts.exponent - DOUBLE_EXP_BIAS;
    else { // subnormal
        int nlz = __builtin_clzl(src.parts.mantissa) - (ULONG_WIDTH - DOUBLE_MANT_SIZE);
        dst.fp_value = - nlz - DOUBLE_EXP_BIAS;
    }
    return dst.int_value;
}

static inline uint16_t do_fxma_bf(uint16_t frs1, uint16_t frs2,
                                 uint16_t frs3, uint16_t frs4,
                                 uint16_t frs5,
                                 bool is_neg, bool is_sub, float_status *status)
{
    uint16_t ret = bfloat16_mul(frs1, frs2, status);
    uint16_t ret1 = bfloat16_mul(frs3, frs4, status);
    if (is_neg) {
        ret = bfloat16_chs(ret);
        ret1 = bfloat16_chs(ret1);
    }
    ret = bfloat16_sub(ret, ret1, status);
    if (is_sub)
        ret = bfloat16_sub(ret, frs5, status);
    else
        ret = bfloat16_add(ret, frs5, status);
    return ret;
}

static inline uint32_t do_fxma_f(uint32_t frs1, uint32_t frs2,
                                 uint32_t frs3, uint32_t frs4,
                                 uint32_t frs5,
                                 bool is_neg, bool is_sub, float_status *status)
{
    uint32_t ret = float32_mul(frs1, frs2, status);
    uint32_t ret1 = float32_mul(frs3, frs4, status);
    if (is_neg) {
        ret = float32_chs(ret);
        ret1 = float32_chs(ret1);
    }
    ret = float32_sub(ret, ret1, status);
    if (is_sub)
        ret = float32_sub(ret, frs5, status);
    else
        ret = float32_add(ret, frs5, status);
    return ret;
}

static inline uint64_t do_fxma_d(uint64_t frs1, uint64_t frs2,
                                 uint64_t frs3, uint64_t frs4,
                                 uint64_t frs5,
                                 bool is_neg, bool is_sub, float_status *status)
{
    uint64_t ret = float64_mul(frs1, frs2, status);
    uint64_t ret1 = float64_mul(frs3, frs4, status);
    if (is_neg) {
        ret = float64_chs(ret);
        ret1 = float64_chs(ret1);
    }
    ret = float64_sub(ret, ret1, status);
    if (is_sub)
        ret = float64_sub(ret, frs5, status);
    else
        ret = float64_add(ret, frs5, status);
    return ret;
}

static inline uint16_t do_fxmul_bf(uint16_t frs1, uint16_t frs2,
                                  uint16_t frs3, uint16_t frs4,
                                  bool is_sub, float_status *status)
{
    uint16_t ret = bfloat16_mul(frs1, frs2, status);
    uint16_t ret1 = bfloat16_mul(frs3, frs4, status);
    if (is_sub)
        ret = bfloat16_sub(ret, ret1, status);
    else
        ret = bfloat16_add(ret, ret1, status);
    return ret;
}

static inline uint32_t do_fxmul_f(uint32_t frs1, uint32_t frs2,
                                  uint32_t frs3, uint32_t frs4,
                                  bool is_sub, float_status *status)
{
    uint32_t ret = float32_mul(frs1, frs2, status);
    uint32_t ret1 = float32_mul(frs3, frs4, status);
    if (is_sub)
        ret = float32_sub(ret, ret1, status);
    else
        ret = float32_add(ret, ret1, status);
    return ret;
}

static inline uint64_t do_fxmul_d(uint64_t frs1, uint64_t frs2,
                                  uint64_t frs3, uint64_t frs4,
                                  bool is_sub, float_status *status)
{
    uint64_t ret = float64_mul(frs1, frs2, status);
    uint64_t ret1 = float64_mul(frs3, frs4, status);
    if (is_sub)
        ret = float64_sub(ret, ret1, status);
    else
        ret = float64_add(ret, ret1, status);
    return ret;
}

#define LOG2_NUMBER_OF_INTERVALS 6
#define SIZE_OF_DELTA_X 9
#define SIZE_OF_OFFSET 18

#define INDEX_MASK  ((1 << LOG2_NUMBER_OF_INTERVALS) - 1)
#define DELTA_MASK  ((1 << SIZE_OF_DELTA_X) - 1)
#define OFFSET_MASK ((1 << SIZE_OF_OFFSET) - 1)

typedef struct {
    uint32_t offset, slope;
} approx_table;

static inline uint32_t do_approx_common(approx_table *table, uint32_t index, uint32_t delta)
{
    uint32_t offset = table[index].offset;
    uint32_t slope  = table[index].slope;

    uint32_t z = (offset - ((delta * slope) >> LOG2_NUMBER_OF_INTERVALS)) << 1;
    return z & OFFSET_MASK;
}

static inline uint32_t do_approx_common2(approx_table *table, uint32_t index, uint32_t delta)
{
    uint32_t offset = table[index].offset;
    uint32_t slope  = table[index].slope;

    uint32_t z = offset + ((delta * slope) >> LOG2_NUMBER_OF_INTERVALS);
    return z & OFFSET_MASK;
}

static approx_table recip_table[1 << LOG2_NUMBER_OF_INTERVALS] = {
    {0x3fff2, 0x1f8}, {0x3f032, 0x1e8}, {0x3e0ec, 0x1da}, {0x3d21a, 0x1cc},
    {0x3c3b8, 0x1be}, {0x3b5c1, 0x1b2}, {0x3a830, 0x1a5}, {0x39b01, 0x19a},
    {0x38e2f, 0x18f}, {0x381b7, 0x184}, {0x37596, 0x179}, {0x369c7, 0x16f},
    {0x35e48, 0x166}, {0x35316, 0x15d}, {0x3482d, 0x154}, {0x33d8a, 0x14b},
    {0x3332c, 0x143}, {0x3290f, 0x13b}, {0x31f31, 0x134}, {0x31591, 0x12c},
    {0x30c2a, 0x125}, {0x302fd, 0x11e}, {0x2fa06, 0x118}, {0x2f144, 0x111},
    {0x2e8b5, 0x10b}, {0x2e057, 0x105}, {0x2d828, 0x100}, {0x2d028, 0x0fa},
    {0x2c854, 0x0f5}, {0x2c0ab, 0x0ef}, {0x2b92c, 0x0ea}, {0x2b1d6, 0x0e5},
    {0x2aaa6, 0x0e1}, {0x2a39d, 0x0dc}, {0x29cb8, 0x0d8}, {0x295f7, 0x0d3},
    {0x28f58, 0x0cf}, {0x288db, 0x0cb}, {0x2827f, 0x0c7}, {0x27c42, 0x0c3},
    {0x27624, 0x0c0}, {0x27023, 0x0bc}, {0x26a40, 0x0b8}, {0x26479, 0x0b5},
    {0x25ecd, 0x0b2}, {0x2593c, 0x0ae}, {0x253c5, 0x0ab}, {0x24e67, 0x0a8},
    {0x24922, 0x0a5}, {0x243f4, 0x0a2}, {0x23ede, 0x09f}, {0x239de, 0x09d},
    {0x234f4, 0x09a}, {0x23020, 0x097}, {0x22b61, 0x095}, {0x226b6, 0x092},
    {0x22220, 0x090}, {0x21d9c, 0x08e}, {0x2192c, 0x08b}, {0x214ce, 0x089},
    {0x21082, 0x087}, {0x20c47, 0x085}, {0x2081e, 0x083}, {0x20406, 0x081}
};

// XXX - Should frs1 be uint32_t?  Should return type be uint32_t?
static inline
uint64_t recip_f(uint64_t frs1, float_status *fp_status)
{
    frs1 = tachyum_float32_squash_input_denormal(frs1, fp_status);

    if (float32_is_infinity(frs1) || float32_is_zero(frs1) || float32_is_any_nan(frs1))
        return float32_div(float32_one, frs1, fp_status);

    fp_uint32 x, y;

    x.int_value = frs1;

    uint32_t m = x.parts.mantissa;
    uint32_t index = m >> (FLOAT_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
    uint32_t delta = (m >> (FLOAT_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;
    uint32_t r = do_approx_common(recip_table, index, delta);

    y.parts.sign     = x.parts.sign;
    if (!x.parts.exponent &&
        (!(m >> (FLOAT_MANT_SIZE - 2)) ||
         (!(m >> (FLOAT_MANT_SIZE - 1)) &&
          __builtin_popcount(m) == 1))) { // Overflow
        FloatRoundMode rm = get_float_rounding_mode(fp_status);

        if (rm == float_round_nearest_even ||
            (rm == float_round_up   && !x.parts.sign) ||
            (rm == float_round_down &&  x.parts.sign)) { // Return an Infinity
            y.parts.exponent = 0xFF;
            y.parts.mantissa = 0;
        } else { // Return the largest magnitude number
            y.parts.exponent = 0xFE;
            y.parts.mantissa = 0x7FFFFF;
        }
        float_raise(float_flag_overflow | float_flag_inexact, fp_status);
    } else if (!x.parts.exponent && !(m >> (FLOAT_MANT_SIZE - 1))) {
        index = m >> (FLOAT_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS - 2) & INDEX_MASK;
        delta = (m >> (FLOAT_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS - 2)) & DELTA_MASK;
        r = do_approx_common(recip_table, index, delta);
        y.parts.exponent = FLOAT_EXP_BIAS*2;
        y.parts.mantissa = r << (FLOAT_MANT_SIZE - SIZE_OF_OFFSET);
        float_raise(float_flag_inexact, fp_status);
    } else if (!x.parts.exponent) {
        y.parts.exponent = FLOAT_EXP_BIAS*2 - 1;
        if (m == (1 << (FLOAT_MANT_SIZE - 1))) { // Exactly 2^-127
            y.parts.exponent++;
            y.parts.mantissa = 0;
            return y.int_value;
        }
        index = m >> (FLOAT_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS - 1) & INDEX_MASK;
        delta = (m >> (FLOAT_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS - 1)) & DELTA_MASK;
        r = do_approx_common(recip_table, index, delta);
        y.parts.mantissa = r << (FLOAT_MANT_SIZE - SIZE_OF_OFFSET);
        float_raise(float_flag_inexact, fp_status);
    } else if (x.parts.exponent == FLOAT_EXP_BIAS*2-1) {
        y.parts.exponent = 0;
        if (m) { // Underflow
            y.parts.mantissa = get_flush_to_zero(fp_status)
                ? 0
                : ((r << (FLOAT_MANT_SIZE - SIZE_OF_OFFSET)) >> 1) | 0x400000;
            float_raise(float_flag_underflow | float_flag_inexact, fp_status);
        } else { // Exactly 2^126
            y.parts.exponent++;
            y.parts.mantissa = 0;
            return y.int_value;
        }
    } else if (x.parts.exponent == FLOAT_EXP_BIAS*2) {
        y.parts.exponent = 0;
        if (m) { // Underflow
            y.parts.mantissa = get_flush_to_zero(fp_status)
                ? 0
                : (((r << (FLOAT_MANT_SIZE - SIZE_OF_OFFSET)) >> 1) | 0x400000) >> 1;
            float_raise(float_flag_underflow | float_flag_inexact, fp_status);
        } else { // Exactly 2^127
            if (get_flush_to_zero(fp_status)) {
                float_raise(float_flag_underflow | float_flag_inexact, fp_status);
                y.parts.mantissa = 0;
            } else
                y.parts.mantissa = 1 << (FLOAT_MANT_SIZE - 1);
            return y.int_value;
        }
    } else {
        y.parts.exponent = FLOAT_EXP_BIAS*2 - 1 - x.parts.exponent;
        if (m) {
            y.parts.mantissa = r << (FLOAT_MANT_SIZE - SIZE_OF_OFFSET);
            float_raise(float_flag_inexact, fp_status);
        } else {
            y.parts.mantissa = 0;
            y.parts.exponent++;
        }
    }

    return y.int_value;
}

static inline
uint64_t recip_d(uint64_t frs1, float_status *fp_status)
{
    frs1 = tachyum_float64_squash_input_denormal(frs1, fp_status);

    if (float64_is_infinity(frs1) || float64_is_zero(frs1) || float64_is_any_nan(frs1))
        return float64_div(float64_one, frs1, fp_status);

    fp_uint64 x, y;

    x.int_value = frs1;

    uint64_t m = x.parts.mantissa;
    uint32_t index = m >> (DOUBLE_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
    uint32_t delta = (m >> (DOUBLE_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;
    uint64_t r = do_approx_common(recip_table, index, delta);

    y.parts.sign     = x.parts.sign;

    if (!x.parts.exponent &&
        (!(m >> (DOUBLE_MANT_SIZE - 2)) ||
         (!(m >> (DOUBLE_MANT_SIZE - 1)) &&
          __builtin_popcountl(m) == 1))) { // Overflow
        FloatRoundMode rm = get_float_rounding_mode(fp_status);

        if (rm == float_round_nearest_even ||
            (rm == float_round_up   && !x.parts.sign) ||
            (rm == float_round_down &&  x.parts.sign)) { // Return an Infinity
            y.parts.exponent = 0x7FF;
            y.parts.mantissa = 0;
        } else { // Return the largest magnitude number
            y.parts.exponent = 0x7FE;
            y.parts.mantissa = 0xFFFFFFFFFFFFFUL;
        }
        float_raise(float_flag_overflow | float_flag_inexact, fp_status);
    } else if (!x.parts.exponent && !(m >> (DOUBLE_MANT_SIZE - 1))) {
        index = m >> (DOUBLE_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS - 2) & INDEX_MASK;
        delta = (m >> (DOUBLE_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS - 2)) & DELTA_MASK;
        r = do_approx_common(recip_table, index, delta);
        y.parts.exponent = DOUBLE_EXP_BIAS*2;
        y.parts.mantissa = r << (DOUBLE_MANT_SIZE - SIZE_OF_OFFSET);
        float_raise(float_flag_inexact, fp_status);
    } else if (!x.parts.exponent) {
        y.parts.exponent = DOUBLE_EXP_BIAS*2 - 1;
        if (m == (1UL << (DOUBLE_MANT_SIZE - 1))) { // Exactly 2^-1023
            y.parts.exponent++;
            y.parts.mantissa = 0;
            return y.int_value;
        }
        index = m >> (DOUBLE_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS - 1) & INDEX_MASK;
        delta = (m >> (DOUBLE_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS - 1)) & DELTA_MASK;
        r = do_approx_common(recip_table, index, delta);
        y.parts.mantissa = r << (DOUBLE_MANT_SIZE - SIZE_OF_OFFSET);
        float_raise(float_flag_inexact, fp_status);
    } else if (x.parts.exponent == DOUBLE_EXP_BIAS*2-1) {
        y.parts.exponent = 0;
        if (m) { // Underflow
            y.parts.mantissa = get_flush_to_zero(fp_status)
                ? 0
                : ((r << (DOUBLE_MANT_SIZE - SIZE_OF_OFFSET)) >> 1) | 0x8000000000000UL;
            float_raise(float_flag_underflow | float_flag_inexact, fp_status);
        } else { // Exactly 2^1022
            y.parts.exponent++;
            y.parts.mantissa = 0;
            return y.int_value;
        }
    } else if (x.parts.exponent == DOUBLE_EXP_BIAS*2) {
        y.parts.exponent = 0;
        if (m) { // Underflow
            y.parts.mantissa = get_flush_to_zero(fp_status)
                ? 0
                : (((r << (DOUBLE_MANT_SIZE - SIZE_OF_OFFSET)) >> 1) | 0x8000000000000UL) >> 1;
            float_raise(float_flag_underflow | float_flag_inexact, fp_status);
        } else { // Exactly 2^1023
            if (get_flush_to_zero(fp_status)) {
                float_raise(float_flag_underflow | float_flag_inexact, fp_status);
                y.parts.mantissa = 0;
            } else
                y.parts.mantissa = 1UL << (DOUBLE_MANT_SIZE - 1);
            return y.int_value;
        }
    } else {
        y.parts.exponent = DOUBLE_EXP_BIAS*2 - 1 - x.parts.exponent;
        if (m) {
            y.parts.mantissa = r << (DOUBLE_MANT_SIZE - SIZE_OF_OFFSET);
            float_raise(float_flag_inexact, fp_status);
        } else {
            y.parts.mantissa = 0;
            y.parts.exponent++;
        }
    }

    return y.int_value;
}

static inline
uint64_t recip_bf(uint64_t frs1, float_status *fp_status)
{
    float_status dummy = *fp_status; // We don't want spurious FTZ when converting to F32
    set_flush_to_zero(false, &dummy);
    float32 val = bfloat16_to_float32(frs1, &dummy);
    // Preserve Invalid flag
    if (get_float_exception_flags(&dummy) & float_flag_invalid)
        set_float_exception_flags(float_flag_invalid, fp_status);

    float32 res = recip_f(val, fp_status);

    dummy = *fp_status; // We don't want spurious denormal when converting to BF16
    set_flush_inputs_to_zero(false, &dummy);

    return float32_to_bfloat16(res, &dummy);
}

static approx_table rsqrt_even_table[1 << LOG2_NUMBER_OF_INTERVALS] = {
    {0x3fffd, 0x0fd}, {0x3f814, 0x0f7}, {0x3f05a, 0x0f1}, {0x3e8cd, 0x0ec},
    {0x3e16a, 0x0e7}, {0x3da30, 0x0e2}, {0x3d31f, 0x0dd}, {0x3cc33, 0x0d8},
    {0x3c56d, 0x0d4}, {0x3beca, 0x0d0}, {0x3b84a, 0x0cb}, {0x3b1ec, 0x0c7},
    {0x3abad, 0x0c3}, {0x3a58e, 0x0c0}, {0x39f8d, 0x0bc}, {0x399aa, 0x0b8},
    {0x393e3, 0x0b5}, {0x38e37, 0x0b2}, {0x388a6, 0x0ae}, {0x3832e, 0x0ab},
    {0x37dd0, 0x0a8}, {0x3788a, 0x0a5}, {0x3735c, 0x0a2}, {0x36e44, 0x0a0},
    {0x36943, 0x09d}, {0x36458, 0x09a}, {0x35f81, 0x098}, {0x35ac0, 0x095},
    {0x35612, 0x093}, {0x35177, 0x090}, {0x34cef, 0x08e}, {0x3487a, 0x08c},
    {0x34416, 0x08a}, {0x33fc4, 0x088}, {0x33b83, 0x086}, {0x33752, 0x084},
    {0x33332, 0x082}, {0x32f21, 0x080}, {0x32b20, 0x07e}, {0x3272d, 0x07c},
    {0x32349, 0x07a}, {0x31f74, 0x078}, {0x31bac, 0x077}, {0x317f2, 0x075},
    {0x31445, 0x073}, {0x310a5, 0x072}, {0x30d12, 0x070}, {0x3098c, 0x06f},
    {0x30611, 0x06d}, {0x302a2, 0x06c}, {0x2ff3f, 0x06a}, {0x2fbe7, 0x069},
    {0x2f89b, 0x068}, {0x2f559, 0x066}, {0x2f221, 0x065}, {0x2eef4, 0x064},
    {0x2ebd2, 0x063}, {0x2e8b9, 0x061}, {0x2e5aa, 0x060}, {0x2e2a5, 0x05f},
    {0x2dfa9, 0x05e}, {0x2dcb6, 0x05d}, {0x2d9cc, 0x05c}, {0x2d6eb, 0x05b}
};

static approx_table rsqrt_odd_table[1 << LOG2_NUMBER_OF_INTERVALS] = {
    {0x2d411, 0x0b2}, {0x2ce7a, 0x0ae}, {0x2c903, 0x0aa}, {0x2c3ac, 0x0a7},
    {0x2be73, 0x0a3}, {0x2b957, 0x09f}, {0x2b458, 0x09c}, {0x2af73, 0x099},
    {0x2aaa9, 0x096}, {0x2a5f8, 0x093}, {0x2a15f, 0x090}, {0x29cde, 0x08d},
    {0x29874, 0x08a}, {0x29420, 0x087}, {0x28fe1, 0x085}, {0x28bb7, 0x082},
    {0x287a1, 0x080}, {0x2839e, 0x07d}, {0x27fae, 0x07b}, {0x27bd1, 0x079},
    {0x27805, 0x077}, {0x2744b, 0x075}, {0x270a1, 0x073}, {0x26d07, 0x071},
    {0x2697d, 0x06f}, {0x26603, 0x06d}, {0x26297, 0x06b}, {0x25f3a, 0x069},
    {0x25beb, 0x068}, {0x258a9, 0x066}, {0x25575, 0x064}, {0x2524e, 0x063},
    {0x24f34, 0x061}, {0x24c25, 0x060}, {0x24923, 0x05e}, {0x2462d, 0x05d},
    {0x24342, 0x05b}, {0x24062, 0x05a}, {0x23d8d, 0x059}, {0x23ac2, 0x058},
    {0x23802, 0x056}, {0x2354c, 0x055}, {0x232a0, 0x054}, {0x22ffd, 0x053},
    {0x22d64, 0x052}, {0x22ad4, 0x050}, {0x2284d, 0x04f}, {0x225cf, 0x04e},
    {0x22359, 0x04d}, {0x220eb, 0x04c}, {0x21e86, 0x04b}, {0x21c29, 0x04a},
    {0x219d4, 0x049}, {0x21786, 0x048}, {0x21540, 0x047}, {0x21301, 0x046},
    {0x210ca, 0x046}, {0x20e99, 0x045}, {0x20c6f, 0x044}, {0x20a4d, 0x043},
    {0x20830, 0x042}, {0x2061b, 0x041}, {0x2040b, 0x041}, {0x20202, 0x040}
};

#define IS_ZERO(f, sz, s) (float##sz##_is_zero(f) || \
                           (float##sz##_is_denormal(f) && get_flush_inputs_to_zero(s)))

// XXX - Should frs1 be uint32_t?  Should return type be uint32_t?
static inline
uint64_t rsqrt_f(uint64_t frs1, float_status *fp_status)
{
    // XXX - Are the uses of the softfloat functions (e.g., float32_add and float_raise) correct?
    if (float32_is_any_nan(frs1))
        return float32_add(frs1, float32_zero, fp_status); // XXX - Is this the best choice?

    if (float32_is_neg(frs1) && !IS_ZERO(frs1, 32, fp_status)) {
        float_raise(float_flag_invalid, fp_status);
        return float32_default_nan(fp_status);
    }

    frs1 = tachyum_float32_squash_input_denormal(frs1, fp_status);

    if (float32_is_infinity(frs1) || float32_is_zero(frs1))
        return float32_div(float32_one, frs1, fp_status);

    fp_uint32 x, y;

    x.int_value = frs1;
    y.parts.sign = 0;

    uint32_t m = x.parts.mantissa;
    uint64_t r;
    uint32_t index, delta;

    if (x.parts.exponent) {
        index = m >> (FLOAT_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
        delta = (m >> (FLOAT_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;

        if (x.parts.exponent & 1) { // even exponent
            y.parts.exponent = (FLOAT_EXP_BIAS*3 - x.parts.exponent) / 2 - 1;
            if (m)
                r = do_approx_common(rsqrt_even_table, index, delta);
            else {
                y.parts.mantissa = 0;
                y.parts.exponent++;
                return y.int_value;
            }
        } else {                    // odd exponent
            y.parts.exponent = (FLOAT_EXP_BIAS*3 + 1 - x.parts.exponent) / 2 - 1;
            if (m)
                r = do_approx_common(rsqrt_odd_table, index, delta);
            else {
                switch (get_float_rounding_mode(fp_status)) {
                case float_round_down:
                case float_round_to_zero:
                case float_round_nearest_even:
                    y.parts.mantissa = 0x3504f3;
                    break;
                case float_round_up:
                    y.parts.mantissa = 0x3504f4;
                    break;
                default: g_assert_not_reached();
                }
                float_raise(float_flag_inexact, fp_status);
                return y.int_value;
            }
        }
    } else { // subnormal
        unsigned nlz = __builtin_clz(m) - (UINT_WIDTH - FLOAT_MANT_SIZE);

        m = (m << (nlz+1)) & FLOAT_MANT_MASK;
        index = m >> (FLOAT_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
        delta = (m >> (FLOAT_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;

        if (nlz & 1) { // even exponent
            y.parts.exponent = (FLOAT_EXP_BIAS*3 + nlz) / 2 - 1;
            if (m)
                r = do_approx_common(rsqrt_even_table, index, delta);
            else {
                y.parts.mantissa = 0;
                y.parts.exponent++;
                return y.int_value;
            }
        } else {       // odd exponent
            y.parts.exponent = (FLOAT_EXP_BIAS*3 + nlz + 1) / 2 - 1;
            if (m)
                r = do_approx_common(rsqrt_odd_table, index, delta);
            else {
                switch (get_float_rounding_mode(fp_status)) {
                case float_round_down:
                case float_round_to_zero:
                case float_round_nearest_even:
                    y.parts.mantissa = 0x3504f3;
                    break;
                case float_round_up:
                    y.parts.mantissa = 0x3504f4;
                    break;
                default: g_assert_not_reached();
                }
                float_raise(float_flag_inexact, fp_status);
                return y.int_value;
            }
        }
    }

    y.parts.mantissa = r << (FLOAT_MANT_SIZE - SIZE_OF_OFFSET);
    float_raise(float_flag_inexact, fp_status);
    return y.int_value;
}

static inline
uint64_t rsqrt_d(uint64_t frs1, float_status *fp_status)
{
    // XXX - Are the uses of the softfloat functions (e.g., float32_add and float_raise) correct?
    if (float64_is_any_nan(frs1))
        return float64_add(frs1, float64_zero, fp_status); // XXX - Is this the best choice?

    if (float64_is_neg(frs1) && !IS_ZERO(frs1, 64, fp_status)) {
        float_raise(float_flag_invalid, fp_status);
        return float64_default_nan(fp_status);
    }

    frs1 = tachyum_float64_squash_input_denormal(frs1, fp_status);

    // XXX - Will float64_div do the "right thing" for all NaNs, Infs, Zeros?
    //       If so, can combine this with the "any_nan" case above
    if (float64_is_infinity(frs1) || float64_is_zero(frs1))
        return float64_div(float64_one, frs1, fp_status);

    fp_uint64 x, y;

    x.int_value = frs1;
    y.parts.sign = 0;

    uint64_t m = x.parts.mantissa;
    uint64_t r;
    uint32_t index, delta;

    if (x.parts.exponent) {
        index = m >> (DOUBLE_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
        delta = (m >> (DOUBLE_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;

        if (x.parts.exponent & 1) { // even exponent
            y.parts.exponent = (DOUBLE_EXP_BIAS*3 - x.parts.exponent) / 2 - 1;
            if (m)
                r = do_approx_common(rsqrt_even_table, index, delta);
            else {
                y.parts.mantissa = 0;
                y.parts.exponent++;
                return y.int_value;
            }
        } else {                    // odd exponent
            y.parts.exponent = (DOUBLE_EXP_BIAS*3 + 1 - x.parts.exponent) / 2 - 1;
            if (m)
                r = do_approx_common(rsqrt_odd_table, index, delta);
            else {
                switch (get_float_rounding_mode(fp_status)) {
                case float_round_down:
                case float_round_to_zero:
                    y.parts.mantissa = 0x6a09e667f3bcc;
                    break;
                case float_round_nearest_even:
                case float_round_up:
                    y.parts.mantissa = 0x6a09e667f3bcd;
                    break;
                default: g_assert_not_reached();
                }
                float_raise(float_flag_inexact, fp_status);
                return y.int_value;
            }
        }
    } else { // subnormal
        unsigned nlz = __builtin_clzl(m) - (ULONG_WIDTH - DOUBLE_MANT_SIZE);

        m = (m << (nlz+1)) & DOUBLE_MANT_MASK;
        index = m >> (DOUBLE_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
        delta = (m >> (DOUBLE_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;

        if (nlz & 1) { // even exponent
            y.parts.exponent = (DOUBLE_EXP_BIAS*3 + nlz) / 2 - 1;
            if (m)
                r = do_approx_common(rsqrt_even_table, index, delta);
            else {
                y.parts.mantissa = 0;
                y.parts.exponent++;
                return y.int_value;
            }
        } else {       // odd exponent
            y.parts.exponent = (DOUBLE_EXP_BIAS*3 + nlz + 1) / 2 - 1;
            if (m)
                r = do_approx_common(rsqrt_odd_table, index, delta);
            else {
                switch (get_float_rounding_mode(fp_status)) {
                case float_round_down:
                case float_round_to_zero:
                    y.parts.mantissa = 0x6a09e667f3bcc;
                    break;
                case float_round_nearest_even:
                case float_round_up:
                    y.parts.mantissa = 0x6a09e667f3bcd;
                    break;
                default: g_assert_not_reached();
                }
                float_raise(float_flag_inexact, fp_status);
                return y.int_value;
            }
        }
    }

    y.parts.mantissa = r << (DOUBLE_MANT_SIZE - SIZE_OF_OFFSET);
    float_raise(float_flag_inexact, fp_status);
    return y.int_value;
}

static inline
uint64_t rsqrt_bf(uint64_t frs1, float_status *fp_status)
{
    // Shift by 16 converts from bf16 to f32 without causing any flags to be set
    // XXX - Use a macro instead of the magic number?
    float32 res = rsqrt_f(frs1 << 16, fp_status);
    // XXX - Might need to just right shift by 16 here instead
    return float32_to_bfloat16(res, fp_status);
}

static approx_table sqrt_even_table[1 << LOG2_NUMBER_OF_INTERVALS] = {
    {0x00000, 0x0ff}, {0x007f9, 0x0fd}, {0x00fe1, 0x0fb}, {0x017ba, 0x0f9},
    {0x01f84, 0x0f7}, {0x02740, 0x0f5}, {0x02eed, 0x0f3}, {0x0368c, 0x0f2},
    {0x03e1e, 0x0f0}, {0x045a2, 0x0ee}, {0x04d19, 0x0ed}, {0x05483, 0x0eb},
    {0x05be1, 0x0ea}, {0x06332, 0x0e8}, {0x06a77, 0x0e7}, {0x071b1, 0x0e5},
    {0x078de, 0x0e4}, {0x08000, 0x0e2}, {0x08717, 0x0e1}, {0x08e23, 0x0e0},
    {0x09524, 0x0de}, {0x09c1a, 0x0dd}, {0x0a306, 0x0dc}, {0x0a9e8, 0x0da},
    {0x0b0bf, 0x0d9}, {0x0b78d, 0x0d8}, {0x0be51, 0x0d7}, {0x0c50b, 0x0d6},
    {0x0cbbc, 0x0d4}, {0x0d263, 0x0d3}, {0x0d902, 0x0d2}, {0x0df97, 0x0d1},
    {0x0e624, 0x0d0}, {0x0eca7, 0x0cf}, {0x0f323, 0x0ce}, {0x0f995, 0x0cd},
    {0x10000, 0x0cc}, {0x10662, 0x0cb}, {0x10cbd, 0x0ca}, {0x1130f, 0x0c9},
    {0x11959, 0x0c8}, {0x11f9c, 0x0c7}, {0x125d7, 0x0c6}, {0x12c0b, 0x0c5},
    {0x13237, 0x0c4}, {0x1385c, 0x0c3}, {0x13e7a, 0x0c2}, {0x14490, 0x0c1},
    {0x14aa0, 0x0c1}, {0x150a9, 0x0c0}, {0x156aa, 0x0bf}, {0x15ca6, 0x0be},
    {0x1629a, 0x0bd}, {0x16888, 0x0bc}, {0x16e6f, 0x0bc}, {0x17451, 0x0bb},
    {0x17a2b, 0x0ba}, {0x18000, 0x0b9}, {0x185ce, 0x0b9}, {0x18b97, 0x0b8},
    {0x19159, 0x0b7}, {0x19715, 0x0b6}, {0x19ccc, 0x0b6}, {0x1a27c, 0x0b5}
};

static approx_table sqrt_odd_table[1 << LOG2_NUMBER_OF_INTERVALS] = {
    {0x1a828, 0x168}, {0x1b36e, 0x165}, {0x1be9c, 0x163}, {0x1c9b6, 0x160},
    {0x1d4ba, 0x15d}, {0x1dfaa, 0x15b}, {0x1ea85, 0x158}, {0x1f54c, 0x156},
    {0x20001, 0x154}, {0x20aa2, 0x151}, {0x21531, 0x14f}, {0x21fad, 0x14d},
    {0x22a18, 0x14b}, {0x23471, 0x149}, {0x23eb9, 0x146}, {0x248f0, 0x144},
    {0x25317, 0x142}, {0x25d2d, 0x140}, {0x26734, 0x13e}, {0x2712b, 0x13c},
    {0x27b12, 0x13b}, {0x284eb, 0x139}, {0x28eb5, 0x137}, {0x29870, 0x135},
    {0x2a21d, 0x133}, {0x2abbc, 0x132}, {0x2b54d, 0x130}, {0x2bed1, 0x12e},
    {0x2c847, 0x12d}, {0x2d1b0, 0x12b}, {0x2db0c, 0x129}, {0x2e45c, 0x128},
    {0x2ed9f, 0x126}, {0x2f6d6, 0x125}, {0x30000, 0x123}, {0x3091f, 0x122},
    {0x31232, 0x120}, {0x31b39, 0x11f}, {0x32435, 0x11e}, {0x32d25, 0x11c},
    {0x3360b, 0x11b}, {0x33ee6, 0x119}, {0x347b5, 0x118}, {0x3507b, 0x117},
    {0x35935, 0x116}, {0x361e6, 0x114}, {0x36a8c, 0x113}, {0x37328, 0x112},
    {0x37bbb, 0x111}, {0x38443, 0x10f}, {0x38cc2, 0x10e}, {0x39537, 0x10d},
    {0x39da3, 0x10c}, {0x3a606, 0x10b}, {0x3ae60, 0x10a}, {0x3b6b0, 0x108},
    {0x3bef8, 0x107}, {0x3c736, 0x106}, {0x3cf6d, 0x105}, {0x3d79a, 0x104},
    {0x3dfbf, 0x103}, {0x3e7dc, 0x102}, {0x3eff0, 0x101}, {0x3f7fc, 0x100}
};

// XXX - Should frs1 be uint32_t? Should return type be uint32_t?
static inline
uint64_t sqrt_f(uint64_t frs1, float_status *fp_status)
{
    if (float32_is_any_nan(frs1))
        return float32_add(frs1, float32_zero, fp_status); // XXX - Is this the best choice?

    if (float32_is_neg(frs1) && !IS_ZERO(frs1, 32, fp_status)) {
        float_raise(float_flag_invalid, fp_status);
        return float32_default_nan(fp_status);
    }

    frs1 = tachyum_float32_squash_input_denormal(frs1, fp_status);

    if (float32_is_infinity(frs1) || float32_is_zero(frs1))
        return frs1;

    fp_uint32 x, y;

    x.int_value = frs1;
    y.parts.sign = 0;

    uint32_t m = x.parts.mantissa;
    uint64_t r;
    uint32_t index, delta;

    if (x.parts.exponent) {
        index = m >> (FLOAT_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
        delta = (m >> (FLOAT_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;

        if (x.parts.exponent & 1) { // even exponent
            y.parts.exponent = (FLOAT_EXP_BIAS + x.parts.exponent) / 2;
            r = do_approx_common2(sqrt_even_table, index, delta);
        } else {                    // odd exponent
            y.parts.exponent = (FLOAT_EXP_BIAS + x.parts.exponent - 1) / 2;
            if (m)
                r = do_approx_common2(sqrt_odd_table, index, delta);
            else {
                switch (get_float_rounding_mode(fp_status)) {
                case float_round_down:
                case float_round_to_zero:
                case float_round_nearest_even:
                    y.parts.mantissa = 0x3504f3;
                    break;
                case float_round_up:
                    y.parts.mantissa = 0x3504f4;
                    break;
                default: g_assert_not_reached();
                }
                float_raise(float_flag_inexact, fp_status);
                return y.int_value;
            }
        }
    } else { // subnormal
        unsigned nlz = __builtin_clz(m) - (UINT_WIDTH - FLOAT_MANT_SIZE);

        if (__builtin_popcount(m) == 1) {
            if (nlz & 1) { // even exponent
                y.parts.exponent = (FLOAT_EXP_BIAS - nlz) / 2;
                y.parts.mantissa = 0;
            } else {       // odd exponent
                y.parts.exponent = (FLOAT_EXP_BIAS - nlz - 1) / 2;
                switch (get_float_rounding_mode(fp_status)) {
                case float_round_down:
                case float_round_to_zero:
                case float_round_nearest_even:
                    y.parts.mantissa = 0x3504f3;
                    break;
                case float_round_up:
                    y.parts.mantissa = 0x3504f4;
                    break;
                default: g_assert_not_reached();
                }
                float_raise(float_flag_inexact, fp_status);
                return y.int_value;
            }
            return y.int_value;
        }

        m = (m << (nlz+1)) & FLOAT_MANT_MASK;
        index = m >> (FLOAT_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
        delta = (m >> (FLOAT_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;

        if (nlz & 1) { // even exponent
            y.parts.exponent = (FLOAT_EXP_BIAS - nlz) / 2;
            r = do_approx_common2(sqrt_even_table, index, delta);
        } else {       // odd exponent
            y.parts.exponent = (FLOAT_EXP_BIAS - nlz - 1) / 2;
            r = do_approx_common2(sqrt_odd_table, index, delta);
        }
    }

    y.parts.mantissa = r << (FLOAT_MANT_SIZE - SIZE_OF_OFFSET);
    return y.int_value;
}

static inline
uint64_t sqrt_d(uint64_t frs1, float_status *fp_status)
{
    if (float64_is_any_nan(frs1))
        return float64_add(frs1, float64_zero, fp_status); // XXX - Is this the best choice?

    if (float64_is_neg(frs1) && !IS_ZERO(frs1, 64, fp_status)) {
        float_raise(float_flag_invalid, fp_status);
        return float64_default_nan(fp_status);
    }

    frs1 = tachyum_float64_squash_input_denormal(frs1, fp_status);

    if (float64_is_infinity(frs1) || float64_is_zero(frs1))
        return frs1;

    fp_uint64 x, y;

    x.int_value = frs1;
    y.parts.sign = 0;

    uint64_t m = x.parts.mantissa;
    uint64_t r;
    uint32_t index, delta;

    if (x.parts.exponent) {
        index = m >> (DOUBLE_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
        delta = (m >> (DOUBLE_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;

        if (x.parts.exponent & 1) { // even exponent
            y.parts.exponent = (DOUBLE_EXP_BIAS + x.parts.exponent) / 2;
            r = do_approx_common2(sqrt_even_table, index, delta);
        } else {                    // odd exponent
            y.parts.exponent = (DOUBLE_EXP_BIAS + x.parts.exponent - 1) / 2;
            if (m)
                r = do_approx_common2(sqrt_odd_table, index, delta);
            else {
                switch (get_float_rounding_mode(fp_status)) {
                case float_round_down:
                case float_round_to_zero:
                    y.parts.mantissa = 0x6a09e667f3bcc;
                    break;
                case float_round_nearest_even:
                case float_round_up:
                    y.parts.mantissa = 0x6a09e667f3bcd;
                    break;
                default: g_assert_not_reached();
                }
                float_raise(float_flag_inexact, fp_status);
                return y.int_value;
            }
        }
    } else { // subnormal
        unsigned nlz = __builtin_clzl(m) - (ULONG_WIDTH - DOUBLE_MANT_SIZE);

        if (__builtin_popcountl(m) == 1) {
            if (nlz & 1) { // even exponent
                y.parts.exponent = (DOUBLE_EXP_BIAS - nlz) / 2;
                y.parts.mantissa = 0;
            } else {       // odd exponent
                y.parts.exponent = (DOUBLE_EXP_BIAS - nlz - 1) / 2;
                switch (get_float_rounding_mode(fp_status)) {
                case float_round_down:
                case float_round_to_zero:
                    y.parts.mantissa = 0x6a09e667f3bcc;
                    break;
                case float_round_nearest_even:
                case float_round_up:
                    y.parts.mantissa = 0x6a09e667f3bcd;
                    break;
                default: g_assert_not_reached();
                }
                float_raise(float_flag_inexact, fp_status);
            }
            return y.int_value;
        }

        m = (m << (nlz+1)) & DOUBLE_MANT_MASK;
        index = m >> (DOUBLE_MANT_SIZE - LOG2_NUMBER_OF_INTERVALS);
        delta = (m >> (DOUBLE_MANT_SIZE - SIZE_OF_DELTA_X - LOG2_NUMBER_OF_INTERVALS)) & DELTA_MASK;

        if (nlz & 1) { // even exponent
            y.parts.exponent = (DOUBLE_EXP_BIAS - nlz) / 2;
            r = do_approx_common2(sqrt_even_table, index, delta);
        } else {       // odd exponent
            y.parts.exponent = (DOUBLE_EXP_BIAS - nlz - 1) / 2;
            r = do_approx_common2(sqrt_odd_table, index, delta);
        }
    }

    y.parts.mantissa = r << (DOUBLE_MANT_SIZE - SIZE_OF_OFFSET);
    return y.int_value;
}

static inline
uint64_t sqrt_bf(uint64_t frs1, float_status *fp_status)
{
    // Shift by 16 converts from bf16 to f32 without causing any flags to be set
    // XXX - Use a macro instead of the magic number?
    float32 res = sqrt_f(frs1 << 16, fp_status);
    // XXX - Might need to just right shift by 16 here instead
    return float32_to_bfloat16(res, fp_status);
}

// XXX - See if we can use parts_minmax (but it currently doesn't handle denorms correctly)
static inline bfloat16
my_bfloat16_min(bfloat16 a, bfloat16 b, float_status *fp_status)
{
    // The NaN check here is to avoid spurious D flag settings
    if (bfloat16_is_any_nan(a) || bfloat16_is_any_nan(b)) {
        float_raise(float_flag_invalid, fp_status);
        return b;
    }

    if (!get_flush_inputs_to_zero(fp_status) && (bfloat16_is_denormal(a) || bfloat16_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    return bfloat16_lt(a, b, fp_status) ? a : b;
}

static inline bfloat16
my_bfloat16_max(bfloat16 a, bfloat16 b, float_status *fp_status)
{
    // The NaN check here is to avoid spurious D flag settings
    if (bfloat16_is_any_nan(a) || bfloat16_is_any_nan(b)) {
        float_raise(float_flag_invalid, fp_status);
        return b;
    }

    if (!get_flush_inputs_to_zero(fp_status) && (bfloat16_is_denormal(a) || bfloat16_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    return bfloat16_lt(b, a, fp_status) ? a : b;
}

static inline bfloat16
my_bfloat16_amin(bfloat16 a, bfloat16 b, float_status *fp_status)
{
    return my_bfloat16_min(bfloat16_abs(a), bfloat16_abs(b), fp_status);
}

static inline bfloat16
my_bfloat16_amax(bfloat16 a, bfloat16 b, float_status *fp_status)
{
    return my_bfloat16_max(bfloat16_abs(a), bfloat16_abs(b), fp_status);
}


static inline float32
my_float32_min(float32 a, float32 b, float_status *fp_status)
{
    // The NaN check here is to avoid spurious D flag settings
    if (float32_is_any_nan(a) || float32_is_any_nan(b)) {
        float_raise(float_flag_invalid, fp_status);
        return b;
    }
    // XXX - This calls float32_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float32_is_denormal(a) || float32_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    return float32_lt(a, b, fp_status) ? a : b;
}

static inline float32
my_float32_max(float32 a, float32 b, float_status *fp_status)
{
    // The NaN check here is to avoid spurious D flag settings
    if (float32_is_any_nan(a) || float32_is_any_nan(b)) {
        float_raise(float_flag_invalid, fp_status);
        return b;
    }
    // XXX - This calls float32_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float32_is_denormal(a) || float32_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    return float32_lt(b, a, fp_status) ? a : b;
}

static inline float32
my_float32_amin(float32 a, float32 b, float_status *fp_status)
{
    return my_float32_min(float32_abs(a), float32_abs(b), fp_status);
}

static inline float32
my_float32_amax(float32 a, float32 b, float_status *fp_status)
{
    return my_float32_max(float32_abs(a), float32_abs(b), fp_status);
}

static inline float64
my_float64_min(float64 a, float64 b, float_status *fp_status)
{
    // The NaN check here is to avoid spurious D flag settings
    if (float64_is_any_nan(a) || float64_is_any_nan(b)) {
        float_raise(float_flag_invalid, fp_status);
        return b;
    }
    // XXX - This calls float64_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float64_is_denormal(a) || float64_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    return float64_lt(a, b, fp_status) ? a : b;
}

static inline float64
my_float64_max(float64 a, float64 b, float_status *fp_status)
{
    // The NaN check here is to avoid spurious D flag settings
    if (float64_is_any_nan(a) || float64_is_any_nan(b)) {
        float_raise(float_flag_invalid, fp_status);
        return b;
    }
    // XXX - This calls float64_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float64_is_denormal(a) || float64_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    return float64_lt(b, a, fp_status) ? a : b;
}

static inline float64
my_float64_amin(float64 a, float64 b, float_status *fp_status)
{
    return my_float64_min(float64_abs(a), float64_abs(b), fp_status);
}

static inline float64
my_float64_amax(float64 a, float64 b, float_status *fp_status)
{
    return my_float64_max(float64_abs(a), float64_abs(b), fp_status);
}

static inline bool
minmax_nancheck16(bfloat16 a, bfloat16 b, float_status *fp_status, bfloat16 *r)
{
    if (bfloat16_is_any_nan(a) && bfloat16_is_any_nan(b)) {
        *r = bfloat16_add(a, b, fp_status);
        return true;
    }
    if (bfloat16_is_any_nan(a)) {
        if (bfloat16_is_signaling_nan(a, fp_status))
            float_raise(float_flag_invalid, fp_status);
        *r = b;
        return true;
    }
    if (bfloat16_is_any_nan(b)) {
        if (bfloat16_is_signaling_nan(b, fp_status))
            float_raise(float_flag_invalid, fp_status);
        *r = a;
        return true;
    }
    return false;
}

// XXX - This is copied from fpu/softfloat.c; should we do something different?
typedef union {
    float32 s;
    float h;
} union_float32;

static inline bfloat16
my_bfloat16_minimum_number(bfloat16 a, bfloat16 b, float_status *fp_status)
{
    bfloat16 r;

    if (minmax_nancheck16(a, b, fp_status, &r))
        return r;

    // XXX - This calls bfloat16_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (bfloat16_is_denormal(a) || bfloat16_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = bfloat16_compare(a, b, fp_status);
    union_float32 ua, ub;

    ua.s = a << 16;
    ub.s = b << 16;

    if (rel == float_relation_less)
        return a;
    else if (rel == float_relation_greater)
        return b;
    else if (ua.h < ub.h)
        return a;
    else if (ua.h > ub.h)
        return b;
    else if (bfloat16_is_neg(b))
        return b;
    return a;
}

static inline bfloat16
my_bfloat16_minimum_magnitude_number(bfloat16 a, bfloat16 b, float_status *fp_status)
{
    bfloat16 r;

    if (minmax_nancheck16(a, b, fp_status, &r))
        return r;

    bfloat16 amag = bfloat16_abs(a);
    bfloat16 bmag = bfloat16_abs(b);
    // XXX - This calls bfloat16_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (bfloat16_is_denormal(a) || bfloat16_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = bfloat16_compare(amag, bmag, fp_status);
    union_float32 ua, ub;

    ua.s = a << 16;
    ub.s = b << 16;

    if (rel == float_relation_less)
        return a;
    else if (rel == float_relation_greater)
        return b;
    else if (ua.h < ub.h)
        return a;
    else if (ua.h > ub.h)
        return b;
    else if (bfloat16_is_neg(b))
        return b;
    return a;
}

static inline float16
my_bfloat16_maximum_number(bfloat16 a, bfloat16 b, float_status *fp_status)
{
    bfloat16 r;

    if (minmax_nancheck16(a, b, fp_status, &r))
        return r;

    // XXX - This calls bfloat16_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (bfloat16_is_denormal(a) || bfloat16_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = bfloat16_compare(a, b, fp_status);
    union_float32 ua, ub;

    ua.s = a << 16;
    ub.s = b << 16;

    if (rel == float_relation_less)
        return b;
    else if (rel == float_relation_greater)
        return a;
    else if (ua.h < ub.h)
        return b;
    else if (ua.h > ub.h)
        return a;
    else if (bfloat16_is_neg(a))
        return b;
    return a;
}

static inline bfloat16
my_bfloat16_maximum_magnitude_number(bfloat16 a, bfloat16 b, float_status *fp_status)
{
    bfloat16 r;

    if (minmax_nancheck16(a, b, fp_status, &r))
        return r;

    bfloat16 amag = bfloat16_abs(a);
    bfloat16 bmag = bfloat16_abs(b);
    // XXX - This calls bfloat16_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (bfloat16_is_denormal(a) || bfloat16_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = bfloat16_compare(amag, bmag, fp_status);
    union_float32 ua, ub;

    ua.s = a << 16;
    ub.s = b << 16;

    if (rel == float_relation_less)
        return b;
    else if (rel == float_relation_greater)
        return a;
    else if (ua.h < ub.h)
        return b;
    else if (ua.h > ub.h)
        return a;
    else if (bfloat16_is_neg(a))
        return b;
    return a;
}

static inline bool
minmax_nancheck32(float32 a, float32 b, float_status *fp_status, float32 *r)
{
    if (float32_is_any_nan(a) && float32_is_any_nan(b)) {
        *r = float32_add(a, b, fp_status);
        return true;
    }
    if (float32_is_any_nan(a)) {
        if (float32_is_signaling_nan(a, fp_status))
            float_raise(float_flag_invalid, fp_status);
        *r = b;
        return true;
    }
    if (float32_is_any_nan(b)) {
        if (float32_is_signaling_nan(b, fp_status))
            float_raise(float_flag_invalid, fp_status);
        *r = a;
        return true;
    }
    return false;
}

static inline float32
my_float32_minimum_number(float32 a, float32 b, float_status *fp_status)
{
    float32 r;

    if (minmax_nancheck32(a, b, fp_status, &r))
        return r;

    // XXX - This calls float32_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float32_is_denormal(a) || float32_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = float32_compare(a, b, fp_status);
    union_float32 ua, ub;

    ua.s = a;
    ub.s = b;

    if (rel == float_relation_less)
        return a;
    else if (rel == float_relation_greater)
        return b;
    else if (ua.h < ub.h)
        return a;
    else if (ua.h > ub.h)
        return b;
    else if (float32_is_neg(b))
        return b;
    return a;
}

static inline float32
my_float32_minimum_magnitude_number(float32 a, float32 b, float_status *fp_status)
{
    float32 r;

    if (minmax_nancheck32(a, b, fp_status, &r))
        return r;

    float32 amag = float32_abs(a);
    float32 bmag = float32_abs(b);
    // XXX - This calls float32_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float32_is_denormal(a) || float32_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = float32_compare(amag, bmag, fp_status);
    union_float32 ua, ub;

    ua.s = a;
    ub.s = b;

    if (rel == float_relation_less)
        return a;
    else if (rel == float_relation_greater)
        return b;
    else if (ua.h < ub.h)
        return a;
    else if (ua.h > ub.h)
        return b;
    else if (float32_is_neg(b))
        return b;
    return a;
}

static inline float32
my_float32_maximum_number(float32 a, float32 b, float_status *fp_status)
{
    float32 r;

    if (minmax_nancheck32(a, b, fp_status, &r))
        return r;

    // XXX - This calls float32_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float32_is_denormal(a) || float32_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = float32_compare(a, b, fp_status);
    union_float32 ua, ub;

    ua.s = a;
    ub.s = b;

    if (rel == float_relation_less)
        return b;
    else if (rel == float_relation_greater)
        return a;
    else if (ua.h < ub.h)
        return b;
    else if (ua.h > ub.h)
        return a;
    else if (float32_is_neg(a))
        return b;
    return a;
}

static inline float32
my_float32_maximum_magnitude_number(float32 a, float32 b, float_status *fp_status)
{
    float32 r;

    if (minmax_nancheck32(a, b, fp_status, &r))
        return r;

    float32 amag = float32_abs(a);
    float32 bmag = float32_abs(b);
    // XXX - This calls float32_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float32_is_denormal(a) || float32_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = float32_compare(amag, bmag, fp_status);
    union_float32 ua, ub;

    ua.s = a;
    ub.s = b;

    if (rel == float_relation_less)
        return b;
    else if (rel == float_relation_greater)
        return a;
    else if (ua.h < ub.h)
        return b;
    else if (ua.h > ub.h)
        return a;
    else if (float32_is_neg(a))
        return b;
    return a;
}

// XXX - This is copied from fpu/softfloat.c; should we do something different?
typedef union {
    float64 s;
    double h;
} union_float64;

static inline bool
minmax_nancheck64(float64 a, float64 b, float_status *fp_status, float64 *r)
{
    if (float64_is_any_nan(a) && float64_is_any_nan(b)) {
        *r = float64_add(a, b, fp_status);
        return true;
    }
    if (float64_is_any_nan(a)) {
        if (float64_is_signaling_nan(a, fp_status))
            float_raise(float_flag_invalid, fp_status);
        *r = b;
        return true;
    }
    if (float64_is_any_nan(b)) {
        if (float64_is_signaling_nan(b, fp_status))
            float_raise(float_flag_invalid, fp_status);
        *r = a;
        return true;
    }
    return false;
}

static inline float64
my_float64_minimum_number(float64 a, float64 b, float_status *fp_status)
{
    float64 r;

    if (minmax_nancheck64(a, b, fp_status, &r))
        return r;

    // XXX - This calls float64_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float64_is_denormal(a) || float64_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = float64_compare(a, b, fp_status);
    union_float64 ua, ub;

    ua.s = a;
    ub.s = b;

    if (rel == float_relation_less)
        return a;
    else if (rel == float_relation_greater)
        return b;
    else if (ua.h < ub.h)
        return a;
    else if (ua.h > ub.h)
        return b;
    else if (float64_is_neg(b))
        return b;
    return a;
}

static inline float64
my_float64_minimum_magnitude_number(float64 a, float64 b, float_status *fp_status)
{
    float64 r;

    if (minmax_nancheck64(a, b, fp_status, &r))
        return r;

    float64 amag = float64_abs(a);
    float64 bmag = float64_abs(b);
    // XXX - This calls float64_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float64_is_denormal(a) || float64_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = float64_compare(amag, bmag, fp_status);
    union_float64 ua, ub;

    ua.s = a;
    ub.s = b;

    if (rel == float_relation_less)
        return a;
    else if (rel == float_relation_greater)
        return b;
    else if (ua.h < ub.h)
        return a;
    else if (ua.h > ub.h)
        return b;
    else if (float64_is_neg(b))
        return b;
    return a;
}

static inline float64
my_float64_maximum_number(float64 a, float64 b, float_status *fp_status)
{
    float64 r;

    if (minmax_nancheck64(a, b, fp_status, &r))
        return r;

    // XXX - This calls float64_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float64_is_denormal(a) || float64_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = float64_compare(a, b, fp_status);
    union_float64 ua, ub;

    ua.s = a;
    ub.s = b;

    if (rel == float_relation_less)
        return b;
    else if (rel == float_relation_greater)
        return a;
    else if (ua.h < ub.h)
        return b;
    else if (ua.h > ub.h)
        return a;
    else if (float64_is_neg(a))
        return b;
    return a;
}

static inline float64
my_float64_maximum_magnitude_number(float64 a, float64 b, float_status *fp_status)
{
    float64 r;

    if (minmax_nancheck64(a, b, fp_status, &r))
        return r;

    float64 amag = float64_abs(a);
    float64 bmag = float64_abs(b);
    // XXX - This calls float64_input_flush2 which does nothing if DAZ is 0,
    //       but perhaps it needs to set D flag if there is a denormal input;
    //       for now, check and set the flag here
    if (!get_flush_inputs_to_zero(fp_status) && (float64_is_denormal(a) || float64_is_denormal(b)))
        float_raise(float_flag_input_denormal_used, fp_status);
    FloatRelation rel = float64_compare(amag, bmag, fp_status);
    union_float64 ua, ub;

    ua.s = a;
    ub.s = b;

    if (rel == float_relation_less)
        return b;
    else if (rel == float_relation_greater)
        return a;
    else if (ua.h < ub.h)
        return b;
    else if (ua.h > ub.h)
        return a;
    else if (float64_is_neg(a))
        return b;
    return a;
}
