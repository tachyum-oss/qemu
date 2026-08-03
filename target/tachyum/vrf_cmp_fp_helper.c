/*
 * Tachyum Vector Register File Floating-Point Comparison Helpers for QEMU.
 *
 * Predicate-producing, mask-producing, select-by-compare (VM<cc>) and to-float
 * (V<cc>) vector FP comparison helpers, split out of vec_helper.c.  Each family
 * is split by predication mode into branch-free helpers picked at translate
 * time:
 *   predicate producers  v<cc>f<sz>_p_{p0,zero,merge}   (write env->predr[dst])
 *   mask producers        v<cc>_u_f<sz>_mask_{p0,zero,merge} (env->vfpr[dst])
 *   select-by-compare     vm<cc>_[sq]f<sz>_{p0,zero,merge}   (env->vfpr[dst])
 *   to-float producers    vc<cc>_[sq]<sz>_{p0,zero,merge}    (env->vfpr[dst],
 *                                                       written as FP 1.0/0.0)
 * FP compares cannot lower natively (they need env->fp_status), so p0 is a
 * dedicated _p0 helper that loops every lane without the per-lane
 * is_elem_selected() the masked _zero/_merge helpers use.  The mask and select
 * families are compare-local (not the shared GEN_VEC_FP_HELPER1/2/3), so the
 * FP-arithmetic family keeps its single helper.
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
#include "fp-check.h"

/* Two-operand FP comparison functions used as the fn argument of the mask table. */
#define FEQ_S_U_BF(x, y, fp_status)  (FCMP_EQ_S_BF(x, y, fp_status)  ? -1 : 0)
#define FNE_S_U_BF(x, y, fp_status)  (FCMP_NE_S_BF(x, y, fp_status)  ? -1 : 0)
#define FLT_S_U_BF(x, y, fp_status)  (FCMP_LT_S_BF(x, y, fp_status)  ? -1 : 0)
#define FGE_S_U_BF(x, y, fp_status)  (FCMP_GE_S_BF(x, y, fp_status)  ? -1 : 0)
#define FLG_S_U_BF(x, y, fp_status)  (FCMP_LG_S_BF(x, y, fp_status)  ? -1 : 0)
#define FGU_S_U_BF(x, y, fp_status)  (FCMP_GU_S_BF(x, y, fp_status)  ? -1 : 0)
#define FOR_S_U_BF(x, y, fp_status)  (FCMP_OR_S_BF(x, y, fp_status)  ? -1 : 0)
#define FUN_S_U_BF(x, y, fp_status)  (FCMP_UN_S_BF(x, y, fp_status)  ? -1 : 0)
#define FAEQ_S_U_BF(x, y, fp_status) (FCMP_AEQ_S_BF(x, y, fp_status) ? -1 : 0)
#define FANE_S_U_BF(x, y, fp_status) (FCMP_ANE_S_BF(x, y, fp_status) ? -1 : 0)
#define FALT_S_U_BF(x, y, fp_status) (FCMP_ALT_S_BF(x, y, fp_status) ? -1 : 0)
#define FAGE_S_U_BF(x, y, fp_status) (FCMP_AGE_S_BF(x, y, fp_status) ? -1 : 0)
#define FALG_S_U_BF(x, y, fp_status) (FCMP_ALG_S_BF(x, y, fp_status) ? -1 : 0)
#define FAGU_S_U_BF(x, y, fp_status) (FCMP_AGU_S_BF(x, y, fp_status) ? -1 : 0)
#define FEU_S_U_BF(x, y, fp_status)  (FCMP_EU_S_BF(x, y, fp_status)  ? -1 : 0)
#define FNG_S_U_BF(x, y, fp_status)  (FCMP_NG_S_BF(x, y, fp_status)  ? -1 : 0)
#define FEQ_Q_U_BF(x, y, fp_status)  (FCMP_EQ_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FNE_Q_U_BF(x, y, fp_status)  (FCMP_NE_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FLT_Q_U_BF(x, y, fp_status)  (FCMP_LT_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FGE_Q_U_BF(x, y, fp_status)  (FCMP_GE_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FLG_Q_U_BF(x, y, fp_status)  (FCMP_LG_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FGU_Q_U_BF(x, y, fp_status)  (FCMP_GU_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FOR_Q_U_BF(x, y, fp_status)  (FCMP_OR_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FUN_Q_U_BF(x, y, fp_status)  (FCMP_UN_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FAEQ_Q_U_BF(x, y, fp_status) (FCMP_AEQ_Q_BF(x, y, fp_status) ? -1 : 0)
#define FANE_Q_U_BF(x, y, fp_status) (FCMP_ANE_Q_BF(x, y, fp_status) ? -1 : 0)
#define FALT_Q_U_BF(x, y, fp_status) (FCMP_ALT_Q_BF(x, y, fp_status) ? -1 : 0)
#define FAGE_Q_U_BF(x, y, fp_status) (FCMP_AGE_Q_BF(x, y, fp_status) ? -1 : 0)
#define FALG_Q_U_BF(x, y, fp_status) (FCMP_ALG_Q_BF(x, y, fp_status) ? -1 : 0)
#define FAGU_Q_U_BF(x, y, fp_status) (FCMP_AGU_Q_BF(x, y, fp_status) ? -1 : 0)
#define FEU_Q_U_BF(x, y, fp_status)  (FCMP_EU_Q_BF(x, y, fp_status)  ? -1 : 0)
#define FNG_Q_U_BF(x, y, fp_status)  (FCMP_NG_Q_BF(x, y, fp_status)  ? -1 : 0)

#define FEQ_S_U_F(x, y, fp_status)  (FCMP_EQ_S_F(x, y, fp_status)  ? -1 : 0)
#define FNE_S_U_F(x, y, fp_status)  (FCMP_NE_S_F(x, y, fp_status)  ? -1 : 0)
#define FLT_S_U_F(x, y, fp_status)  (FCMP_LT_S_F(x, y, fp_status)  ? -1 : 0)
#define FGE_S_U_F(x, y, fp_status)  (FCMP_GE_S_F(x, y, fp_status)  ? -1 : 0)
#define FLG_S_U_F(x, y, fp_status)  (FCMP_LG_S_F(x, y, fp_status)  ? -1 : 0)
#define FGU_S_U_F(x, y, fp_status)  (FCMP_GU_S_F(x, y, fp_status)  ? -1 : 0)
#define FOR_S_U_F(x, y, fp_status)  (FCMP_OR_S_F(x, y, fp_status)  ? -1 : 0)
#define FUN_S_U_F(x, y, fp_status)  (FCMP_UN_S_F(x, y, fp_status)  ? -1 : 0)
#define FAEQ_S_U_F(x, y, fp_status) (FCMP_AEQ_S_F(x, y, fp_status) ? -1 : 0)
#define FANE_S_U_F(x, y, fp_status) (FCMP_ANE_S_F(x, y, fp_status) ? -1 : 0)
#define FALT_S_U_F(x, y, fp_status) (FCMP_ALT_S_F(x, y, fp_status) ? -1 : 0)
#define FAGE_S_U_F(x, y, fp_status) (FCMP_AGE_S_F(x, y, fp_status) ? -1 : 0)
#define FALG_S_U_F(x, y, fp_status) (FCMP_ALG_S_F(x, y, fp_status) ? -1 : 0)
#define FAGU_S_U_F(x, y, fp_status) (FCMP_AGU_S_F(x, y, fp_status) ? -1 : 0)
#define FEU_S_U_F(x, y, fp_status)  (FCMP_EU_S_F(x, y, fp_status)  ? -1 : 0)
#define FNG_S_U_F(x, y, fp_status)  (FCMP_NG_S_F(x, y, fp_status)  ? -1 : 0)
#define FEQ_Q_U_F(x, y, fp_status)  (FCMP_EQ_Q_F(x, y, fp_status)  ? -1 : 0)
#define FNE_Q_U_F(x, y, fp_status)  (FCMP_NE_Q_F(x, y, fp_status)  ? -1 : 0)
#define FLT_Q_U_F(x, y, fp_status)  (FCMP_LT_Q_F(x, y, fp_status)  ? -1 : 0)
#define FGE_Q_U_F(x, y, fp_status)  (FCMP_GE_Q_F(x, y, fp_status)  ? -1 : 0)
#define FLG_Q_U_F(x, y, fp_status)  (FCMP_LG_Q_F(x, y, fp_status)  ? -1 : 0)
#define FGU_Q_U_F(x, y, fp_status)  (FCMP_GU_Q_F(x, y, fp_status)  ? -1 : 0)
#define FOR_Q_U_F(x, y, fp_status)  (FCMP_OR_Q_F(x, y, fp_status)  ? -1 : 0)
#define FUN_Q_U_F(x, y, fp_status)  (FCMP_UN_Q_F(x, y, fp_status)  ? -1 : 0)
#define FAEQ_Q_U_F(x, y, fp_status) (FCMP_AEQ_Q_F(x, y, fp_status) ? -1 : 0)
#define FANE_Q_U_F(x, y, fp_status) (FCMP_ANE_Q_F(x, y, fp_status) ? -1 : 0)
#define FALT_Q_U_F(x, y, fp_status) (FCMP_ALT_Q_F(x, y, fp_status) ? -1 : 0)
#define FAGE_Q_U_F(x, y, fp_status) (FCMP_AGE_Q_F(x, y, fp_status) ? -1 : 0)
#define FALG_Q_U_F(x, y, fp_status) (FCMP_ALG_Q_F(x, y, fp_status) ? -1 : 0)
#define FAGU_Q_U_F(x, y, fp_status) (FCMP_AGU_Q_F(x, y, fp_status) ? -1 : 0)
#define FEU_Q_U_F(x, y, fp_status)  (FCMP_EU_Q_F(x, y, fp_status)  ? -1 : 0)
#define FNG_Q_U_F(x, y, fp_status)  (FCMP_NG_Q_F(x, y, fp_status)  ? -1 : 0)

#define FEQ_S_U_D(x, y, fp_status)  (FCMP_EQ_S_D(x, y, fp_status)  ? -1 : 0)
#define FNE_S_U_D(x, y, fp_status)  (FCMP_NE_S_D(x, y, fp_status)  ? -1 : 0)
#define FLT_S_U_D(x, y, fp_status)  (FCMP_LT_S_D(x, y, fp_status)  ? -1 : 0)
#define FGE_S_U_D(x, y, fp_status)  (FCMP_GE_S_D(x, y, fp_status)  ? -1 : 0)
#define FLG_S_U_D(x, y, fp_status)  (FCMP_LG_S_D(x, y, fp_status)  ? -1 : 0)
#define FGU_S_U_D(x, y, fp_status)  (FCMP_GU_S_D(x, y, fp_status)  ? -1 : 0)
#define FOR_S_U_D(x, y, fp_status)  (FCMP_OR_S_D(x, y, fp_status)  ? -1 : 0)
#define FUN_S_U_D(x, y, fp_status)  (FCMP_UN_S_D(x, y, fp_status)  ? -1 : 0)
#define FAEQ_S_U_D(x, y, fp_status) (FCMP_AEQ_S_D(x, y, fp_status) ? -1 : 0)
#define FANE_S_U_D(x, y, fp_status) (FCMP_ANE_S_D(x, y, fp_status) ? -1 : 0)
#define FALT_S_U_D(x, y, fp_status) (FCMP_ALT_S_D(x, y, fp_status) ? -1 : 0)
#define FAGE_S_U_D(x, y, fp_status) (FCMP_AGE_S_D(x, y, fp_status) ? -1 : 0)
#define FALG_S_U_D(x, y, fp_status) (FCMP_ALG_S_D(x, y, fp_status) ? -1 : 0)
#define FAGU_S_U_D(x, y, fp_status) (FCMP_AGU_S_D(x, y, fp_status) ? -1 : 0)
#define FEU_S_U_D(x, y, fp_status)  (FCMP_EU_S_D(x, y, fp_status)  ? -1 : 0)
#define FNG_S_U_D(x, y, fp_status)  (FCMP_NG_S_D(x, y, fp_status)  ? -1 : 0)
#define FEQ_Q_U_D(x, y, fp_status)  (FCMP_EQ_Q_D(x, y, fp_status)  ? -1 : 0)
#define FNE_Q_U_D(x, y, fp_status)  (FCMP_NE_Q_D(x, y, fp_status)  ? -1 : 0)
#define FLT_Q_U_D(x, y, fp_status)  (FCMP_LT_Q_D(x, y, fp_status)  ? -1 : 0)
#define FGE_Q_U_D(x, y, fp_status)  (FCMP_GE_Q_D(x, y, fp_status)  ? -1 : 0)
#define FLG_Q_U_D(x, y, fp_status)  (FCMP_LG_Q_D(x, y, fp_status)  ? -1 : 0)
#define FGU_Q_U_D(x, y, fp_status)  (FCMP_GU_Q_D(x, y, fp_status)  ? -1 : 0)
#define FOR_Q_U_D(x, y, fp_status)  (FCMP_OR_Q_D(x, y, fp_status)  ? -1 : 0)
#define FUN_Q_U_D(x, y, fp_status)  (FCMP_UN_Q_D(x, y, fp_status)  ? -1 : 0)
#define FAEQ_Q_U_D(x, y, fp_status) (FCMP_AEQ_Q_D(x, y, fp_status) ? -1 : 0)
#define FANE_Q_U_D(x, y, fp_status) (FCMP_ANE_Q_D(x, y, fp_status) ? -1 : 0)
#define FALT_Q_U_D(x, y, fp_status) (FCMP_ALT_Q_D(x, y, fp_status) ? -1 : 0)
#define FAGE_Q_U_D(x, y, fp_status) (FCMP_AGE_Q_D(x, y, fp_status) ? -1 : 0)
#define FALG_Q_U_D(x, y, fp_status) (FCMP_ALG_Q_D(x, y, fp_status) ? -1 : 0)
#define FAGU_Q_U_D(x, y, fp_status) (FCMP_AGU_Q_D(x, y, fp_status) ? -1 : 0)
#define FEU_Q_U_D(x, y, fp_status)  (FCMP_EU_Q_D(x, y, fp_status)  ? -1 : 0)
#define FNG_Q_U_D(x, y, fp_status)  (FCMP_NG_Q_D(x, y, fp_status)  ? -1 : 0)

/*
 * Select-by-compare functions (compare x to zero, pick y or z), moved from
 * vrf_fp_helper.c with the VM<cc> select family.
 */
#define FMEQ_S_BF(x, y, z, idx, fp_status) (FCMP_EQZ_S_BF(x, fp_status) ? y : z)
#define FMNE_S_BF(x, y, z, idx, fp_status) (FCMP_NEZ_S_BF(x, fp_status) ? y : z)
#define FMLT_S_BF(x, y, z, idx, fp_status) (FCMP_LTZ_S_BF(x, fp_status) ? y : z)
#define FMGE_S_BF(x, y, z, idx, fp_status) (FCMP_GEZ_S_BF(x, fp_status) ? y : z)
#define FMLG_S_BF(x, y, z, idx, fp_status) (FCMP_LGZ_S_BF(x, fp_status) ? y : z)
#define FMGU_S_BF(x, y, z, idx, fp_status) (FCMP_GUZ_S_BF(x, fp_status) ? y : z)
#define FMOR_S_BF(x, y, z, idx, fp_status) (FCMP_ORZ_S_BF(x, fp_status) ? y : z)
#define FMUN_S_BF(x, y, z, idx, fp_status) (FCMP_UNZ_S_BF(x, fp_status) ? y : z)
#define FMEQ_Q_BF(x, y, z, idx, fp_status) (FCMP_EQZ_Q_BF(x, fp_status) ? y : z)
#define FMNE_Q_BF(x, y, z, idx, fp_status) (FCMP_NEZ_Q_BF(x, fp_status) ? y : z)
#define FMLT_Q_BF(x, y, z, idx, fp_status) (FCMP_LTZ_Q_BF(x, fp_status) ? y : z)
#define FMGE_Q_BF(x, y, z, idx, fp_status) (FCMP_GEZ_Q_BF(x, fp_status) ? y : z)
#define FMLG_Q_BF(x, y, z, idx, fp_status) (FCMP_LGZ_Q_BF(x, fp_status) ? y : z)
#define FMGU_Q_BF(x, y, z, idx, fp_status) (FCMP_GUZ_Q_BF(x, fp_status) ? y : z)
#define FMOR_Q_BF(x, y, z, idx, fp_status) (FCMP_ORZ_Q_BF(x, fp_status) ? y : z)
#define FMUN_Q_BF(x, y, z, idx, fp_status) (FCMP_UNZ_Q_BF(x, fp_status) ? y : z)
#define FMEQ_S_F(x, y, z, idx, fp_status)  (FCMP_EQZ_S_F(x, fp_status)  ? y : z)
#define FMNE_S_F(x, y, z, idx, fp_status)  (FCMP_NEZ_S_F(x, fp_status)  ? y : z)
#define FMLT_S_F(x, y, z, idx, fp_status)  (FCMP_LTZ_S_F(x, fp_status)  ? y : z)
#define FMGE_S_F(x, y, z, idx, fp_status)  (FCMP_GEZ_S_F(x, fp_status)  ? y : z)
#define FMLG_S_F(x, y, z, idx, fp_status)  (FCMP_LGZ_S_F(x, fp_status)  ? y : z)
#define FMGU_S_F(x, y, z, idx, fp_status)  (FCMP_GUZ_S_F(x, fp_status)  ? y : z)
#define FMOR_S_F(x, y, z, idx, fp_status)  (FCMP_ORZ_S_F(x, fp_status)  ? y : z)
#define FMUN_S_F(x, y, z, idx, fp_status)  (FCMP_UNZ_S_F(x, fp_status)  ? y : z)
#define FMEQ_Q_F(x, y, z, idx, fp_status)  (FCMP_EQZ_Q_F(x, fp_status)  ? y : z)
#define FMNE_Q_F(x, y, z, idx, fp_status)  (FCMP_NEZ_Q_F(x, fp_status)  ? y : z)
#define FMLT_Q_F(x, y, z, idx, fp_status)  (FCMP_LTZ_Q_F(x, fp_status)  ? y : z)
#define FMGE_Q_F(x, y, z, idx, fp_status)  (FCMP_GEZ_Q_F(x, fp_status)  ? y : z)
#define FMLG_Q_F(x, y, z, idx, fp_status)  (FCMP_LGZ_Q_F(x, fp_status)  ? y : z)
#define FMGU_Q_F(x, y, z, idx, fp_status)  (FCMP_GUZ_Q_F(x, fp_status)  ? y : z)
#define FMOR_Q_F(x, y, z, idx, fp_status)  (FCMP_ORZ_Q_F(x, fp_status)  ? y : z)
#define FMUN_Q_F(x, y, z, idx, fp_status)  (FCMP_UNZ_Q_F(x, fp_status)  ? y : z)
#define FMEQ_S_D(x, y, z, idx, fp_status)  (FCMP_EQZ_S_D(x, fp_status)  ? y : z)
#define FMNE_S_D(x, y, z, idx, fp_status)  (FCMP_NEZ_S_D(x, fp_status)  ? y : z)
#define FMLT_S_D(x, y, z, idx, fp_status)  (FCMP_LTZ_S_D(x, fp_status)  ? y : z)
#define FMGE_S_D(x, y, z, idx, fp_status)  (FCMP_GEZ_S_D(x, fp_status)  ? y : z)
#define FMLG_S_D(x, y, z, idx, fp_status)  (FCMP_LGZ_S_D(x, fp_status)  ? y : z)
#define FMGU_S_D(x, y, z, idx, fp_status)  (FCMP_GUZ_S_D(x, fp_status)  ? y : z)
#define FMOR_S_D(x, y, z, idx, fp_status)  (FCMP_ORZ_S_D(x, fp_status)  ? y : z)
#define FMUN_S_D(x, y, z, idx, fp_status)  (FCMP_UNZ_S_D(x, fp_status)  ? y : z)
#define FMEQ_Q_D(x, y, z, idx, fp_status)  (FCMP_EQZ_Q_D(x, fp_status)  ? y : z)
#define FMNE_Q_D(x, y, z, idx, fp_status)  (FCMP_NEZ_Q_D(x, fp_status)  ? y : z)
#define FMLT_Q_D(x, y, z, idx, fp_status)  (FCMP_LTZ_Q_D(x, fp_status)  ? y : z)
#define FMGE_Q_D(x, y, z, idx, fp_status)  (FCMP_GEZ_Q_D(x, fp_status)  ? y : z)
#define FMLG_Q_D(x, y, z, idx, fp_status)  (FCMP_LGZ_Q_D(x, fp_status)  ? y : z)
#define FMGU_Q_D(x, y, z, idx, fp_status)  (FCMP_GUZ_Q_D(x, fp_status)  ? y : z)
#define FMOR_Q_D(x, y, z, idx, fp_status)  (FCMP_ORZ_Q_D(x, fp_status)  ? y : z)
#define FMUN_Q_D(x, y, z, idx, fp_status)  (FCMP_UNZ_Q_D(x, fp_status)  ? y : z)

/*
 * The helper *bodies* live here: define the body-generating GEN_* macros, then
 * include the family table (which expands them).  helper-proto.h above already
 * pulled the same table in decl mode and self-cleaned its macros, so no #undef
 * wall is needed; the table self-cleans these body macros too.
 */
#define GEN_VEC_HELPER_DEFINES

/* ---- body-mode macros: expand to C function bodies ---- */
/*
 * Predicate-producing FP compares, split by predication mode so each helper is
 * branch-free on mode (picked at translate time):
 *   _p_p0     p0 -- every lane, no mask test
 *   _p_zero   unselected lanes -> 0
 *   _p_merge  unselected lanes keep the destination predicate's old bits
 * The _zero/_merge helpers only ever see a zeroing pN / merging mN (N>=1)
 * predicate: p0 is dispatched to _p_p0, and m0 is not a vector-compare encoding
 * at all -- it decodes to the scalar f<cc> compare -- so is_elem_selected() here
 * is just a predicate-bit test.  The comparison fn is evaluated only for
 * selected lanes, so env->fp_status accumulates exactly the exceptions the old
 * helper raised.
 */
/*
 * The FP hooks for the shared predicate-compare bodies (issue #433).
 *
 * These comparisons run softfloat and can raise, which their integer twins
 * cannot, so they need the same #266 entry rule as every other FP helper --
 * snapshot the sticky flags and clear them only when traps are enabled -- and
 * they need to deliver the fault, which they previously never did.
 *
 * No destination staging: PRED_CMP_BODY_*_H places RAISE ahead of its single
 * store to env->predr[dst], so a raise (which does not return) leaves the
 * destination predicate untouched by construction.  GETPC() therefore expands
 * inside the helper, where it must (issue #350).
 */
#define PRED_CMP_FP_ENTER()                                                   \
    uint16_t orig = get_float_exception_flags(&env->fp_status);               \
    tachyum_vfp_maybe_clear_flags(env, &env->fp_status)

#define PRED_CMP_FP_RAISE()  maybe_raise_fpe(env, orig, GETPC())

#define GEN_VEC_FP_CMP_PRED(name, sz, fn)                                     \
    void HELPER(v##name##f##sz##_p_p0)(CPUTACHYUMState *env,                  \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    PRED_CMP_BODY_P0_H(sz, fn(env->vfpr[src1].u##sz[i],                       \
                            env->vfpr[src2].u##sz[i], &env->fp_status),       \
                       PRED_CMP_FP_ENTER, PRED_CMP_FP_RAISE)                  \
    void HELPER(v##name##f##sz##_p_zero)(CPUTACHYUMState *env,                \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    PRED_CMP_BODY_ZERO_H(sz, fn(env->vfpr[src1].u##sz[i],                     \
                              env->vfpr[src2].u##sz[i], &env->fp_status),     \
                         PRED_CMP_FP_ENTER, PRED_CMP_FP_RAISE)                \
    void HELPER(v##name##f##sz##_p_merge)(CPUTACHYUMState *env,               \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    PRED_CMP_BODY_MERGE_H(sz, fn(env->vfpr[src1].u##sz[i],                    \
                               env->vfpr[src2].u##sz[i], &env->fp_status),    \
                          PRED_CMP_FP_ENTER, PRED_CMP_FP_RAISE)

#define GEN_VEC_FP_CMPZ_PRED(name, sz, fn)                                    \
    void HELPER(v##name##f##sz##_p_p0)(CPUTACHYUMState *env,                  \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    PRED_CMP_BODY_P0_H(sz, fn(env->vfpr[src1].u##sz[i], &env->fp_status),     \
                       PRED_CMP_FP_ENTER, PRED_CMP_FP_RAISE)                  \
    void HELPER(v##name##f##sz##_p_zero)(CPUTACHYUMState *env,                \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    PRED_CMP_BODY_ZERO_H(sz, fn(env->vfpr[src1].u##sz[i], &env->fp_status),   \
                         PRED_CMP_FP_ENTER, PRED_CMP_FP_RAISE)                \
    void HELPER(v##name##f##sz##_p_merge)(CPUTACHYUMState *env,               \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    PRED_CMP_BODY_MERGE_H(sz, fn(env->vfpr[src1].u##sz[i], &env->fp_status),  \
                          PRED_CMP_FP_ENTER, PRED_CMP_FP_RAISE)

/*
 * Mask-producing FP compares (VRF destination), compare-local split so the
 * FP-arith family keeps its single shared GEN_VEC_FP_HELPER1/2.  Same #266
 * sticky-flag handling as the shared helpers: clear float_exception_flags only
 * when traps are enabled, then re-OR the delta via maybe_raise_fpe().  _mask_p0
 * runs every lane; _mask_zero/_mask_merge use is_elem_selected().
 */
#define GEN_VFCMP2_MASK(name, sz, fn)                                         \
    void HELPER(v##name##f##sz##_mask_p0)(CPUTACHYUMState *env,               \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    {                                                                         \
        FP_VEC_ENTER();                                                       \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],            \
                                         env->vfpr[src2].u##sz[i],            \
                                         &env->fp_status);                    \
        FP_VEC_LEAVE();                                                       \
    }                                                                         \
    void HELPER(v##name##f##sz##_mask_zero)(CPUTACHYUMState *env,             \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        FP_VEC_ENTER();                                                       \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],        \
                                             env->vfpr[src2].u##sz[i],        \
                                             &env->fp_status);                \
            else                                                              \
                env->vfpr[dst].u##sz[i] = 0;                                  \
        FP_VEC_LEAVE();                                                       \
    }                                                                         \
    void HELPER(v##name##f##sz##_mask_merge)(CPUTACHYUMState *env,            \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1, const uint32_t src2)                 \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        FP_VEC_ENTER();                                                       \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],        \
                                             env->vfpr[src2].u##sz[i],        \
                                             &env->fp_status);                \
        FP_VEC_LEAVE();                                                       \
    }

#define GEN_VFCMP1_MASK(name, sz, fn)                                         \
    void HELPER(v##name##f##sz##_mask_p0)(CPUTACHYUMState *env,               \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    {                                                                         \
        FP_VEC_ENTER();                                                       \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],            \
                                         &env->fp_status);                    \
        FP_VEC_LEAVE();                                                       \
    }                                                                         \
    void HELPER(v##name##f##sz##_mask_zero)(CPUTACHYUMState *env,             \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        FP_VEC_ENTER();                                                       \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],        \
                                             &env->fp_status);                \
            else                                                              \
                env->vfpr[dst].u##sz[i] = 0;                                  \
        FP_VEC_LEAVE();                                                       \
    }                                                                         \
    void HELPER(v##name##f##sz##_mask_merge)(CPUTACHYUMState *env,            \
                    const uint32_t dst, const uint32_t pred,                  \
                    const uint32_t src1)                                      \
    {                                                                         \
        const PRED_T mask = env->predr[pred & PRED_mask];                     \
        FP_VEC_ENTER();                                                       \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                     \
            if (is_elem_selected(pred, mask, i, sz))                          \
                env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],        \
                                             &env->fp_status);                \
        FP_VEC_LEAVE();                                                       \
    }

/*
 * Select-by-compare (VM<cc>): compare src1 to zero, write src2 or src3 per lane.
 * Compare-local split of the shared GEN_VEC_FP_HELPER3 (which the FP fma family
 * keeps).  Preserves that helper's per-lane float_status dance so each element's
 * exceptions are isolated then OR-ed into the cumulative flags.  _p0 runs every
 * lane; _zero/_merge use is_elem_selected().
 */
#define GEN_VFSEL(name, sz, fn)                                                   \
    void HELPER(v##name##f##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,    \
                    const uint32_t pred, const uint32_t src1,                     \
                    const uint32_t src2, const uint32_t src3)                     \
    {                                                                             \
        FP_VEC_ENTER();                                                           \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++) {                       \
            float_status fs = env->fp_status;                                     \
            tachyum_vfp_maybe_clear_flags(env, &fs);                              \
            env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],                \
                                         env->vfpr[src2].u##sz[i],                \
                                         env->vfpr[src3].u##sz[i], i, &fs);       \
            uint16_t curr = get_float_exception_flags(&fs);                       \
            uint16_t cum = get_float_exception_flags(&env->fp_status);            \
            set_float_exception_flags(cum | curr, &env->fp_status);               \
        }                                                                         \
        FP_VEC_LEAVE();                                                           \
    }                                                                             \
    void HELPER(v##name##f##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,  \
                    const uint32_t pred, const uint32_t src1,                     \
                    const uint32_t src2, const uint32_t src3)                     \
    {                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
        FP_VEC_ENTER();                                                           \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                         \
            if (is_elem_selected(pred, mask, i, sz)) {                            \
                float_status fs = env->fp_status;                                 \
                tachyum_vfp_maybe_clear_flags(env, &fs);                          \
                env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],            \
                                             env->vfpr[src2].u##sz[i],            \
                                             env->vfpr[src3].u##sz[i], i, &fs);   \
                uint16_t curr = get_float_exception_flags(&fs);                   \
                uint16_t cum = get_float_exception_flags(&env->fp_status);        \
                set_float_exception_flags(cum | curr, &env->fp_status);           \
            } else                                                                \
                env->vfpr[dst].u##sz[i] = 0;                                      \
        FP_VEC_LEAVE();                                                           \
    }                                                                             \
    void HELPER(v##name##f##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst, \
                    const uint32_t pred, const uint32_t src1,                     \
                    const uint32_t src2, const uint32_t src3)                     \
    {                                                                             \
        const PRED_T mask = env->predr[pred & PRED_mask];                         \
        FP_VEC_ENTER();                                                           \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                         \
            if (is_elem_selected(pred, mask, i, sz)) {                            \
                float_status fs = env->fp_status;                                 \
                tachyum_vfp_maybe_clear_flags(env, &fs);                          \
                env->vfpr[dst].u##sz[i] = fn(env->vfpr[src1].u##sz[i],            \
                                             env->vfpr[src2].u##sz[i],            \
                                             env->vfpr[src3].u##sz[i], i, &fs);   \
                uint16_t curr = get_float_exception_flags(&fs);                   \
                uint16_t cum = get_float_exception_flags(&env->fp_status);        \
                set_float_exception_flags(cum | curr, &env->fp_status);           \
            }                                                                     \
        FP_VEC_LEAVE();                                                           \
    }

/*
 * to-float compares (V<cc> / V<cc>Z): the result lands in the vector register
 * as FP 1.0 or 0.0 rather than as a predicate or an all-ones mask.  The 1.0 is
 * produced by the assignment itself -- .f32[]/.f64[] are C float/double, so the
 * bool an FCMP_*_{F,D} returns converts to 1.0/0.0, while .f16[] is a uint16_t
 * and FCMP_*_BF already hands back the bfloat16_one/bfloat16_zero bit pattern.
 * Un-selected lanes are zeroed through the integer `field` view to keep that a
 * raw bit clear rather than a float store of 0.0.
 *
 * Both flavors come in signaling (_s) and quiet (_q) forms, and a signaling
 * compare raises Invalid on any NaN, so both need the sticky-flag save/restore
 * for maybe_raise_fpe() to deliver an enabled FP trap.  The 2-operand family
 * was missing that plumbing before this split (the z family always had it).
 */
#define GEN_VFCMP2_FLOAT(name, sz, field, fn)                                  \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,    \
                    const uint32_t pred,                                       \
                    const uint32_t src1, const uint32_t src2)                  \
    {                                                                          \
        FP_VEC_ENTER();                                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            env->vfpr[dst].f##sz[i] = fn(env->vfpr[src1].field[i],             \
                                         env->vfpr[src2].field[i],             \
                                         &env->fp_status);                     \
        FP_VEC_LEAVE();                                                        \
    }                                                                          \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,  \
                    const uint32_t pred,                                       \
                    const uint32_t src1, const uint32_t src2)                  \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
        FP_VEC_ENTER();                                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            if (is_elem_selected(pred, mask, i, sz))                           \
                env->vfpr[dst].f##sz[i] = fn(env->vfpr[src1].field[i],         \
                                             env->vfpr[src2].field[i],         \
                                             &env->fp_status);                 \
            else                                                               \
                env->vfpr[dst].field[i] = 0;                                   \
        FP_VEC_LEAVE();                                                        \
    }                                                                          \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst, \
                    const uint32_t pred,                                       \
                    const uint32_t src1, const uint32_t src2)                  \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
        FP_VEC_ENTER();                                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            if (is_elem_selected(pred, mask, i, sz))                           \
                env->vfpr[dst].f##sz[i] = fn(env->vfpr[src1].field[i],         \
                                             env->vfpr[src2].field[i],         \
                                             &env->fp_status);                 \
        FP_VEC_LEAVE();                                                        \
    }

#define GEN_VFCMP1_FLOAT(name, sz, field, fn)                                  \
    void HELPER(v##name##sz##_p0)(CPUTACHYUMState *env, const uint32_t dst,    \
                    const uint32_t pred, const uint32_t src1)                  \
    {                                                                          \
        FP_VEC_ENTER();                                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            env->vfpr[dst].f##sz[i] = fn(env->vfpr[src1].field[i],             \
                                         &env->fp_status);                     \
        FP_VEC_LEAVE();                                                        \
    }                                                                          \
    void HELPER(v##name##sz##_zero)(CPUTACHYUMState *env, const uint32_t dst,  \
                    const uint32_t pred, const uint32_t src1)                  \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
        FP_VEC_ENTER();                                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            if (is_elem_selected(pred, mask, i, sz))                           \
                env->vfpr[dst].f##sz[i] = fn(env->vfpr[src1].field[i],         \
                                             &env->fp_status);                 \
            else                                                               \
                env->vfpr[dst].field[i] = 0;                                   \
        FP_VEC_LEAVE();                                                        \
    }                                                                          \
    void HELPER(v##name##sz##_merge)(CPUTACHYUMState *env, const uint32_t dst, \
                    const uint32_t pred, const uint32_t src1)                  \
    {                                                                          \
        const PRED_T mask = env->predr[pred & PRED_mask];                      \
        FP_VEC_ENTER();                                                        \
        for (unsigned i = 0; i < VEC_LANES(env, sz); i++)                      \
            if (is_elem_selected(pred, mask, i, sz))                           \
                env->vfpr[dst].f##sz[i] = fn(env->vfpr[src1].field[i],         \
                                             &env->fp_status);                 \
        FP_VEC_LEAVE();                                                        \
    }

/*
 * Scalar FP compares (F<cc> / F<cc>Z), moved here from fpu_helper.c so every
 * FP-compare helper lives in one file (issue #374).  Each CC exists in the same
 * three result shapes as its vector counterpart, at each width:
 *   fcmp_<cc>_{bf,f,d}     FP 1.0 / 0.0   (the V<cc> to-float shape)
 *   fcmp_<cc>_{h,w,l}      ~0 / 0         (the mask shape)
 *   fcmp_<cc>_{bf,f,d}_z   1 / 0          (the predicate shape)
 * so they fold into the very same per-CC table lines as the vector families.
 * This replaces the standing "these helpers are very repetitive -- use some
 * macros to help?" note that sat above the 432 hand-written one-liners.
 *
 * The scalar fm<cc> cmov needs nothing here: it is a translate-side movcond
 * (tachyum_insn_translate_fcmov) driven by the fcmp_<cc>z_* helpers below.
 *
 * CHECK() comes from fp-check.h and expands to the helper's return statement.
 */
#define GEN_FCMP2_SCALAR(cc, BASE, SQ, fsz, isz, T, W)                        \
    target_ulong HELPER(fcmp_##cc##_##fsz)(CPUTACHYUMState *env,              \
                    uint64_t frs1, uint64_t frs2)                             \
    {                                                                         \
        CHECK(FCMP_##BASE##_##SQ##_##W(frs1, frs2, &env->fp_status)           \
                  ? T##_one : T##_zero);                                      \
    }                                                                         \
    target_ulong HELPER(fcmp_##cc##_##isz)(CPUTACHYUMState *env,              \
                    uint64_t frs1, uint64_t frs2)                             \
    {                                                                         \
        CHECK(FCMP_##BASE##_##SQ##_##W(frs1, frs2, &env->fp_status)           \
                  ? ~0UL : 0);                                                \
    }                                                                         \
    target_ulong HELPER(fcmp_##cc##_##fsz##_z)(CPUTACHYUMState *env,          \
                    uint64_t frs1, uint64_t frs2)                             \
    {                                                                         \
        CHECK(FCMP_##BASE##_##SQ##_##W(frs1, frs2, &env->fp_status) ? 1 : 0); \
    }

#define GEN_FCMP1_SCALAR(cc, BASE, SQ, fsz, isz, T, W)                        \
    target_ulong HELPER(fcmp_##cc##_##fsz)(CPUTACHYUMState *env,              \
                    uint64_t frs1)                                            \
    {                                                                         \
        CHECK(FCMP_##BASE##_##SQ##_##W(frs1, &env->fp_status)                 \
                  ? T##_one : T##_zero);                                      \
    }                                                                         \
    target_ulong HELPER(fcmp_##cc##_##isz)(CPUTACHYUMState *env,              \
                    uint64_t frs1)                                            \
    {                                                                         \
        CHECK(FCMP_##BASE##_##SQ##_##W(frs1, &env->fp_status) ? ~0UL : 0);    \
    }                                                                         \
    target_ulong HELPER(fcmp_##cc##_##fsz##_z)(CPUTACHYUMState *env,          \
                    uint64_t frs1)                                            \
    {                                                                         \
        CHECK(FCMP_##BASE##_##SQ##_##W(frs1, &env->fp_status) ? 1 : 0);       \
    }

#include "vrf-cmp-fp.h.inc"
