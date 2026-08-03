/*
 * Tachyum FPU Emulation Helpers for QEMU.
 *
 * Based on RISC-V FPU Emulation
 *
 * Copyright (c) 2016-2017 Sagar Karandikar, sagark@eecs.berkeley.edu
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
#include "math_helper.h"
#include "cpu.h"
#include "qemu/host-utils.h"
#include "exec/helper-proto.h"
#include "fp-check.h"

#define FP_FLAGS_SHIFT (R_FCSR_V_SHIFT - R_FCSR_VE_SHIFT)

/* we're using positions of enable bits and assume order is the same as flags */
G_STATIC_ASSERT((unsigned)R_FCSR_VE_MASK == (unsigned)float_flag_invalid);
G_STATIC_ASSERT(R_FCSR_DE_MASK == ((unsigned)float_flag_input_denormal_used >> 13));
G_STATIC_ASSERT(R_FCSR_ZE_MASK == ((unsigned)float_flag_divbyzero << 1));
G_STATIC_ASSERT(R_FCSR_OE_MASK == ((unsigned)float_flag_overflow << 1));
G_STATIC_ASSERT(R_FCSR_UE_MASK == ((unsigned)float_flag_underflow << 1));
G_STATIC_ASSERT(R_FCSR_IE_MASK == ((unsigned)float_flag_inexact << 1));

target_ulong tachyum_cpu_get_fflags(float_status *status)
{
    int qemu_flags = get_float_exception_flags(status);

    /* we will use some assumptions to make it faster. Static asserts above will guard it */
    target_ulong hw_flags = qemu_flags & float_flag_invalid;
    hw_flags |= (qemu_flags & (float_flag_divbyzero | float_flag_overflow | float_flag_underflow | float_flag_inexact)) << 1;
    hw_flags |= (qemu_flags & float_flag_input_denormal_used) >> 13;

    // XXX - x86 set U and I when FTZ is set and it flushes a tiny result to 0
    //       (not sure if we should do the same)
    hw_flags |= (qemu_flags & float_flag_output_denormal_flushed) ? R_FCSR_UE_MASK | R_FCSR_IE_MASK : 0;

    return hw_flags << FP_FLAGS_SHIFT;
}

static void tachyum_cpu_set_fflags(float_status *status, target_ulong hard)
{
    int soft = 0;

    soft |= (hard & R_FCSR_V_MASK) ? float_flag_invalid             : 0;
    soft |= (hard & R_FCSR_Z_MASK) ? float_flag_divbyzero           : 0;
    soft |= (hard & R_FCSR_D_MASK) ? float_flag_input_denormal_used : 0;
    soft |= (hard & R_FCSR_O_MASK) ? float_flag_overflow            : 0;
    soft |= (hard & R_FCSR_U_MASK) ? float_flag_underflow           : 0;
    soft |= (hard & R_FCSR_I_MASK) ? float_flag_inexact             : 0;

    set_float_exception_flags(soft, status);
}

// XXX - Should tachyum-cpu_registers.h create symbolic names for values
//       in a bitfield like the rounding modes?
// XXX - Add an assert that SPR_FCSR_RM_LEN is 2?
static target_ulong tachyum_cpu_get_rm(float_status *status)
{
    FloatRoundMode softrm = get_float_rounding_mode(status);
    switch (softrm) {
    case float_round_nearest_even: return 0;
    case float_round_up:           return 1;
    case float_round_down:         return 2;
    case float_round_to_zero:      return 3;
    default: g_assert_not_reached(); // we only support 4 rounding modes in FCSR.RM
    }
}

static void tachyum_cpu_set_rm(float_status *status, target_ulong hardrm)
{
    switch (hardrm) {
    case 0: set_float_rounding_mode(float_round_nearest_even, status); return;
    case 1: set_float_rounding_mode(float_round_up,           status); return;
    case 2: set_float_rounding_mode(float_round_down,         status); return;
    case 3: set_float_rounding_mode(float_round_to_zero,      status); return;
    }
}

static target_ulong tachyum_cpu_get_masks(CPUTACHYUMState *env)
{
    uint32_t soft = env->fpe_enables_qemu;
    target_ulong hardmasks = 0;

    hardmasks |= soft & float_flag_invalid             ? R_FCSR_VE_MASK : 0;
    hardmasks |= soft & float_flag_divbyzero           ? R_FCSR_ZE_MASK : 0;
    hardmasks |= soft & float_flag_input_denormal_used ? R_FCSR_DE_MASK : 0;
    hardmasks |= soft & float_flag_overflow            ? R_FCSR_OE_MASK : 0;
    hardmasks |= soft & float_flag_underflow           ? R_FCSR_UE_MASK : 0;
    hardmasks |= soft & float_flag_inexact             ? R_FCSR_IE_MASK : 0;

    return hardmasks;
}

static void tachyum_cpu_set_masks(CPUTACHYUMState *env, target_ulong hardmasks)
{
    uint32_t soft = 0;

    soft |= hardmasks & R_FCSR_VE_MASK ? float_flag_invalid             : 0;
    soft |= hardmasks & R_FCSR_ZE_MASK ? float_flag_divbyzero           : 0;
    soft |= hardmasks & R_FCSR_DE_MASK ? float_flag_input_denormal_used : 0;
    soft |= hardmasks & R_FCSR_OE_MASK ? float_flag_overflow            : 0;
    soft |= hardmasks & R_FCSR_UE_MASK ? float_flag_underflow           : 0;
    soft |= hardmasks & R_FCSR_IE_MASK ? float_flag_inexact             : 0;

    env->fpe_enables_qemu = soft;
}

target_ulong tachyum_cpu_get_fcsr(CPUTACHYUMState *env)
{
    // XXX we should only replace flags portion of FCSR with value from env. The rest can't change since last write to FCSR
    float_status *status = &env->fp_status;

    target_ulong hard = tachyum_cpu_get_fflags(status) | tachyum_cpu_get_masks(env);

    hard |= FIELD_DP64(0, FCSR, RM,  tachyum_cpu_get_rm(status));
    hard |= FIELD_DP64(0, FCSR, FTZ, get_flush_to_zero(status));
    hard |= FIELD_DP64(0, FCSR, DAZ, get_flush_inputs_to_zero(status));

    return hard;
}

void tachyum_cpu_set_fcsr(CPUTACHYUMState *env, target_ulong hard)
{
    tachyum_cpu_set_masks(env, hard);
    tachyum_cpu_set_fflags(&env->fp_status, hard);

    tachyum_cpu_set_rm(&env->fp_status, FIELD_EX64(hard, FCSR, RM));
    set_flush_to_zero(FIELD_EX64(hard, FCSR, FTZ), &env->fp_status);
    set_flush_inputs_to_zero(FIELD_EX64(hard, FCSR, DAZ), &env->fp_status);
}

/*
 * Spread the six FCSR-ordered flag bits (V,D,Z,O,U,I at [5:0]) over the two
 * places an FP fault reports them.
 *
 * xESR keeps FCSR's order, so its C field is one shift.  xISR does not: it
 * runs FPI,FPU,FPO,FPZ,FPV,FPD upwards from bit 38, the reverse of FCSR for
 * everything but V and D.  The single shift that used to fill it therefore
 * placed Z, O, U and I on top of FDT/FDS instead, corrupting fields that have
 * nothing to do with FP.
 */
static target_ulong fp_flags_to_esr(target_ulong flags)
{
    return flags << R_xESR_CV_SHIFT;
}

static target_ulong fp_flags_to_isr(target_ulong flags)
{
    return (flags & R_FCSR_VE_MASK ? R_xISR_FPV_MASK : 0)
         | (flags & R_FCSR_DE_MASK ? R_xISR_FPD_MASK : 0)
         | (flags & R_FCSR_ZE_MASK ? R_xISR_FPZ_MASK : 0)
         | (flags & R_FCSR_OE_MASK ? R_xISR_FPO_MASK : 0)
         | (flags & R_FCSR_UE_MASK ? R_xISR_FPU_MASK : 0)
         | (flags & R_FCSR_IE_MASK ? R_xISR_FPI_MASK : 0);
}

/*
 * Deliver an FP fault if this instruction raised a flag the guest enabled.
 *
 * The flags this instruction produced are OR-ed into FCSR either way: the
 * status update survives the fault (issue #432), it is only the destination
 * register write that a fault suppresses.  When enables are armed the caller
 * cleared the flags on entry, so fp_status holds exactly this instruction's
 * contribution and 'orig' holds what was sticky before; when they are not, the
 * entry-side clear did not run, the two overlap, and the OR is a no-op.
 *
 * That is also why the hardware-encoded value is read before the OR -- after
 * it, this instruction's flags are no longer separable from the older ones.
 */
void maybe_raise_fpe(CPUTACHYUMState *env, uint16_t orig_qemu_flags,
                     uintptr_t retaddr)
{
    uint16_t new_qemu_flags = get_float_exception_flags(&env->fp_status);
    bool faulting = unlikely(new_qemu_flags & env->fpe_enables_qemu);
    /* Conditional so the far more common no-fault exit does not pay for it. */
    target_ulong produced = faulting
        ? tachyum_cpu_get_fflags(&env->fp_status) >> FP_FLAGS_SHIFT : 0;

    set_float_exception_flags(new_qemu_flags | orig_qemu_flags, &env->fp_status);

    if (faulting) {
        tachyum_set_except_esr(env, fp_flags_to_esr(produced));
        tachyum_raise_isr_exception(env,
            ASSEMBLE_xISR_FPE(V_FP_FAULT, F_FP_FAULT,
                              fp_flags_to_isr(produced)),
            retaddr);
    }
}

