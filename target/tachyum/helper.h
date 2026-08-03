#include "vrf-fp.h.inc"
#include "vrf-int.h.inc"
#include "vrf-cmp-int.h.inc"
#include "vrf-cmp-fp.h.inc"
#include "vrf-pred.h.inc"
#include "vrf-memops.h.inc"
#include "vrf-horiz.h.inc"
#include "matrix_helper.h"
#include "qemu/atomic128.h"

/*
 * Choosing the TCG call-flag for a helper (see issue #264):
 *
 *   TCG_CALL_NO_RWG  - helper neither reads nor writes any TCG *global*
 *                      (NO_READ_GLOBALS, which implies NO_WRITE_GLOBALS).
 *   TCG_CALL_NO_WG   - helper may read globals but writes none; TCG flushes
 *                      dirty globals before the call, no reload after.
 *   (no flag)        - helper reads and/or writes globals: full sync.
 *
 * The TCG globals in this target are exactly pc, gpr[], spr[], atomic[]
 * (+ isr_info, purge_active on softmmu), registered in tachyum_translate_init().
 * Everything else in CPUTACHYUMState - vfpr[] (vectors), predr[] (predicates),
 * fp_status, ... - is NOT a global; it lives in env memory and is always in
 * sync, so a helper that touches only those is safely NO_RWG.
 *
 * A helper must NOT be NO_RWG if its body (transitively) can:
 *   - read a global, or write a global, or
 *   - access guest memory (can fault), or raise an exception / cpu_loop_exit -
 *     the fault/exception unwind needs consistent globals at the call site.
 * Getting this wrong is a silent, workload-dependent bug: NO_RWG on a faulting
 * store (vst_*_mask) once corrupted guest state under systemd (commit 1051713c);
 * it is now NO_WG. Loosening a flag is always safe; tightening it is not.
 */

/* Exceptions */
DEF_HELPER_2(raise_exception, noreturn, env, i32)
#if !defined(CONFIG_USER_ONLY)
DEF_HELPER_2(raise_guest_exception, noreturn, env, i32)
DEF_HELPER_2(raise_smm_exception, noreturn, env, i32)
#endif
DEF_HELPER_1(raise_div0, noreturn, env)
DEF_HELPER_1(raise_ill_op, noreturn, env)
DEF_HELPER_2(raise_unalgn_i, noreturn, env, tl)

/* Floating Point - fused */
DEF_HELPER_FLAGS_4(fmadd_bf,   TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmadd_s,   TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmadd_d,   TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmsub_bf,   TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmsub_s,   TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmsub_d,   TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmadd_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmadd_s,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmadd_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmsub_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmsub_s,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmsub_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famadd_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famadd_s,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famadd_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famsub_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famsub_s,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famsub_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamadd_s, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamsub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamsub_s, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamsub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)

/* Floating Point - with imm */
DEF_HELPER_FLAGS_4(fmaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmsubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmsubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmsubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famsubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famsubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famsubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmsubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmsubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmsubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamsubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamsubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamsubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)

DEF_HELPER_FLAGS_4(fmiadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmiadd_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmiadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmisub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmisub_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmisub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmisub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmisub_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmisub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmiadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmiadd_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmiadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)

DEF_HELPER_FLAGS_4(famiadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famiadd_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famiadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamiadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamiadd_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamiadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famisub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famisub_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famisub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamisub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamisub_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamisub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)

DEF_HELPER_FLAGS_4(fmiaddi_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmiaddi_f,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmiaddi_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmisubi_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmisubi_f,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmisubi_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmisubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmisubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmisubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmiaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmiaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmiaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)

DEF_HELPER_FLAGS_4(famiaddi_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famiaddi_f,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famiaddi_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamiaddi_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamiaddi_f,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamiaddi_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famisubi_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famisubi_f,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(famisubi_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamisubi_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamisubi_f,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnamisubi_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)

DEF_HELPER_FLAGS_4(fmulx_bf,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmulx_f,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fmulx_d,  TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmulx_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmulx_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(fnmulx_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)

/* Floating Point - Half Precision */
DEF_HELPER_FLAGS_3(fadd_bf,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fsub_bf,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fsuba_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fadda_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnsub_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fadif_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fasum_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmul_bf,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnmul_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famul_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnamul_bf,TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fdiv_bf,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fndiv_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_2(fsqrt_bf, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_2(frsqrt_bf,TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_2(frecip_bf,TCG_CALL_NO_WG, i64, env, i64)

DEF_HELPER_FLAGS_3(fmin_bf,   TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famin_bf,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fminn_bf,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fminmn_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmax_bf,   TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famax_bf,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmaxn_bf,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmaxmn_bf, TCG_CALL_NO_WG, i64, env, i64, i64)

/* Floating Point - Single Precision */
DEF_HELPER_FLAGS_3(fadd_f,   TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fsub_f,   TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnadd_f,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fsuba_f,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fadda_f,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnsub_s,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fadif_s,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fasum_f,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmul_s,   TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnmul_s,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famul_s,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnamul_s, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fdiv_s,   TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fndiv_s,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_2(fsqrtf_s, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_3(fmin_s,   TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmax_s,   TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fminn_f,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fminmn_f, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmaxn_f,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmaxmn_f, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famin_f,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famax_f,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_2(fsqrt_s,  TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_2(frsqrt_f, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_2(frecip_f, TCG_CALL_NO_WG, i64, env, i64)


















DEF_HELPER_FLAGS_3(fcvt_w_f,   TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvts_w_f,  TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvt_w_bf,  TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvts_w_bf, TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvt_w_n,   TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvts_w_n,  TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvt_l_f,   TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvts_l_f,  TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvt_f_w,   TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fcvts_f_w,  TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fcvt_bf_w,  TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fcvts_bf_w, TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fcvt_n_w,   TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fcvts_n_w,  TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fcvt_f_l,   TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fcvts_f_l,  TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fround_bf,  TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fround_f,   TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(froundi_bf, TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(froundi_f,  TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_2(fgetexp_bf, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_2(fgetexp_f,  TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_3(fgetmant_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fgetmant_f, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_bf,  TCG_CALL_NO_RWG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_f,   TCG_CALL_NO_RWG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_bf_h, TCG_CALL_NO_RWG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_f_w, TCG_CALL_NO_RWG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_bf_z, TCG_CALL_NO_RWG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_f_z, TCG_CALL_NO_RWG, i64, env, i64, i64)

/* Floating Point - Double Precision */
DEF_HELPER_FLAGS_3(fadd_d,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fsub_d,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnadd_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fsuba_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fadda_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnsub_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fadif_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fasum_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmul_d,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnmul_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famul_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fnamul_d,TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(xfamul_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(xfamul_s, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(xfamul_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(xfnamul_bf, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(xfnamul_s, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(xfnamul_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_4(xfamadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamadd_s, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamsub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamsub_s, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamsub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamadd_s, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamsub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamsub_s, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamsub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamsubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamsubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamsubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamsubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamsubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamsubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamiadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamiadd_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamiadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamiadd_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamiadd_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamiadd_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamisub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamisub_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamisub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamisub_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamisub_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamisub_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamiaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamiaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamiaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamiaddi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamiaddi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamiaddi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamisubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamisubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfamisubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamisubi_bf, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamisubi_f, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_4(xfnamisubi_d, TCG_CALL_NO_WG, i64, env, i64, i64, i64)
DEF_HELPER_FLAGS_3(fdiv_d,  TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fndiv_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_2(fsqrtf_d, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_3(fmin_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmax_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fminn_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fminmn_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmaxn_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fmaxmn_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famin_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(famax_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fcvt_f_d, TCG_CALL_NO_WG, i64, env, i64, s32)
DEF_HELPER_FLAGS_2(fcvt_d_f, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_2(fcvt_f_bf, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_3(fcvt_bf_f, TCG_CALL_NO_WG, i64, env, i64, s32)
DEF_HELPER_FLAGS_2(fcvt_f_n, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_3(fcvt_n_f, TCG_CALL_NO_WG, i64, env, i64, s32)
DEF_HELPER_FLAGS_2(fsqrt_d, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_2(frsqrt_d, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_2(frecip_d, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_3(fcvt_w_d, TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvts_w_d, TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvt_l_d, TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(fcvts_l_d, TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_2(fcvt_d_w, TCG_CALL_NO_RWG, i64, env, tl)
DEF_HELPER_FLAGS_2(fcvts_d_w, TCG_CALL_NO_RWG, i64, env, tl)
DEF_HELPER_FLAGS_3(fcvt_d_l, TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fcvts_d_l, TCG_CALL_NO_WG, i64, env, tl, s32)
DEF_HELPER_FLAGS_3(fround_d, TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_3(froundi_d, TCG_CALL_NO_WG, tl, env, i64, s32)
DEF_HELPER_FLAGS_2(fgetexp_d, TCG_CALL_NO_WG, i64, env, i64)
DEF_HELPER_FLAGS_3(fgetmant_d, TCG_CALL_NO_WG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_d, TCG_CALL_NO_RWG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_d_l, TCG_CALL_NO_RWG, i64, env, i64, i64)
DEF_HELPER_FLAGS_3(fclass_d_z, TCG_CALL_NO_RWG, i64, env, i64, i64)

/*
 * PEXT/PDEP-style bit gather/scatter: pure functions of their operands, so
 * NO_RWG_SE (no globals, no side effects) lets TCG CSE and dead-code them.
 * They never used the env they were declared with.
 */
DEF_HELPER_FLAGS_2(bgthr32, TCG_CALL_NO_RWG_SE, i64, i64, i64)
DEF_HELPER_FLAGS_2(bgthr64, TCG_CALL_NO_RWG_SE, i64, i64, i64)
DEF_HELPER_FLAGS_2(bsctr32, TCG_CALL_NO_RWG_SE, i64, i64, i64)
DEF_HELPER_FLAGS_2(bsctr64, TCG_CALL_NO_RWG_SE, i64, i64, i64)

DEF_HELPER_FLAGS_3(bsctr32x, TCG_CALL_NO_RWG_SE, i64, i64, i64, i64)
DEF_HELPER_FLAGS_3(bsctr64x, TCG_CALL_NO_RWG_SE, i64, i64, i64, i64)

/* Special functions */
DEF_HELPER_4(csr_mfs, tl, env, tl, tl, tl)
DEF_HELPER_4(csr_mts, tl, env, tl, tl, tl)
#if !defined(CONFIG_USER_ONLY)
DEF_HELPER_2(rfi, tl, env, tl)
DEF_HELPER_1(di, tl, env)
DEF_HELPER_2(ei, void, env, tl)
DEF_HELPER_1(wfi, void, env)
//DEF_HELPER_1(tlb_flush, void, env)
DEF_HELPER_3(ipi, void, env, i64, i64)
DEF_HELPER_3(ipilp, void, env, i64, i64)
DEF_HELPER_3(ipirr, void, env, i64, i64)

DEF_HELPER_1(purge0_all_guest_kernel, void, env)
DEF_HELPER_2(purge1_all_guest_kernel, void, env, i64)
DEF_HELPER_3(purge2_all_guest_kernel, void, env, i64, i64)

DEF_HELPER_1(purge0_local_guest_kernel, void, env)
DEF_HELPER_2(purge1_local_guest_kernel, void, env, i64)
DEF_HELPER_3(purge2_local_guest_kernel, void, env, i64, i64)

DEF_HELPER_1(purge0_all_guest_user, void, env)
DEF_HELPER_3(purge2_all_guest_user, void, env, i64, i64)

DEF_HELPER_1(purge0_local_guest_user, void, env)
DEF_HELPER_3(purge2_local_guest_user, void, env, i64, i64)

DEF_HELPER_1(purge0_all_user, void, env)
DEF_HELPER_2(purge1_all_user, void, env, i64)
DEF_HELPER_3(purge2_all_user, void, env, i64, i64)

DEF_HELPER_1(purge0_local_user, void, env)
DEF_HELPER_2(purge1_local_user, void, env, i64)
DEF_HELPER_3(purge2_local_user, void, env, i64, i64)

DEF_HELPER_1(purge0_local_guest, void, env)
DEF_HELPER_2(purge1_local_guest, void, env, i64)
DEF_HELPER_3(purge2_local_guest, void, env, i64, i64)

DEF_HELPER_1(purge0_local_kernel, void, env)
DEF_HELPER_2(purge1_local_kernel, void, env, i64)

DEF_HELPER_1(purge0_all_guest, void, env)
DEF_HELPER_2(purge1_all_guest, void, env, i64)
DEF_HELPER_3(purge2_all_guest, void, env, i64, i64)

DEF_HELPER_1(purge0_all_kernel, void, env)
DEF_HELPER_2(purge1_all_kernel, void, env, i64)

DEF_HELPER_1(purge0_all_remap_user, void, env)
DEF_HELPER_2(purge1_all_remap_user, void, env, i64)
DEF_HELPER_3(purge2_all_remap_user, void, env, i64, i64)

DEF_HELPER_1(purge0_all_remap_kernel, void, env)
DEF_HELPER_2(purge1_all_remap_kernel, void, env, i64)
DEF_HELPER_3(purge2_all_remap_kernel, void, env, i64, i64)

DEF_HELPER_1(purge0_all_remap_guest, void, env)
DEF_HELPER_2(purge1_all_remap_guest, void, env, i64)
DEF_HELPER_3(purge2_all_remap_guest, void, env, i64, i64)

DEF_HELPER_1(purge0_all_hypv, void, env)
DEF_HELPER_2(purge1_all_hypv, void, env, i64)

DEF_HELPER_1(purge0_local_hypv, void, env)
DEF_HELPER_2(purge1_local_hypv, void, env, i64)

DEF_HELPER_1(purge0_all_remap_guest_kernel, void, env)
DEF_HELPER_2(purge1_all_remap_guest_kernel, void, env, i64)
DEF_HELPER_3(purge2_all_remap_guest_kernel, void, env, i64, i64)

DEF_HELPER_1(purge0_all_remap_guest_user, void, env)
DEF_HELPER_3(purge2_all_remap_guest_user, void, env, i64, i64)

DEF_HELPER_1(purge0_all_remap_hypv, void, env)
DEF_HELPER_2(purge1_all_remap_hypv, void, env, i64)
DEF_HELPER_3(purge2_all_remap_hypv, void, env, i64, i64)

DEF_HELPER_1(purge0_all_whole, void, env)
DEF_HELPER_1(purge0_local_whole, void, env)
DEF_HELPER_1(purge0_all_remap_whole, void, env)
#endif

DEF_HELPER_1(save_regs_push, void, env)
DEF_HELPER_1(save_regs_pop, void, env)

DEF_HELPER_6(paired_cmpxchg64, void, env, i64, i64, i64, i64, i64)
DEF_HELPER_6(paired_cmpxchg128, i128, env, i64, i64, i64, i64, i64)
#if defined(CONFIG_ATOMIC128)
DEF_HELPER_4(paired_lld64, void, env, i64, i64, i64)
DEF_HELPER_2(paired_lld128, i128, env, i64)
#endif
DEF_HELPER_6(paired_xchg64, void, env, i64, i64, i64, i64, i64)
DEF_HELPER_4(paired_xchg128, i128, env, i64, i64, i64)
DEF_HELPER_4(paired_stc64, i64, env, i64, i64, i64)

/*
 * Failed store-conditional write probe (issue #446).  Raises, so NO_WG rather
 * than NO_RWG: the globals must be in sync when the fault is taken.
 */
DEF_HELPER_FLAGS_3(stc_probe_write, TCG_CALL_NO_WG, void, env, i64, i64)

/* FP atomic RMW (af{add,sub,min,max}.{bf,f,d}, issue #317): (env, addr, val) -> old */
DEF_HELPER_3(afadd_bf, i64, env, i64, i64)
DEF_HELPER_3(afsub_bf, i64, env, i64, i64)
DEF_HELPER_3(afmin_bf, i64, env, i64, i64)
DEF_HELPER_3(afmax_bf, i64, env, i64, i64)
DEF_HELPER_3(afadd_f,  i64, env, i64, i64)
DEF_HELPER_3(afsub_f,  i64, env, i64, i64)
DEF_HELPER_3(afmin_f,  i64, env, i64, i64)
DEF_HELPER_3(afmax_f,  i64, env, i64, i64)
DEF_HELPER_3(afadd_d,  i64, env, i64, i64)
DEF_HELPER_3(afsub_d,  i64, env, i64, i64)
DEF_HELPER_3(afmin_d,  i64, env, i64, i64)
DEF_HELPER_3(afmax_d,  i64, env, i64, i64)

/*
 * All pure: no env operand, no globals, no side effects.  NO_RWG_SE matches
 * what target/arm and target/alpha declare for the same functions.
 */
// CRC32 helper functions
DEF_HELPER_FLAGS_3(crc32, TCG_CALL_NO_RWG_SE, i64, i64, i64, i32)
DEF_HELPER_FLAGS_3(crc32c, TCG_CALL_NO_RWG_SE, i64, i64, i64, i32)

DEF_HELPER_FLAGS_1(rbit_w, TCG_CALL_NO_RWG_SE, i32, i32)
DEF_HELPER_FLAGS_1(rbit_l, TCG_CALL_NO_RWG_SE, i64, i64)

DEF_HELPER_FLAGS_3(zap, TCG_CALL_NO_RWG_SE, i64, i64, i32, i32)

// Alignment checks

DEF_HELPER_4(vaesdec, void, env, i32, i32, i32)
DEF_HELPER_4(vnaesdec, void, env, i32, i32, i32)
DEF_HELPER_4(vaesdecf, void, env, i32, i32, i32)
DEF_HELPER_4(vnaesdecf, void, env, i32, i32, i32)
DEF_HELPER_4(vaesenc, void, env, i32, i32, i32)
DEF_HELPER_4(vnaesenc, void, env, i32, i32, i32)
DEF_HELPER_4(vaesencf, void, env, i32, i32, i32)
DEF_HELPER_4(vnaesencf, void, env, i32, i32, i32)
DEF_HELPER_4(vaeskeyg, void, env, i32, i32, i32)
DEF_HELPER_4(vnaeskeyg, void, env, i32, i32, i32)
DEF_HELPER_3(vaesimc, void, env, i32, i32)
DEF_HELPER_3(vnaesimc, void, env, i32, i32)

DEF_HELPER_4(vsha256m1, void, env, i32, i32, i32)
DEF_HELPER_4(vsha256m2, void, env, i32, i32, i32)
DEF_HELPER_5(vsha256r2, void, env, i32, i32, i32, i32)
DEF_HELPER_5(vsha256r2h, void, env, i32, i32, i32, i32)
DEF_HELPER_4(vnsha256m1, void, env, i32, i32, i32)
DEF_HELPER_4(vnsha256m2, void, env, i32, i32, i32)
DEF_HELPER_5(vnsha256r2, void, env, i32, i32, i32, i32)
DEF_HELPER_5(vnsha256r2h, void, env, i32, i32, i32, i32)

#if !defined(CONFIG_USER_ONLY)

#define DEF_LDT_STT(ldsfx, stsfx)               \
DEF_HELPER_2(ldsfx##8, i64, env, i64)           \
DEF_HELPER_2(ldsfx##16, i64, env, i64)          \
DEF_HELPER_2(ldsfx##32, i64, env, i64)          \
DEF_HELPER_2(ldsfx##64, i64, env, i64)          \
DEF_HELPER_3(stsfx##8, void, env, i64, i64)     \
DEF_HELPER_3(stsfx##16, void, env, i64, i64)    \
DEF_HELPER_3(stsfx##32, void, env, i64, i64)    \
DEF_HELPER_3(stsfx##64, void, env, i64, i64)

DEF_LDT_STT(ldt,stt)
DEF_LDT_STT(ldtk,sttk)

#endif
