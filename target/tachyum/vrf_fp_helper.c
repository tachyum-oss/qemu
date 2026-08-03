#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "qemu/host-utils.h"
#include "accel/tcg/cpu-ldst.h"
#include "tcg/tcg-gvec-desc.h"
#include "exec/helper-proto.h"
#include "math_helper.h"
#include "predicate.h"
/* tachyum_vfp_maybe_clear_flags(): the vector half of the #266 flag rule. */
#include "fp-check.h"
/* The host-SIMD fast path the p0 arms try before their lane loop (#363). */
#include "fp-fast.h"

/* Leaf value-macros shared by >=2 of {integer-arith, floating-point, horizontal}. */
#include "vrf-valuemacros.h"

/*
 * Floating-point-exclusive leaf value-macros, moved verbatim from vec_helper.c's
 * prelude.  Includes the 5 currently-unreached bf16 wrappers (XMADD_BF, XMSUB_BF,
 * XMUL_BF, XNMADD_BF, XNMSUB_BF), kept pending a later dead-code decision.
 */

#define NMADD_BF(a, b, c, idx, fp_status) (bfloat16_muladd(a, b, c, float_muladd_negate_product, fp_status))
#define NMADD_F(a, b, c, idx, fp_status)  ( float32_muladd(a, b, c, float_muladd_negate_product, fp_status))
#define NMADD_D(a, b, c, idx, fp_status)  ( float64_muladd(a, b, c, float_muladd_negate_product, fp_status))

#define  MSUB_BF(a, b, c, idx, fp_status) (bfloat16_muladd(a, b, c, float_muladd_negate_c, fp_status))
#define  MSUB_F(a, b, c, idx, fp_status)  ( float32_muladd(a, b, c, float_muladd_negate_c, fp_status))
#define  MSUB_D(a, b, c, idx, fp_status)  ( float64_muladd(a, b, c, float_muladd_negate_c, fp_status))
#define NMSUB_BF(a, b, c, idx, fp_status) (bfloat16_muladd(a, b, c, float_muladd_negate_product | float_muladd_negate_c, fp_status))
#define NMSUB_F(a, b, c, idx, fp_status)  ( float32_muladd(a, b, c, float_muladd_negate_product | float_muladd_negate_c, fp_status))
#define NMSUB_D(a, b, c, idx, fp_status)  ( float64_muladd(a, b, c, float_muladd_negate_product | float_muladd_negate_c, fp_status))

#define NANCHECK3BF(a, b, c) (bfloat16_is_any_nan(a) || bfloat16_is_any_nan(b) || bfloat16_is_any_nan(c))
#define NANCHECK3F(a, b, c)  ( float32_is_any_nan(a) ||  float32_is_any_nan(b) ||  float32_is_any_nan(c))
#define NANCHECK3D(a, b, c)  ( float64_is_any_nan(a) ||  float64_is_any_nan(b) ||  float64_is_any_nan(c))

#define  AMADD_BF(a, b, c, idx, fp_status) (NANCHECK3BF(a, b, c) ? bfloat16_muladd(a, b, c, 0, fp_status) : bfloat16_muladd(bfloat16_abs(a), b, c, 0, fp_status))
#define  AMADD_F(a, b, c, idx, fp_status)  (NANCHECK3F(a, b, c)  ?  float32_muladd(a, b, c, 0, fp_status) :  float32_muladd( float32_abs(a), b, c, 0, fp_status))
#define  AMADD_D(a, b, c, idx, fp_status)  (NANCHECK3D(a, b, c)  ?  float64_muladd(a, b, c, 0, fp_status) :  float64_muladd( float64_abs(a), b, c, 0, fp_status))
#define NAMADD_BF(a, b, c, idx, fp_status) (NANCHECK3BF(a, b, c) ? bfloat16_muladd(a, b, c, 0, fp_status) : bfloat16_muladd(bfloat16_abs(a), b, c, float_muladd_negate_product, fp_status))
#define NAMADD_F(a, b, c, idx, fp_status)  (NANCHECK3F(a, b, c)  ?  float32_muladd(a, b, c, 0, fp_status) :  float32_muladd( float32_abs(a), b, c, float_muladd_negate_product, fp_status))
#define NAMADD_D(a, b, c, idx, fp_status)  (NANCHECK3D(a, b, c)  ?  float64_muladd(a, b, c, 0, fp_status) :  float64_muladd( float64_abs(a), b, c, float_muladd_negate_product, fp_status))

// X-prefixed (xv*) FMA variants: same as the a-prefixed ones above, but the
// absolute value is taken on the second multiplicand (operand B) instead of the
// first (operand A) -- "fasb" moves from regA to regB. The NaN path is identical
// to the non-x variant, so x and non-x differ only in which multiplicand is abs'd.
#define XAMADD_BF(a, b, c, idx, fp_status)  (NANCHECK3BF(a, b, c) ? bfloat16_muladd(a, b, c, 0, fp_status) : bfloat16_muladd(a, bfloat16_abs(b), c, 0, fp_status))
#define XAMADD_F(a, b, c, idx, fp_status)   (NANCHECK3F(a, b, c)  ?  float32_muladd(a, b, c, 0, fp_status) :  float32_muladd(a,  float32_abs(b), c, 0, fp_status))
#define XAMADD_D(a, b, c, idx, fp_status)   (NANCHECK3D(a, b, c)  ?  float64_muladd(a, b, c, 0, fp_status) :  float64_muladd(a,  float64_abs(b), c, 0, fp_status))
#define XNAMADD_BF(a, b, c, idx, fp_status) (NANCHECK3BF(a, b, c) ? bfloat16_muladd(a, b, c, 0, fp_status) : bfloat16_muladd(a, bfloat16_abs(b), c, float_muladd_negate_product, fp_status))
#define XNAMADD_F(a, b, c, idx, fp_status)  (NANCHECK3F(a, b, c)  ?  float32_muladd(a, b, c, 0, fp_status) :  float32_muladd(a,  float32_abs(b), c, float_muladd_negate_product, fp_status))
#define XNAMADD_D(a, b, c, idx, fp_status)  (NANCHECK3D(a, b, c)  ?  float64_muladd(a, b, c, 0, fp_status) :  float64_muladd(a,  float64_abs(b), c, float_muladd_negate_product, fp_status))

#define  AMSUB_BF(a, b, c, idx, fp_status) (NANCHECK3BF(a, b, c) ? bfloat16_muladd(a, b, c, 0, fp_status) : bfloat16_muladd(bfloat16_abs(a), b, c, float_muladd_negate_c, fp_status))
#define  AMSUB_F(a, b, c, idx, fp_status)  (NANCHECK3F(a, b, c)  ?  float32_muladd(a, b, c, 0, fp_status) :  float32_muladd( float32_abs(a), b, c, float_muladd_negate_c, fp_status))
#define  AMSUB_D(a, b, c, idx, fp_status)  (NANCHECK3D(a, b, c)  ?  float64_muladd(a, b, c, 0, fp_status) :  float64_muladd( float64_abs(a), b, c, float_muladd_negate_c, fp_status))
#define NAMSUB_BF(a, b, c, idx, fp_status) (NANCHECK3BF(a, b, c) ? bfloat16_muladd(a, b, c, 0, fp_status) : bfloat16_muladd(bfloat16_abs(a), b, c, float_muladd_negate_product | float_muladd_negate_c, fp_status))
#define NAMSUB_F(a, b, c, idx, fp_status)  (NANCHECK3F(a, b, c)  ?  float32_muladd(a, b, c, 0, fp_status) :  float32_muladd( float32_abs(a), b, c, float_muladd_negate_product | float_muladd_negate_c, fp_status))
#define NAMSUB_D(a, b, c, idx, fp_status)  (NANCHECK3D(a, b, c)  ?  float64_muladd(a, b, c, 0, fp_status) :  float64_muladd( float64_abs(a), b, c, float_muladd_negate_product | float_muladd_negate_c, fp_status))

// X-prefixed (xv*) FMA variants: same as the a-prefixed ones above, but the
// absolute value is taken on the second multiplicand (operand B) instead of the
// first (operand A) -- "fasb" moves from regA to regB. The NaN path is identical
// to the non-x variant, so x and non-x differ only in which multiplicand is abs'd.
#define XAMSUB_BF(a, b, c, idx, fp_status)  (NANCHECK3BF(a, b, c) ? bfloat16_muladd(a, b, c, 0, fp_status) : bfloat16_muladd(a, bfloat16_abs(b), c, float_muladd_negate_c, fp_status))
#define XAMSUB_F(a, b, c, idx, fp_status)   (NANCHECK3F(a, b, c)  ?  float32_muladd(a, b, c, 0, fp_status) :  float32_muladd(a,  float32_abs(b), c, float_muladd_negate_c, fp_status))
#define XAMSUB_D(a, b, c, idx, fp_status)   (NANCHECK3D(a, b, c)  ?  float64_muladd(a, b, c, 0, fp_status) :  float64_muladd(a,  float64_abs(b), c, float_muladd_negate_c, fp_status))
#define XNAMSUB_BF(a, b, c, idx, fp_status) (NANCHECK3BF(a, b, c) ? bfloat16_muladd(a, b, c, 0, fp_status) : bfloat16_muladd(a, bfloat16_abs(b), c, float_muladd_negate_product | float_muladd_negate_c, fp_status))
#define XNAMSUB_F(a, b, c, idx, fp_status)  (NANCHECK3F(a, b, c)  ?  float32_muladd(a, b, c, 0, fp_status) :  float32_muladd(a,  float32_abs(b), c, float_muladd_negate_product | float_muladd_negate_c, fp_status))
#define XNAMSUB_D(a, b, c, idx, fp_status)  (NANCHECK3D(a, b, c)  ?  float64_muladd(a, b, c, 0, fp_status) :  float64_muladd(a,  float64_abs(b), c, float_muladd_negate_product | float_muladd_negate_c, fp_status))

#define   MADDI_BF(a, b, imm, idx, fp_status)   MADD_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define   MADDI_F(a, b, imm, idx, fp_status)    MADD_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define   MADDI_D(a, b, imm, idx, fp_status)    MADD_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define  NMADDI_BF(a, b, imm, idx, fp_status)  NMADD_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define  NMADDI_F(a, b, imm, idx, fp_status)   NMADD_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define  NMADDI_D(a, b, imm, idx, fp_status)   NMADD_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define  AMADDI_BF(a, b, imm, idx, fp_status)  AMADD_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define  AMADDI_F(a, b, imm, idx, fp_status)   AMADD_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define  AMADDI_D(a, b, imm, idx, fp_status)   AMADD_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define NAMADDI_BF(a, b, imm, idx, fp_status) NAMADD_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define NAMADDI_F(a, b, imm, idx, fp_status)  NAMADD_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define NAMADDI_D(a, b, imm, idx, fp_status)  NAMADD_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)

#define   MSUBI_BF(a, b, imm, idx, fp_status)   MSUB_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define   MSUBI_F(a, b, imm, idx, fp_status)    MSUB_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define   MSUBI_D(a, b, imm, idx, fp_status)    MSUB_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define  NMSUBI_BF(a, b, imm, idx, fp_status)  NMSUB_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define  NMSUBI_F(a, b, imm, idx, fp_status)   NMSUB_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define  NMSUBI_D(a, b, imm, idx, fp_status)   NMSUB_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define  AMSUBI_BF(a, b, imm, idx, fp_status)  AMSUB_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define  AMSUBI_F(a, b, imm, idx, fp_status)   AMSUB_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define  AMSUBI_D(a, b, imm, idx, fp_status)   AMSUB_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define NAMSUBI_BF(a, b, imm, idx, fp_status) NAMSUB_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define NAMSUBI_F(a, b, imm, idx, fp_status)  NAMSUB_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define NAMSUBI_D(a, b, imm, idx, fp_status)  NAMSUB_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)

#define XAMADDI_BF(a, b, imm, idx, fp_status)   XAMADD_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define XAMADDI_F(a, b, imm, idx, fp_status)     XAMADD_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define XAMADDI_D(a, b, imm, idx, fp_status)     XAMADD_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define XNAMADDI_BF(a, b, imm, idx, fp_status) XNAMADD_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define XNAMADDI_F(a, b, imm, idx, fp_status)   XNAMADD_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define XNAMADDI_D(a, b, imm, idx, fp_status)   XNAMADD_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define XAMSUBI_BF(a, b, imm, idx, fp_status)   XAMSUB_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define XAMSUBI_F(a, b, imm, idx, fp_status)     XAMSUB_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define XAMSUBI_D(a, b, imm, idx, fp_status)     XAMSUB_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)
#define XNAMSUBI_BF(a, b, imm, idx, fp_status) XNAMSUB_BF(a, b, get_fp16_constant_imm(imm), idx, fp_status)
#define XNAMSUBI_F(a, b, imm, idx, fp_status)   XNAMSUB_F(a, b, get_fp32_constant_imm(imm), idx, fp_status)
#define XNAMSUBI_D(a, b, imm, idx, fp_status)   XNAMSUB_D(a, b, get_fp64_constant_imm(imm), idx, fp_status)

#define XMADD_BF(a, b, c, d, e, fp_status)  do_fxma_bf(a, b, c, d, e, false, false, fp_status)
#define XMADD_F(a, b, c, d, e, fp_status)   do_fxma_f(a, b, c, d, e, false, false, fp_status)
#define XMADD_D(a, b, c, d, e, fp_status)   do_fxma_d(a, b, c, d, e, false, false, fp_status)
#define XNMADD_BF(a, b, c, d, e, fp_status) do_fxma_bf(a, b, c, d, e, true,  false, fp_status)
#define XNMADD_F(a, b, c, d, e, fp_status)  do_fxma_f(a, b, c, d, e, true,  false, fp_status)
#define XNMADD_D(a, b, c, d, e, fp_status)  do_fxma_d(a, b, c, d, e, true,  false, fp_status)
#define XMSUB_BF(a, b, c, d, e, fp_status)  do_fxma_bf(a, b, c, d, e, false, true,  fp_status)
#define XMSUB_F(a, b, c, d, e, fp_status)   do_fxma_f(a, b, c, d, e, false, true,  fp_status)
#define XMSUB_D(a, b, c, d, e, fp_status)   do_fxma_d(a, b, c, d, e, false, true,  fp_status)
#define XNMSUB_BF(a, b, c, d, e, fp_status) do_fxma_bf(a, b, c, d, e, true,  true,  fp_status)
#define XNMSUB_F(a, b, c, d, e, fp_status)  do_fxma_f(a, b, c, d, e, true,  true,  fp_status)
#define XNMSUB_D(a, b, c, d, e, fp_status)  do_fxma_d(a, b, c, d, e, true,  true,  fp_status)

#define XMUL_BF(a, b, c, d, sub, fp_status) do_fxmul_bf(a, b, c, d, sub, fp_status)
#define XMUL_F(a, b, c, d, sub, fp_status)  do_fxmul_f(a, b, c, d, sub, fp_status)
#define XMUL_D(a, b, c, d, sub, fp_status)  do_fxmul_d(a, b, c, d, sub, fp_status)

#define VMAS_BF(x, y, z, fp_status, fp_status2) { bfloat16_muladd(x.p0, y.p0, z.p0, 0, fp_status), bfloat16_muladd(x.p1, y.p1, z.p1, float_muladd_negate_c, fp_status2) }
#define VMAS_F(x, y, z, fp_status, fp_status2)  {  float32_muladd(x.p0, y.p0, z.p0, 0, fp_status),  float32_muladd(x.p1, y.p1, z.p1, float_muladd_negate_c, fp_status2) }
#define VMAS_D(x, y, z, fp_status, fp_status2)  {  float64_muladd(x.p0, y.p0, z.p0, 0, fp_status),  float64_muladd(x.p1, y.p1, z.p1, float_muladd_negate_c, fp_status2) }
#define VMSA_BF(x, y, z, fp_status, fp_status2) { bfloat16_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status), bfloat16_muladd(x.p1, y.p1, z.p1, 0, fp_status2) }
#define VMSA_F(x, y, z, fp_status, fp_status2)  {  float32_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status),  float32_muladd(x.p1, y.p1, z.p1, 0, fp_status2) }
#define VMSA_D(x, y, z, fp_status, fp_status2)  {  float64_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status),  float64_muladd(x.p1, y.p1, z.p1, 0, fp_status2) }

#define XADD90_BF(x, y, fp_status)   { bfloat16_sub(x.p0, y.p1, fp_status), bfloat16_add(x.p1, y.p0, fp_status) }
#define XADD90_F(x, y, fp_status)    {  float32_sub(x.p0, y.p1, fp_status),  float32_add(x.p1, y.p0, fp_status) }
#define XADD90_D(x, y, fp_status)    {  float64_sub(x.p0, y.p1, fp_status),  float64_add(x.p1, y.p0, fp_status) }
#define XADD270_BF(x, y, fp_status)  { bfloat16_add(x.p0, y.p1, fp_status), bfloat16_sub(x.p1, y.p0, fp_status) }
#define XADD270_F(x, y, fp_status)   {  float32_add(x.p0, y.p1, fp_status),  float32_sub(x.p1, y.p0, fp_status) }
#define XADD270_D(x, y, fp_status)   {  float64_add(x.p0, y.p1, fp_status),  float64_sub(x.p1, y.p0, fp_status) }
#define XNADD90_BF(x, y, fp_status)  { NSUB_BF(x.p0, y.p1, fp_status), NADD_BF(x.p1, y.p0, fp_status) }
#define XNADD90_F(x, y, fp_status)   {  NSUB_F(x.p0, y.p1, fp_status),  NADD_F(x.p1, y.p0, fp_status) }
#define XNADD90_D(x, y, fp_status)   {  NSUB_D(x.p0, y.p1, fp_status),  NADD_D(x.p1, y.p0, fp_status) }
#define XNADD270_BF(x, y, fp_status) { NADD_BF(x.p0, y.p1, fp_status), NSUB_BF(x.p1, y.p0, fp_status) }
#define XNADD270_F(x, y, fp_status)  {  NADD_F(x.p0, y.p1, fp_status),  NSUB_F(x.p1, y.p0, fp_status) }
#define XNADD270_D(x, y, fp_status)  {  NADD_D(x.p0, y.p1, fp_status),  NSUB_D(x.p1, y.p0, fp_status) }
#define XADD90C_BF(x, y, fp_status)  { NSUB_BF(x.p1, y.p1, fp_status), bfloat16_add(x.p0, y.p0, fp_status) }
#define XADD90C_F(x, y, fp_status)   {  NSUB_F(x.p1, y.p1, fp_status),  float32_add(x.p0, y.p0, fp_status) }
#define XADD90C_D(x, y, fp_status)   {  NSUB_D(x.p1, y.p1, fp_status),  float64_add(x.p0, y.p0, fp_status) }
#define XSUB90C_BF(x, y, fp_status)  { bfloat16_sub(y.p1, x.p1, fp_status), bfloat16_sub(x.p0, y.p0, fp_status) }
#define XSUB90C_F(x, y, fp_status)   {  float32_sub(y.p1, x.p1, fp_status),  float32_sub(x.p0, y.p0, fp_status) }
#define XSUB90C_D(x, y, fp_status)   {  float64_sub(y.p1, x.p1, fp_status),  float64_sub(x.p0, y.p0, fp_status) }
#define XNSUB90C_BF(x, y, fp_status) { bfloat16_add(x.p1, y.p1, fp_status), NSUB_BF(x.p0, y.p0, fp_status) }
#define XNSUB90C_F(x, y, fp_status)  {  float32_add(x.p1, y.p1, fp_status),  NSUB_F(x.p0, y.p0, fp_status) }
#define XNSUB90C_D(x, y, fp_status)  {  float64_add(x.p1, y.p1, fp_status),  NSUB_D(x.p0, y.p0, fp_status) }

#define XMUL0_BF(x, y, fp_status)  { bfloat16_mul(x.p0, y.p0, fp_status), bfloat16_mul(x.p0, y.p1, fp_status) }
#define XMUL0_F(x, y, fp_status)   {  float32_mul(x.p0, y.p0, fp_status),  float32_mul(x.p0, y.p1, fp_status) }
#define XMUL0_D(x, y, fp_status)   {  float64_mul(x.p0, y.p0, fp_status),  float64_mul(x.p0, y.p1, fp_status) }
#define XMUL0C_BF(x, y, fp_status) { NMUL_BF(x.p0, y.p1, fp_status), bfloat16_mul(x.p0, y.p0, fp_status) }
#define XMUL0C_F(x, y, fp_status)  {  NMUL_F(x.p0, y.p1, fp_status),  float32_mul(x.p0, y.p0, fp_status) }
#define XMUL0C_D(x, y, fp_status)  {  NMUL_D(x.p0, y.p1, fp_status),  float64_mul(x.p0, y.p0, fp_status) }

// XXX - Use MADD_{BF,F,D}, etc. in this block?
#define XMADD0_BF(x, y, z, fp_status, fp_status2)    { bfloat16_muladd(x.p0, y.p0, z.p0, 0, fp_status),                                                   bfloat16_muladd(x.p0, y.p1, z.p1, 0, fp_status2) }
#define XMADD0_F(x, y, z, fp_status, fp_status2)     {  float32_muladd(x.p0, y.p0, z.p0, 0, fp_status),                                                    float32_muladd(x.p0, y.p1, z.p1, 0, fp_status2) }
#define XMADD0_D(x, y, z, fp_status, fp_status2)     {  float64_muladd(x.p0, y.p0, z.p0, 0, fp_status),                                                    float64_muladd(x.p0, y.p1, z.p1, 0, fp_status2) }
#define XMADD0C_BF(x, y, z, fp_status, fp_status2)   { bfloat16_muladd(x.p0, y.p1, z.p0, float_muladd_negate_product, fp_status),                         bfloat16_muladd(x.p0, y.p0, z.p1, 0, fp_status2) }
#define XMADD0C_F(x, y, z, fp_status, fp_status2)    {  float32_muladd(x.p0, y.p1, z.p0, float_muladd_negate_product, fp_status),                          float32_muladd(x.p0, y.p0, z.p1, 0, fp_status2) }
#define XMADD0C_D(x, y, z, fp_status, fp_status2)    {  float64_muladd(x.p0, y.p1, z.p0, float_muladd_negate_product, fp_status),                          float64_muladd(x.p0, y.p0, z.p1, 0, fp_status2) }
#define XMADD0I_BF(x, y, z, fp_status, fp_status2)   { bfloat16_muladd(x.p0, y.p0, z.p1, float_muladd_negate_c, fp_status),                               bfloat16_muladd(x.p0, y.p1, z.p0, 0, fp_status2) }
#define XMADD0I_F(x, y, z, fp_status, fp_status2)    {  float32_muladd(x.p0, y.p0, z.p1, float_muladd_negate_c, fp_status),                                float32_muladd(x.p0, y.p1, z.p0, 0, fp_status2) }
#define XMADD0I_D(x, y, z, fp_status, fp_status2)    {  float64_muladd(x.p0, y.p0, z.p1, float_muladd_negate_c, fp_status),                                float64_muladd(x.p0, y.p1, z.p0, 0, fp_status2) }
#define XMADD0IC_BF(x, y, z, fp_status, fp_status2)  { bfloat16_muladd(x.p0, y.p1, z.p1, float_muladd_negate_product | float_muladd_negate_c, fp_status), bfloat16_muladd(x.p0, y.p0, z.p0, 0, fp_status2) }
#define XMADD0IC_F(x, y, z, fp_status, fp_status2)   {  float32_muladd(x.p0, y.p1, z.p1, float_muladd_negate_product | float_muladd_negate_c, fp_status),  float32_muladd(x.p0, y.p0, z.p0, 0, fp_status2) }
#define XMADD0IC_D(x, y, z, fp_status, fp_status2)   {  float64_muladd(x.p0, y.p1, z.p1, float_muladd_negate_product | float_muladd_negate_c, fp_status),  float64_muladd(x.p0, y.p0, z.p0, 0, fp_status2) }
#define XMADD90_BF(x, y, z, fp_status, fp_status2)   { bfloat16_muladd(x.p1, y.p1, z.p0, float_muladd_negate_product, fp_status),                         bfloat16_muladd(x.p1, y.p0, z.p1, 0, fp_status2) }
#define XMADD90_F(x, y, z, fp_status, fp_status2)    {  float32_muladd(x.p1, y.p1, z.p0, float_muladd_negate_product, fp_status),                          float32_muladd(x.p1, y.p0, z.p1, 0, fp_status2) }
#define XMADD90_D(x, y, z, fp_status, fp_status2)    {  float64_muladd(x.p1, y.p1, z.p0, float_muladd_negate_product, fp_status),                          float64_muladd(x.p1, y.p0, z.p1, 0, fp_status2) }
#define XNMADD90C_BF(x, y, z, fp_status, fp_status2) { bfloat16_muladd(x.p1, y.p0, z.p0, float_muladd_negate_product, fp_status),                         bfloat16_muladd(x.p1, y.p1, z.p1, float_muladd_negate_product, fp_status2) }
#define XNMADD90C_F(x, y, z, fp_status, fp_status2)  {  float32_muladd(x.p1, y.p0, z.p0, float_muladd_negate_product, fp_status),                          float32_muladd(x.p1, y.p1, z.p1, float_muladd_negate_product, fp_status2) }
#define XNMADD90C_D(x, y, z, fp_status, fp_status2)  {  float64_muladd(x.p1, y.p0, z.p0, float_muladd_negate_product, fp_status),                          float64_muladd(x.p1, y.p1, z.p1, float_muladd_negate_product, fp_status2) }
#define XMSUB0_BF(x, y, z, fp_status, fp_status2)    { bfloat16_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status),                               bfloat16_muladd(x.p0, y.p1, z.p1, float_muladd_negate_c, fp_status2) }
#define XMSUB0_F(x, y, z, fp_status, fp_status2)     {  float32_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status),                                float32_muladd(x.p0, y.p1, z.p1, float_muladd_negate_c, fp_status2) }
#define XMSUB0_D(x, y, z, fp_status, fp_status2)     {  float64_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status),                                float64_muladd(x.p0, y.p1, z.p1, float_muladd_negate_c, fp_status2) }
#define XMSUB0C_BF(x, y, z, fp_status, fp_status2)   { bfloat16_muladd(x.p0, y.p1, z.p0, float_muladd_negate_product | float_muladd_negate_c, fp_status), bfloat16_muladd(x.p0, y.p0, z.p1, float_muladd_negate_c, fp_status2) }
#define XMSUB0C_F(x, y, z, fp_status, fp_status2)    {  float32_muladd(x.p0, y.p1, z.p0, float_muladd_negate_product | float_muladd_negate_c, fp_status),  float32_muladd(x.p0, y.p0, z.p1, float_muladd_negate_c, fp_status2) }
#define XMSUB0C_D(x, y, z, fp_status, fp_status2)    {  float64_muladd(x.p0, y.p1, z.p0, float_muladd_negate_product | float_muladd_negate_c, fp_status),  float64_muladd(x.p0, y.p0, z.p1, float_muladd_negate_c, fp_status2) }
#define XMSUB0I_BF(x, y, z, fp_status, fp_status2)   { bfloat16_muladd(x.p0, y.p0, z.p1, 0, fp_status),                                                   bfloat16_muladd(x.p0, y.p1, z.p0, float_muladd_negate_c, fp_status2) }
#define XMSUB0I_F(x, y, z, fp_status, fp_status2)    {  float32_muladd(x.p0, y.p0, z.p1, 0, fp_status),                                                    float32_muladd(x.p0, y.p1, z.p0, float_muladd_negate_c, fp_status2) }
#define XMSUB0I_D(x, y, z, fp_status, fp_status2)    {  float64_muladd(x.p0, y.p0, z.p1, 0, fp_status),                                                    float64_muladd(x.p0, y.p1, z.p0, float_muladd_negate_c, fp_status2) }
#define XMSUB0IC_BF(x, y, z, fp_status, fp_status2)  { bfloat16_muladd(x.p0, y.p1, z.p1, float_muladd_negate_product, fp_status),                         bfloat16_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status2) }
#define XMSUB0IC_F(x, y, z, fp_status, fp_status2)   {  float32_muladd(x.p0, y.p1, z.p1, float_muladd_negate_product, fp_status),                          float32_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status2) }
#define XMSUB0IC_D(x, y, z, fp_status, fp_status2)   {  float64_muladd(x.p0, y.p1, z.p1, float_muladd_negate_product, fp_status),                          float64_muladd(x.p0, y.p0, z.p0, float_muladd_negate_c, fp_status2) }
#define XNMSUB90_BF(x, y, z, fp_status, fp_status2)  { bfloat16_muladd(x.p1, y.p1, z.p0, float_muladd_negate_c, fp_status),                               bfloat16_muladd(x.p1, y.p0, z.p1, float_muladd_negate_product | float_muladd_negate_c, fp_status2) }
#define XNMSUB90_F(x, y, z, fp_status, fp_status2)   {  float32_muladd(x.p1, y.p1, z.p0, float_muladd_negate_c, fp_status),                                float32_muladd(x.p1, y.p0, z.p1, float_muladd_negate_product | float_muladd_negate_c, fp_status2) }
#define XNMSUB90_D(x, y, z, fp_status, fp_status2)   {  float64_muladd(x.p1, y.p1, z.p0, float_muladd_negate_c, fp_status),                                float64_muladd(x.p1, y.p0, z.p1, float_muladd_negate_product | float_muladd_negate_c, fp_status2) }
#define XMSUB90C_BF(x, y, z, fp_status, fp_status2)  { bfloat16_muladd(x.p1, y.p0, z.p0, float_muladd_negate_c, fp_status),                               bfloat16_muladd(x.p1, y.p1, z.p1, float_muladd_negate_c, fp_status2) }
#define XMSUB90C_F(x, y, z, fp_status, fp_status2)   {  float32_muladd(x.p1, y.p0, z.p0, float_muladd_negate_c, fp_status),                                float32_muladd(x.p1, y.p1, z.p1, float_muladd_negate_c, fp_status2) }
#define XMSUB90C_D(x, y, z, fp_status, fp_status2)   {  float64_muladd(x.p1, y.p0, z.p0, float_muladd_negate_c, fp_status),                                float64_muladd(x.p1, y.p1, z.p1, float_muladd_negate_c, fp_status2) }

#define XADDSUB_BF(x, y, fp_status) { bfloat16_add(x.p0, y.p0, fp_status), bfloat16_sub(x.p1, y.p1, fp_status) }
#define XADDSUB_F(x, y, fp_status)  {  float32_add(x.p0, y.p0, fp_status),  float32_sub(x.p1, y.p1, fp_status) }
#define XADDSUB_D(x, y, fp_status)  {  float64_add(x.p0, y.p0, fp_status),  float64_sub(x.p1, y.p1, fp_status) }
#define XSUBADD_BF(x, y, fp_status) { bfloat16_sub(x.p0, y.p0, fp_status), bfloat16_add(x.p1, y.p1, fp_status) }
#define XSUBADD_F(x, y, fp_status)  {  float32_sub(x.p0, y.p0, fp_status),  float32_add(x.p1, y.p1, fp_status) }
#define XSUBADD_D(x, y, fp_status)  {  float64_sub(x.p0, y.p0, fp_status),  float64_add(x.p1, y.p1, fp_status) }

#define MMADD_BF(a, b, c, i, j, inner, fp_status)              \
   ({                                                          \
       float32 acc = c;                                        \
                                                               \
       for (unsigned k = 0; k < inner; k++)                    \
           acc = float32_muladd((uint32_t)a.u16[i * inner + k] << 16,  \
                                (uint32_t)b.u16[j * inner + k] << 16,  \
                                acc, 0, fp_status);                    \
       acc;                                                    \
   })

#define MMADD_F(a, b, c, i, j, inner, fp_status)               \
   ({                                                          \
       float32 acc = c;                                        \
                                                               \
       for (unsigned k = 0; k < inner; k++)                    \
           acc = float32_muladd(a.u32[i * inner + k], b.u32[j * inner + k], acc, 0, fp_status); \
       acc;                                                    \
   })

#define MMADD_D(a, b, c, i, j, inner, fp_status)               \
   ({                                                          \
       float64 acc = c;                                        \
                                                               \
       for (unsigned k = 0; k < inner; k++)                    \
           acc = float64_muladd(a.u64[i * inner + k], b.u64[j * inner + k], acc, 0, fp_status); \
       acc;                                                    \
   })

#define NMUL_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_mul(bfloat16_chs(x), y, fp_status))
#define NMUL_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_mul( float32_chs(x), y, fp_status))
#define NMUL_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_mul( float64_chs(x), y, fp_status))

#define AMUL_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_mul(bfloat16_abs(x), y, fp_status))
#define AMUL_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_mul( float32_abs(x), y, fp_status))
#define AMUL_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_mul( float64_abs(x), y, fp_status))
#define NAMUL_BF(x, y, fp_status) (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_mul(bfloat16_set_sign(x, 1), y, fp_status))
#define NAMUL_F(x, y, fp_status)  ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_mul( float32_set_sign(x, 1), y, fp_status))
#define NAMUL_D(x, y, fp_status)  ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_mul( float64_set_sign(x, 1), y, fp_status))
#define XAMUL_BF(x, y, fp_status)  (bfloat16_unordered_quiet(x, y, fp_status) ? bfloat16_add(x, y, fp_status) : bfloat16_mul(x,         bfloat16_abs(y), fp_status))
#define XAMUL_F(x, y, fp_status)    (float32_unordered_quiet(x, y, fp_status) ?  float32_add(x, y, fp_status) :  float32_mul(x,          float32_abs(y), fp_status))
#define XAMUL_D(x, y, fp_status)    (float64_unordered_quiet(x, y, fp_status) ?  float64_add(x, y, fp_status) :  float64_mul(x,          float64_abs(y), fp_status))
#define XNAMUL_BF(x, y, fp_status) (bfloat16_unordered_quiet(x, y, fp_status) ? bfloat16_add(x, y, fp_status) : bfloat16_mul(x, bfloat16_set_sign(y, 1), fp_status))
#define XNAMUL_F(x, y, fp_status)   (float32_unordered_quiet(x, y, fp_status) ?  float32_add(x, y, fp_status) :  float32_mul(x,  float32_set_sign(y, 1), fp_status))
#define XNAMUL_D(x, y, fp_status)   (float64_unordered_quiet(x, y, fp_status) ?  float64_add(x, y, fp_status) :  float64_mul(x,  float64_set_sign(y, 1), fp_status))

#define NADD_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_add(bfloat16_chs(x), y, fp_status))
#define NADD_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_add( float32_chs(x), y, fp_status))
#define NADD_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_add( float64_chs(x), y, fp_status))
#define NSUB_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_sub(bfloat16_chs(x), y, fp_status))
#define NSUB_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_sub( float32_chs(x), y, fp_status))
#define NSUB_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_sub( float64_chs(x), y, fp_status))
#define NDIV_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_div(bfloat16_chs(x), y, fp_status))
#define NDIV_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_div( float32_chs(x), y, fp_status))
#define NDIV_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_div( float64_chs(x), y, fp_status))
#define SUBA_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_sub(bfloat16_abs(x), bfloat16_abs(y), fp_status))
#define SUBA_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_sub( float32_abs(x),  float32_abs(y), fp_status))
#define SUBA_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_sub( float64_abs(x),  float64_abs(y), fp_status))
#define ADDA_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_add(bfloat16_abs(x), bfloat16_abs(y), fp_status))
#define ADDA_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_add( float32_abs(x),  float32_abs(y), fp_status))
#define ADDA_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_add( float64_abs(x),  float64_abs(y), fp_status))
#define ADIF_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_is_infinity(x) && bfloat16_is_infinity(y) && bfloat16_is_neg(x) == bfloat16_is_neg(y) ? bfloat16_sub(x, y, fp_status) : bfloat16_abs(bfloat16_sub(x, y, fp_status)))
#define ADIF_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_is_infinity(x) &&  float32_is_infinity(y) &&  float32_is_neg(x) ==  float32_is_neg(y) ?  float32_sub(x, y, fp_status) :  float32_abs( float32_sub(x, y, fp_status)))
#define ADIF_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_is_infinity(x) &&  float64_is_infinity(y) &&  float64_is_neg(x) ==  float64_is_neg(y) ?  float64_sub(x, y, fp_status) :  float64_abs( float64_sub(x, y, fp_status)))
#define ASUM_BF(x, y, fp_status)  (bfloat16_is_any_nan(x) || bfloat16_is_any_nan(y) ? bfloat16_add(x, y, fp_status) : bfloat16_is_infinity(x) && bfloat16_is_infinity(y) && bfloat16_is_neg(x) != bfloat16_is_neg(y) ? bfloat16_add(x, y, fp_status) : bfloat16_abs(bfloat16_add(x, y, fp_status)))
#define ASUM_F(x, y, fp_status)   ( float32_is_any_nan(x) ||  float32_is_any_nan(y) ?  float32_add(x, y, fp_status) :  float32_is_infinity(x) &&  float32_is_infinity(y) &&  float32_is_neg(x) !=  float32_is_neg(y) ?  float32_add(x, y, fp_status) :  float32_abs( float32_add(x, y, fp_status)))
#define ASUM_D(x, y, fp_status)   ( float64_is_any_nan(x) ||  float64_is_any_nan(y) ?  float64_add(x, y, fp_status) :  float64_is_infinity(x) &&  float64_is_infinity(y) &&  float64_is_neg(x) !=  float64_is_neg(y) ?  float64_add(x, y, fp_status) :  float64_abs( float64_add(x, y, fp_status)))

#define MULX_BF(x, y, imm, i, fp_status)  bfloat16_scalbn(bfloat16_mul(x, y, fp_status), imm, fp_status)
#define MULX_F(x, y, imm, i, fp_status)    float32_scalbn( float32_mul(x, y, fp_status), imm, fp_status)
#define MULX_D(x, y, imm, i, fp_status)    float64_scalbn( float64_mul(x, y, fp_status), imm, fp_status)
// XXX - These next 3 aren't correct since they can change the sign of an input NaN
#define NMULX_BF(x, y, imm, i, fp_status) bfloat16_scalbn(bfloat16_mul(bfloat16_chs(x), y, fp_status), imm, fp_status)
#define NMULX_F(x, y, imm, i, fp_status)   float32_scalbn( float32_mul( float32_chs(x), y, fp_status), imm, fp_status)
#define NMULX_D(x, y, imm, i, fp_status)   float64_scalbn( float64_mul( float64_chs(x), y, fp_status), imm, fp_status)

#define CPYS_BF(x, y, fp_status) ((y & 0x8000ULL) | (x & 0x7FFFULL))
#define CPYS_F(x, y, fp_status)  ((y & 0x80000000ULL) | (x & 0x7FFFFFFFULL))
#define CPYS_D(x, y, fp_status)  ((y & 0x8000000000000000ULL) | (x & 0x7FFFFFFFFFFFFFFFULL))

#define CPYSN_BF(x, y, fp_status) ((~y & 0x8000ULL) | (x & 0x7FFFULL))
#define CPYSN_F(x, y, fp_status)  ((~y & 0x80000000ULL) | (x & 0x7FFFFFFFULL))
#define CPYSN_D(x, y, fp_status)  ((~y & 0x8000000000000000ULL) | (x & 0x7FFFFFFFFFFFFFFFULL))

#define CPYSX_BF(x, y, fp_status) ((y & 0x8000ULL) ^ (x))
#define CPYSX_F(x, y, fp_status)  ((y & 0x80000000ULL) ^ (x))
#define CPYSX_D(x, y, fp_status)  ((y & 0x8000000000000000ULL) ^ (x))

#define CPYSE_BF(x, y, fp_status) ((y & 0xFF80ULL) | (x & 0x7FULL))
#define CPYSE_F(x, y, fp_status)  ((y & 0xFF800000ULL) | (x & 0x7FFFFFULL))
#define CPYSE_D(x, y, fp_status)  ((y & 0xFFF0000000000000ULL) | (x & 0xFFFFFFFFFFFFFULL))

#define NABS_BF(x) bfloat16_set_sign(x, 1)
#define NABS_F(x) float32_set_sign(x, 1)
#define NABS_D(x) float64_set_sign(x, 1)
#define SQRT_BF(x, fp_status) sqrt_bf(x, fp_status)
#define SQRT_F(x, fp_status) sqrt_f(x, fp_status)
#define SQRT_D(x, fp_status) sqrt_d(x, fp_status)
#define RSQRT_BF(x, fp_status) rsqrt_bf(x, fp_status)
#define RSQRT_F(x, fp_status) rsqrt_f(x, fp_status)
#define RSQRT_D(x, fp_status) rsqrt_d(x, fp_status)
#define RECIP_BF(x, fp_status) recip_bf(x, fp_status)
#define RECIP_F(x, fp_status) recip_f(x, fp_status)
#define RECIP_D(x, fp_status) recip_d(x, fp_status)

#define GETEXP_BF(x, fp_status) do_getexp_bf(x, fp_status)
#define GETEXP_F(x, fp_status) do_getexp_f(x, fp_status)
#define GETEXP_D(x, fp_status) do_getexp_d(x, fp_status)

// Note that scale is not passed to the do_roundxxx functions, but the caller of these macros
// also call functions like float64_to_uint32_scalbn which want a scale passed
#define CVT_W2N(x, rmode, scale, fp_status)    do_roundu32_n(x, rmode, fp_status)
#define CVTS_W2N(x, rmode, scale, fp_status)   do_roundi32_n(x, rmode, fp_status)
#define CVT_W2F(x, rmode, scale, fp_status)    do_roundu32_f(x, rmode, fp_status)
#define CVTS_W2F(x, rmode, scale, fp_status)   do_roundi32_f(x, rmode, fp_status)
#define CVT_W2BF(x, rmode, scale, fp_status)   do_roundu32_bf(x, rmode, fp_status)
#define CVTS_W2BF(x, rmode, scale, fp_status)  do_roundi32_bf(x, rmode, fp_status)
#define CVT_L2F(x, rmode, scale, fp_status)    do_roundu64_f(x, rmode, fp_status)
#define CVTS_L2F(x, rmode, scale, fp_status)   do_roundi64_f(x, rmode, fp_status)
#define CVT_L2D(x, rmode, scale, fp_status)    do_roundu64_d(x, rmode, fp_status)
#define CVTS_L2D(x, rmode, scale, fp_status)   do_roundi64_d(x, rmode, fp_status)
#define CVT_D2F(x, rmode, scale, fp_status)    do_roundd_f(x, rmode, fp_status)
#define CVT_F2N(x, rmode, scale, fp_status)    do_roundf_n(x, rmode, false, fp_status)
#define CVT_F2BF(x, rmode, scale, fp_status)   do_roundf_n(x, rmode, true, fp_status)
#define CVT_BF2OF(x, rmode, scale, fp_status)  do_roundbf_of(x, rmode, fp_status)
#define CVT_BF2OG(x, rmode, scale, fp_status)  do_roundbf_og(x, rmode, fp_status)
#define CVT_F2OF(x, rmode, scale, fp_status)   do_roundf_of(x, rmode, fp_status)
#define CVT_F2OG(x, rmode, scale, fp_status)   do_roundf_og(x, rmode, fp_status)

#define CVT_N2F(x, fp_status)      float16_to_float32(x, true, fp_status)
#define CVT_BF2F(x, fp_status)     bfloat16_to_float32(x, fp_status)

#define CVT_OF2BF(x, fp_status)    hfloat8_to_bfloat16(x, fp_status)
#define CVT_OG2BF(x, fp_status)    bfloat8_to_bfloat16(x, fp_status)

#define CVT_OF2F(x, fp_status)     hfloat8_to_float32(x, fp_status)
#define CVT_OG2F(x, fp_status)     bfloat8_to_float32(x, fp_status)

#define ROUND_BF(x, rmode, scale, fp_status)  do_roundbf(x, rmode, fp_status, true)
#define ROUND_F(x, rmode, scale, fp_status)   do_roundf(x,  rmode, fp_status, true)
#define ROUND_D(x, rmode, scale, fp_status)   do_round(x,   rmode, fp_status, true)
#define ROUNDI_BF(x, rmode, scale, fp_status) do_roundbf(x, rmode, fp_status, false)
#define ROUNDI_F(x, rmode, scale, fp_status)  do_roundf(x,  rmode, fp_status, false)
#define ROUNDI_D(x, rmode, scale, fp_status)  do_round(x,   rmode, fp_status, false)

#define RSCALE_BF(x, press, rmode, scale, fp_status)  do_rscalebf(x, press, rmode, fp_status, true)
#define RSCALE_F(x, press, rmode, scale, fp_status)   do_rscalef(x,  press, rmode, fp_status, true)
#define RSCALE_D(x, press, rmode, scale, fp_status)   do_rscale(x,   press, rmode, fp_status, true)
#define RSCALEI_BF(x, press, rmode, scale, fp_status) do_rscalebf(x, press, rmode, fp_status, false)
#define RSCALEI_F(x, press, rmode, scale, fp_status)  do_rscalef(x,  press, rmode, fp_status, false)
#define RSCALEI_D(x, press, rmode, scale, fp_status)  do_rscale(x,   press, rmode, fp_status, false)

#define REDUCE_BF(x, press, rmode, scale, fp_status)  do_reducebf(x, press, rmode, fp_status, true)
#define REDUCE_F(x, press, rmode, scale, fp_status)   do_reducef(x,  press, rmode, fp_status, true)
#define REDUCE_D(x, press, rmode, scale, fp_status)   do_reduce(x,   press, rmode, fp_status, true)
#define REDUCEI_BF(x, press, rmode, scale, fp_status) do_reducebf(x, press, rmode, fp_status, false)
#define REDUCEI_F(x, press, rmode, scale, fp_status)  do_reducef(x,  press, rmode, fp_status, false)
#define REDUCEI_D(x, press, rmode, scale, fp_status)  do_reduce(x,   press, rmode, fp_status, false)

#define VSCALE_BF(x, y, fp_status) bfloat16_scalbn(x, (signed short)y, fp_status)
#define VSCALE_F(x, y, fp_status)  float32_scalbn(x,                y, fp_status)
#define VSCALE_D(x, y, fp_status)  float64_scalbn(x,                y, fp_status)

#define VNSCALE_BF(x, y, fp_status) bfloat16_is_any_nan(x)              \
                                        ? bfloat16_add(x, 0, fp_status) \
                                        : bfloat16_scalbn(bfloat16_chs(x), (signed short)y, fp_status)
#define VNSCALE_F(x, y, fp_status)  float32_is_any_nan(x)               \
                                        ? float32_add(x, 0, fp_status)  \
                                        : float32_scalbn(float32_chs(x),                 y, fp_status)
#define VNSCALE_D(x, y, fp_status)  float64_is_any_nan(x)               \
                                        ? float64_add(x, 0, fp_status)  \
                                        : float64_scalbn(float64_chs(x),                 y, fp_status)

/*
 * ---- scalar FP helpers, moved verbatim from fpu_helper.c ----
 *
 * A scalar FP instruction operates on the same vector register file as its
 * vector counterpart, just on element 0, so the two are the same operation and
 * share one implementation: each body below is CHECK() around the very value
 * macro the vector helper is generated from (issue #431).  Where a macro takes
 * an element index or a scale it does not read, the scalar passes 0.
 *
 * CHECK() therefore covers every path, the NaN and infinity arms included --
 * which is a change of behaviour for fadif/fasum, whose open-coded arms used to
 * return early and so delivered no FP fault on a signaling NaN or on infinities
 * that cancel, while the vector form of the same op already faulted.
 *
 * What stayed in fpu_helper.c is the FCSR/rounding-mode/exception-mask
 * plumbing and maybe_raise_fpe() -- CPU control state, not vector register
 * file work.
 */

uint64_t helper_fmadd_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(MADD_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmadd_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(MADD_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmadd_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(MADD_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famadd_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMADD_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famadd_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMADD_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famadd_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMADD_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmadd_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMADD_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmadd_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMADD_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmadd_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMADD_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamadd_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMADD_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamadd_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMADD_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamadd_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMADD_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmsub_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(MSUB_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmsub_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(MSUB_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmsub_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(MSUB_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famsub_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMSUB_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famsub_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMSUB_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famsub_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMSUB_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmsub_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMSUB_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmsub_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMSUB_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmsub_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2,
                         uint64_t frs3)
{
    CHECK(NMSUB_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamsub_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2,
                          uint64_t frs3)
{
    CHECK(NAMSUB_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamsub_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2,
                          uint64_t frs3)
{
    CHECK(NAMSUB_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamsub_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2,
                          uint64_t frs3)
{
    CHECK(NAMSUB_D(frs1, frs2, frs3, 0, &env->fp_status));
}

/*
 * The immediate forms below expand the value macros themselves rather than
 * calling the register-form helper: CHECK()'s GETPC() must be evaluated in
 * the helper frame TCG called into (see fp-check.h), and a delegating call
 * evaluates it one frame deeper -- which reports a stale fault PC whenever
 * the compiler does not turn the wrapper into a tail call (it does not in
 * --enable-debug builds; tests/tcg/tachyum/test-fp-fault-pc.c is the
 * regression test).
 */

uint64_t helper_fmaddi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MADD_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fmaddi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MADD_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fmaddi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MADD_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnmaddi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMADD_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnmaddi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMADD_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnmaddi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMADD_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_famaddi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(AMADD_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_famaddi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(AMADD_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_famaddi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(AMADD_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnamaddi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NAMADD_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnamaddi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NAMADD_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnamaddi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NAMADD_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fmsubi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MSUB_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fmsubi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MSUB_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fmsubi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MSUB_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnmsubi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMSUB_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnmsubi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMSUB_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnmsubi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMSUB_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_famsubi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(AMSUB_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_famsubi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(AMSUB_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_famsubi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(AMSUB_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnamsubi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NAMSUB_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnamsubi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NAMSUB_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fnamsubi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NAMSUB_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_fmulx_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MULX_BF(frs1, frs2, imm, 0, &env->fp_status));
}

uint64_t helper_fmulx_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MULX_F(frs1, frs2, imm, 0, &env->fp_status));
}

uint64_t helper_fmulx_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(MULX_D(frs1, frs2, imm, 0, &env->fp_status));
}

uint64_t helper_fnmulx_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMULX_BF(frs1, frs2, imm, 0, &env->fp_status));
}

uint64_t helper_fnmulx_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMULX_F(frs1, frs2, imm, 0, &env->fp_status));
}

uint64_t helper_fnmulx_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(NMULX_D(frs1, frs2, imm, 0, &env->fp_status));
}

uint64_t helper_fmiadd_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(MADD_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmiadd_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(MADD_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmiadd_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(MADD_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmiadd_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMADD_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmiadd_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMADD_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmiadd_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMADD_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famiadd_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMADD_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famiadd_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMADD_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famiadd_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMADD_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamiadd_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMADD_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamiadd_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMADD_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamiadd_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMADD_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmisub_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(MSUB_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmisub_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(MSUB_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmisub_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(MSUB_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmisub_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMSUB_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmisub_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMSUB_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnmisub_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NMSUB_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famisub_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMSUB_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famisub_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMSUB_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_famisub_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(AMSUB_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamisub_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMSUB_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamisub_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMSUB_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fnamisub_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(NAMSUB_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_fmiaddi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(MADD_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fmiaddi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(MADD_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fmiaddi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(MADD_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnmiaddi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NMADD_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnmiaddi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NMADD_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnmiaddi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NMADD_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_famiaddi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(AMADD_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_famiaddi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(AMADD_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_famiaddi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(AMADD_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnamiaddi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NAMADD_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnamiaddi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NAMADD_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnamiaddi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NAMADD_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fmisubi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(MSUB_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fmisubi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(MSUB_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fmisubi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(MSUB_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnmisubi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NMSUB_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnmisubi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NMSUB_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnmisubi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NMSUB_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_famisubi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(AMSUB_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_famisubi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(AMSUB_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_famisubi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(AMSUB_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnamisubi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NAMSUB_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnamisubi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NAMSUB_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fnamisubi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(NAMSUB_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fadd_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2) { CHECK(bfloat16_add(frs1, frs2, &env->fp_status)); }
uint64_t helper_fadd_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)  {  CHECK(float32_add(frs1, frs2, &env->fp_status)); }
uint64_t helper_fadd_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)  {  CHECK(float64_add(frs1, frs2, &env->fp_status)); }

uint64_t helper_fsub_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2) { CHECK(bfloat16_sub(frs1, frs2, &env->fp_status)); }
uint64_t helper_fsub_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)  {  CHECK(float32_sub(frs1, frs2, &env->fp_status)); }
uint64_t helper_fsub_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)  {  CHECK(float64_sub(frs1, frs2, &env->fp_status)); }

uint64_t helper_fnadd_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NADD_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnadd_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NADD_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fsuba_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(SUBA_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fsuba_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(SUBA_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fadda_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ADDA_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fadda_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ADDA_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnsub_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NSUB_BF(frs1, frs2, &env->fp_status));
}

// XXX - Rename to helper_fnsub_f?
uint64_t helper_fnsub_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NSUB_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fadif_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ADIF_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fadif_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ADIF_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fasum_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ASUM_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fasum_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ASUM_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fmul_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(bfloat16_mul(frs1, frs2, &env->fp_status));
}

uint64_t helper_fmul_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(float32_mul(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnmul_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NMUL_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnmul_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NMUL_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_famul_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMUL_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_famul_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMUL_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnamul_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NAMUL_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnamul_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NAMUL_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fdiv_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(float32_div(frs1, frs2, &env->fp_status));
}

uint64_t helper_fdiv_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(bfloat16_div(frs1, frs2, &env->fp_status));
}

uint64_t helper_fndiv_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NDIV_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fndiv_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NDIV_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_fsqrtf_s(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(float32_sqrt(frs1, &env->fp_status));
}

uint64_t helper_fmin_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(MIN_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_fmax_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(MAX_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_famin_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMIN_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_famax_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMAX_BF(frs1, frs2, &env->fp_status));
}

/* Call fminimum_num if available */
uint64_t helper_fminn_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_bfloat16_minimum_number(frs1, frs2, &env->fp_status));
}

/* Call fmaximum_num if available */
uint64_t helper_fmaxn_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_bfloat16_maximum_number(frs1, frs2, &env->fp_status));
}

/* Call fminimum_mag_num if available */
uint64_t helper_fminmn_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_bfloat16_minimum_magnitude_number(frs1, frs2, &env->fp_status));
}

/* Call fmaximum_mag_num if available */
uint64_t helper_fmaxmn_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_bfloat16_maximum_magnitude_number(frs1, frs2, &env->fp_status));
}

// XXX - There is also an unused helper fminf32
uint64_t helper_fmin_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(MIN_F(frs1, frs2, &env->fp_status));
}

// XXX - There is also an unused helper fmaxf32
uint64_t helper_fmax_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(MAX_F(frs1, frs2, &env->fp_status));
}

/* Call fminimum_num if available */
// XXX - There is also an unused helper fminnf32
uint64_t helper_fminn_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_float32_minimum_number(frs1, frs2, &env->fp_status));
}

/* Call fmaximum_num if available */
// XXX - There is also an unused helper fmaxnf32
uint64_t helper_fmaxn_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_float32_maximum_number(frs1, frs2, &env->fp_status));
}

/* Call fminimum_mag_num if available */
// XXX - There is also an unused helper fminmnf32
uint64_t helper_fminmn_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_float32_minimum_magnitude_number(frs1, frs2, &env->fp_status));
}

/* Call fmaximum_mag_num if available */
// XXX - There is also an unused helper fmaxmnf32
uint64_t helper_fmaxmn_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_float32_maximum_magnitude_number(frs1, frs2, &env->fp_status));
}

// XXX - There is also an unused helper faminf32
uint64_t helper_famin_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMIN_F(frs1, frs2, &env->fp_status));
}

// XXX - There is also an unused helper famaxf32
uint64_t helper_famax_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMAX_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_frecip_bf(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(RECIP_BF(frs1, &env->fp_status));
}

uint64_t helper_frecip_f(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(RECIP_F(frs1, &env->fp_status));
}

uint64_t helper_frsqrt_f(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(RSQRT_F(frs1, &env->fp_status));
}

uint64_t helper_frsqrt_bf(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(RSQRT_BF(frs1, &env->fp_status));
}

uint64_t helper_fsqrt_bf(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(SQRT_BF(frs1, &env->fp_status));
}

uint64_t helper_fsqrt_s(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(SQRT_F(frs1, &env->fp_status));
}

uint64_t helper_fround_bf(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)  { CHECK(ROUND_BF(frs1, rmode, 0, &env->fp_status)); }
uint64_t helper_froundi_bf(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode) { CHECK(ROUNDI_BF(frs1, rmode, 0, &env->fp_status)); }
uint64_t helper_fround_f(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)  { CHECK(ROUND_F(frs1, rmode, 0, &env->fp_status)); }
uint64_t helper_froundi_f(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode) { CHECK(ROUNDI_F(frs1, rmode, 0, &env->fp_status)); }
uint64_t helper_fround_d(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)  { CHECK(ROUND_D(frs1, rmode, 0, &env->fp_status)); }
uint64_t helper_froundi_d(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode) { CHECK(ROUNDI_D(frs1, rmode, 0, &env->fp_status)); }

/*
 * The F<cc> / F<cc>Z scalar compare families moved to vrf_cmp_fp_helper.c
 * (issue #374), where they are generated from the same per-CC table as their
 * vector counterparts -- which also answers the standing "these helpers are
 * very repetitive, use some macros" note that used to sit here.
 */

uint64_t helper_fnadd_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NADD_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_fsuba_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(SUBA_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_fadda_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ADDA_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnsub_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NSUB_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_fadif_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ADIF_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_fasum_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(ASUM_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_fmul_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(float64_mul(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnmul_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NMUL_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_famul_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMUL_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_fnamul_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NAMUL_D(frs1, frs2, &env->fp_status));
}

/*
 * xf* scalar FMA/mul variants: same as the non-x fa / fna helpers, but the absolute
 * value (fasb) is taken on the second multiplicand (frs2) instead of the first.
 * The NaN path is identical to the non-x variant (original operands), matching
 * the binutils sim oracle (EXEC_XAMADD_X = FMADD(a, |b|, c)).
 */
uint64_t helper_xfamul_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(XAMUL_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_xfamul_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(XAMUL_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_xfamul_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(XAMUL_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_xfnamul_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(XNAMUL_BF(frs1, frs2, &env->fp_status));
}

uint64_t helper_xfnamul_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(XNAMUL_F(frs1, frs2, &env->fp_status));
}

uint64_t helper_xfnamul_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(XNAMUL_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_xfamadd_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMADD_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamadd_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMADD_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamadd_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMADD_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamsub_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMSUB_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamsub_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMSUB_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamsub_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMSUB_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamadd_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMADD_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamadd_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMADD_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamadd_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMADD_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamsub_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMSUB_BF(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamsub_s(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMSUB_F(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamsub_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMSUB_D(frs1, frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamaddi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XAMADD_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfamaddi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XAMADD_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfamaddi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XAMADD_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfamsubi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XAMSUB_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfamsubi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XAMSUB_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfamsubi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XAMSUB_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfnamaddi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XNAMADD_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfnamaddi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XNAMADD_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfnamaddi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XNAMADD_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfnamsubi_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XNAMSUB_BF(frs1, frs2, get_fp16_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfnamsubi_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XNAMSUB_F(frs1, frs2, get_fp32_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfnamsubi_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2, uint64_t imm)
{
    CHECK(XNAMSUB_D(frs1, frs2, get_fp64_constant_imm(imm), 0, &env->fp_status));
}

uint64_t helper_xfamiadd_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMADD_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamiadd_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMADD_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamiadd_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMADD_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamiadd_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMADD_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamiadd_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMADD_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamiadd_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMADD_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamisub_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMSUB_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamisub_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMSUB_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamisub_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XAMSUB_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamisub_bf(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMSUB_BF(get_fp16_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamisub_f(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMSUB_F(get_fp32_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfnamisub_d(CPUTACHYUMState *env, uint64_t imm, uint64_t frs2, uint64_t frs3)
{
    CHECK(XNAMSUB_D(get_fp64_constant_imm(imm), frs2, frs3, 0, &env->fp_status));
}

uint64_t helper_xfamiaddi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XAMADD_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfamiaddi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XAMADD_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfamiaddi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XAMADD_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfnamiaddi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XNAMADD_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfnamiaddi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XNAMADD_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfnamiaddi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XNAMADD_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfamisubi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XAMSUB_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfamisubi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XAMSUB_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfamisubi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XAMSUB_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfnamisubi_bf(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XNAMSUB_BF(get_fp16_constant_imm(imm1), frs2, get_fp16_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfnamisubi_f(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XNAMSUB_F(get_fp32_constant_imm(imm1), frs2, get_fp32_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_xfnamisubi_d(CPUTACHYUMState *env, uint64_t imm1, uint64_t frs2, uint64_t imm2)
{
    CHECK(XNAMSUB_D(get_fp64_constant_imm(imm1), frs2, get_fp64_constant_imm(imm2), 0, &env->fp_status));
}

uint64_t helper_fdiv_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(float64_div(frs1, frs2, &env->fp_status));
}

uint64_t helper_fndiv_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(NDIV_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_fsqrtf_d(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(float64_sqrt(frs1, &env->fp_status));
}

// XXX - There is also an unused helper fminf64
uint64_t helper_fmin_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(MIN_D(frs1, frs2, &env->fp_status));
}

// XXX - There is also an unused helper fmaxf64
uint64_t helper_fmax_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(MAX_D(frs1, frs2, &env->fp_status));
}

/* Call fminimum_num if available */
// XXX - There is also an unused helper fminnf64
uint64_t helper_fminn_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_float64_minimum_number(frs1, frs2, &env->fp_status));
}

/* Call fmaximum_num if available */
// XXX - There is also an unused helper fmaxnf64
uint64_t helper_fmaxn_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_float64_maximum_number(frs1, frs2, &env->fp_status));
}

/* Call fminimum_mag_num if available */
// XXX - There is also an unused helper fminmnf64
uint64_t helper_fminmn_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_float64_minimum_magnitude_number(frs1, frs2, &env->fp_status));
}

/* Call fmaximum_mag_num if available */
// XXX - There is also an unused helper fmaxmnf64
uint64_t helper_fmaxmn_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(my_float64_maximum_magnitude_number(frs1, frs2, &env->fp_status));
}

// XXX - There is also an unused helper faminf64
uint64_t helper_famin_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMIN_D(frs1, frs2, &env->fp_status));
}

// XXX - There is also an unused helper famaxf64
uint64_t helper_famax_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(AMAX_D(frs1, frs2, &env->fp_status));
}

uint64_t helper_frecip_d(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(RECIP_D(frs1, &env->fp_status));
}

uint64_t helper_frsqrt_d(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(RSQRT_D(frs1, &env->fp_status));
}

uint64_t helper_fsqrt_d(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(SQRT_D(frs1, &env->fp_status));
}

uint64_t helper_fcvts_w_f(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK((uint32_t)float32_to_int32(frs1, &env->fp_status));
    } else {
        CHECK((uint32_t)float32_to_int32_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvt_w_f(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK(float32_to_uint32(frs1, &env->fp_status));
    } else {
        CHECK(float32_to_uint32_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvts_w_bf(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK((uint32_t)bfloat16_to_int32(frs1, &env->fp_status));
    } else {
        CHECK((uint32_t)bfloat16_to_int32_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvt_w_bf(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK(bfloat16_to_uint32(frs1, &env->fp_status));
    } else {
        CHECK(bfloat16_to_uint32_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvts_l_f(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK(float32_to_int64(frs1, &env->fp_status));
    } else {
        CHECK(float32_to_int64_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvt_l_f(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK(float32_to_uint64(frs1, &env->fp_status));
    } else {
        CHECK(float32_to_uint64_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvts_f_w(CPUTACHYUMState *env, target_ulong rs1, int32_t rmode)
{
    CHECK(do_roundi32_f(rs1, rmode, &env->fp_status));
}

uint64_t helper_fcvt_f_w(CPUTACHYUMState *env, target_ulong rs1, int32_t rmode)
{
    CHECK(do_roundu32_f(rs1, rmode, &env->fp_status));
}

uint64_t helper_fcvts_bf_w(CPUTACHYUMState *env, target_ulong rs1, int32_t rmode)
{
    CHECK(do_roundi32_bf(rs1, rmode, &env->fp_status));
}

uint64_t helper_fcvt_bf_w(CPUTACHYUMState *env, target_ulong rs1, int32_t rmode)
{
    CHECK(do_roundu32_bf(rs1, rmode, &env->fp_status));
}

uint64_t helper_fcvts_f_l(CPUTACHYUMState *env, uint64_t rs1, int32_t rmode)
{
    CHECK(do_roundi64_f(rs1, rmode, &env->fp_status));
}

uint64_t helper_fcvt_f_l(CPUTACHYUMState *env, uint64_t rs1, int32_t rmode)
{
    CHECK(do_roundu64_f(rs1, rmode, &env->fp_status));
}

uint64_t helper_fcvt_f_d(CPUTACHYUMState *env, uint64_t rs1, int32_t rmode)
{
    CHECK(do_roundd_f(rs1, rmode, &env->fp_status));
}

uint64_t helper_fcvt_d_f(CPUTACHYUMState *env, uint64_t rs1)
{
    CHECK(float32_to_float64(rs1, &env->fp_status));
}

uint64_t helper_fcvt_n_f(CPUTACHYUMState *env, uint64_t rs1, int32_t rmode)
{
    CHECK(do_roundf_n(rs1, rmode, false, &env->fp_status));
}

uint64_t helper_fcvt_f_n(CPUTACHYUMState *env, uint64_t rs1)
{
    CHECK(float16_to_float32(rs1, true, &env->fp_status));
}

uint64_t helper_fcvt_bf_f(CPUTACHYUMState *env, uint64_t rs1, int32_t rmode)
{
    CHECK(do_roundf_n(rs1, rmode, true, &env->fp_status));
}

uint64_t helper_fcvt_f_bf(CPUTACHYUMState *env, uint64_t rs1)
{
    CHECK(bfloat16_to_float32(rs1, &env->fp_status));
}

uint64_t helper_fcvts_w_d(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK((uint32_t)float64_to_int32(frs1, &env->fp_status));
    } else {
        CHECK((uint32_t)float64_to_int32_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvt_w_d(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK(float64_to_uint32(frs1, &env->fp_status));
    } else {
        CHECK(float64_to_uint32_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvts_l_d(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK(float64_to_int64(frs1, &env->fp_status));
    } else {
        CHECK(float64_to_int64_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

uint64_t helper_fcvt_l_d(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK(float64_to_uint64(frs1, &env->fp_status));
    } else {
        CHECK(float64_to_uint64_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

target_ulong helper_fcvt_w_n(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK(float16_to_uint32(frs1, &env->fp_status));
    } else {
        CHECK(float16_to_uint32_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

target_ulong helper_fcvts_w_n(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    if (rmode == -1) {
        CHECK((uint32_t)float16_to_int32(frs1, &env->fp_status));
    } else {
        CHECK((uint32_t)float16_to_int32_scalbn(frs1, rmode, 0, &env->fp_status));
    }
}

target_ulong helper_fcvts_n_w(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    CHECK(do_roundi32_n((int32_t)frs1, rmode, &env->fp_status));
}

target_ulong helper_fcvt_n_w(CPUTACHYUMState *env, uint64_t frs1, int32_t rmode)
{
    CHECK(do_roundu32_n((uint32_t)frs1, rmode, &env->fp_status));
}

uint64_t helper_fcvts_d_w(CPUTACHYUMState *env, target_ulong rs1)
{
    return int32_to_float64((int32_t)rs1, &env->fp_status);
}

uint64_t helper_fcvt_d_w(CPUTACHYUMState *env, target_ulong rs1)
{
    return uint32_to_float64((uint32_t)rs1, &env->fp_status);
}

uint64_t helper_fcvts_d_l(CPUTACHYUMState *env, uint64_t rs1, int32_t rmode)
{
    CHECK(do_roundi64_d(rs1, rmode, &env->fp_status));
}

uint64_t helper_fcvt_d_l(CPUTACHYUMState *env, uint64_t rs1, int32_t rmode)
{
    CHECK(do_roundu64_d(rs1, rmode, &env->fp_status));
}

target_ulong helper_fgetexp_bf(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(GETEXP_BF(frs1, &env->fp_status));
}

target_ulong helper_fgetexp_f(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(GETEXP_F(frs1, &env->fp_status));
}

target_ulong helper_fgetexp_d(CPUTACHYUMState *env, uint64_t frs1)
{
    CHECK(GETEXP_D(frs1, &env->fp_status));
}

target_ulong helper_fclass_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_bf(frs1, frs2);
}

target_ulong helper_fclass_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_f(frs1, frs2);
}

target_ulong helper_fclass_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_d(frs1, frs2);
}

target_ulong helper_fclass_bf_h(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_bf_h(frs1, frs2);
}

target_ulong helper_fclass_f_w(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_f_w(frs1, frs2);
}

target_ulong helper_fclass_d_l(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_d_l(frs1, frs2);
}

target_ulong helper_fclass_bf_z(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_bf_z(frs1, frs2);
}

target_ulong helper_fclass_f_z(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_f_z(frs1, frs2);
}

target_ulong helper_fclass_d_z(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    return fclass_d_z(frs1, frs2);
}

target_ulong helper_fgetmant_bf(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(get_normalize_mantissa_bf(frs1, frs2, &env->fp_status));
}

target_ulong helper_fgetmant_f(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(get_normalize_mantissa_f(frs1, frs2, &env->fp_status));
}

target_ulong helper_fgetmant_d(CPUTACHYUMState *env, uint64_t frs1, uint64_t frs2)
{
    CHECK(get_normalize_mantissa_d(frs1, frs2, &env->fp_status));
}

/*
 * helper-proto.h above already pulled this family's table in decl mode.
 * That include self-cleaned its macros, so no #undef wall is needed here.
 */
#define GEN_VEC_HELPER_DEFINES
#include "vrf-fp.h.inc"
