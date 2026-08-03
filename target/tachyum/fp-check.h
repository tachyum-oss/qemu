/*
 * Tachyum scalar FP helper exception wrapper.
 *
 * Split out of fpu_helper.c so the scalar compare helpers can live in
 * vrf_cmp_fp_helper.c next to their vector counterparts.  Deliberately its own
 * header rather than a slot in math_helper.h: CHECK() returns from the
 * enclosing function, so it should reach only the two files that use it.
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

#ifndef TARGET_TACHYUM_FP_CHECK_H
#define TARGET_TACHYUM_FP_CHECK_H

/*
 * Evaluate v and return it from the enclosing helper, delivering an FP fault
 * first if v raised a flag the guest has enabled.  The flags are cleared up
 * front only when traps are enabled, so that in the common untrapped case they
 * stay sticky and QEMU's can_use_fpu() hardfloat path keeps working (issue
 * #266); tachyum_vfp_maybe_clear_flags() below applies the same rule to the
 * vector helpers.
 *
 * NOTE: this expands to a return statement -- it is the tail of a helper, not
 * an expression.
 */
#define CHECK(v)                                                        \
    do {                                                                \
        if (env->fpe_enables_qemu) {                                    \
            uint16_t orig = get_float_exception_flags(&env->fp_status); \
            set_float_exception_flags(0, &env->fp_status);              \
            uint64_t ret = v;                                           \
            maybe_raise_fpe(env, orig, GETPC());                                 \
            return ret;                                                 \
        }                                                               \
        return v;                                                       \
    } while (0)

/*
 * The vector-helper half of the same rule (issue #266).
 *
 * A vector helper cannot use CHECK(): it writes lane by lane and returns void,
 * so it snapshots the sticky flags on entry, calls this, and ends with
 * maybe_raise_fpe(env, orig, GETPC()).  Clearing only when traps are enabled is what
 * keeps the inexact flag sticky in the untrapped case, so can_use_fpu() takes
 * the hardfloat path instead of routing every element through softfloat --
 * softfloat dominated the profile in #266.  maybe_raise_fpe() re-ORs the delta
 * and is a no-op when traps are off, so the visible FCSR sticky flags and trap
 * behavior are unchanged either way.
 */
static inline void tachyum_vfp_maybe_clear_flags(CPUTACHYUMState *env,
                                                 float_status *s)
{
    if (env->fpe_enables_qemu) {
        set_float_exception_flags(0, s);
    }
}

/*
 * Fault semantics for the vector helpers (issue #432).
 *
 * An FP exception is a fault: the instruction does not complete, so its
 * destination has to read as it did before.  The vector helpers write their
 * destination lane by lane and only then ask whether an enabled exception
 * fired, so by that point the register already holds results -- and for a
 * vector op the rule is all-or-nothing, no partially committed lanes.
 *
 * Rather than restructure two dozen differently-shaped lane loops to compute
 * into scratch and commit at the end, the destination is snapshotted on entry
 * and put back on the way out if the instruction turns out to fault.  The
 * observable result is the same and it does not care how the loop writes.
 *
 * Both halves are gated on trap enables, which is what keeps this off the hot
 * path: with none armed no fault can occur, so nothing is copied and the exit
 * is the plain maybe_raise_fpe() it always was.  Same gate as the entry-side
 * flag clear above (issue #266).
 *
 * The mask-producing FP compares in vrf_cmp_fp_helper.c bracket themselves the
 * same way -- their destination is a vector register too.  Their
 * predicate-producing siblings need nothing here: they never call
 * maybe_raise_fpe() at all, so they deliver no FP fault to have semantics for.
 */
/*
 * Out of line on purpose.  Inlined, the register-sized copy and its AVX
 * clobbers raise the enclosing helper's register pressure enough that GCC
 * spills the destination offset and reloads it *inside* the per-lane loop --
 * a cost paid by every lane of every op, fault enables armed or not, which
 * measured at +0.7% instructions retired on a vector-add benchmark.  Behind a
 * call, the fast path is a test and a not-taken branch and the lane loop keeps
 * the codegen it had.
 */
static void __attribute__((noinline))
tachyum_vfp_stage_vd_1(CPUTACHYUMState *env, unsigned dst)
{
    env->fp_fault_vd = env->vfpr[dst];
}

static inline void tachyum_vfp_stage_vd(CPUTACHYUMState *env, unsigned dst)
{
    if (unlikely(env->fpe_enables_qemu)) {
        tachyum_vfp_stage_vd_1(env, dst);
    }
}

static inline bool tachyum_vfp_faulting(CPUTACHYUMState *env)
{
    return unlikely(env->fpe_enables_qemu) &&
           (get_float_exception_flags(&env->fp_status) & env->fpe_enables_qemu);
}

/* Out of line for the same reason as the entry half. */
static void __attribute__((noinline))
tachyum_vfp_unstage_vd_1(CPUTACHYUMState *env, unsigned dst)
{
    env->vfpr[dst] = env->fp_fault_vd;
}

static inline void tachyum_vfp_leave_vd(CPUTACHYUMState *env, uint16_t orig,
                                        unsigned dst, uintptr_t retaddr)
{
    if (tachyum_vfp_faulting(env)) {
        tachyum_vfp_unstage_vd_1(env, dst);
    }
    maybe_raise_fpe(env, orig, retaddr);
}

/*
 * How a vector FP helper brackets its softfloat work: FP_VEC_ENTER() first,
 * FP_VEC_LEAVE() on every return path.  Both name 'env', 'dst' and (for LEAVE)
 * the 'orig' that ENTER declares, which every generator in vrf-fp.h.inc and
 * vrf_cmp_fp_helper.c has in scope.
 *
 * GETPC() is expanded here, at the macro use site inside the helper, and must
 * stay there: evaluated one frame deeper it names the wrong instruction, which
 * was issue #350.
 */
#define FP_VEC_ENTER()                                                  \
    uint16_t orig = get_float_exception_flags(&env->fp_status);         \
    tachyum_vfp_maybe_clear_flags(env, &env->fp_status);                \
    tachyum_vfp_stage_vd(env, dst)

#define FP_VEC_LEAVE()  tachyum_vfp_leave_vd(env, orig, dst, GETPC())

#endif /* TARGET_TACHYUM_FP_CHECK_H */
