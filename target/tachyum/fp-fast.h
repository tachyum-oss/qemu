/*
 * Tachyum vector-FP host-SIMD fast path (issue #363).
 *
 * Copyright (c) 2026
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

#ifndef TARGET_TACHYUM_FP_FAST_H
#define TARGET_TACHYUM_FP_FAST_H

#include "fpu/softfloat-helpers.h"

/*
 * The lane loops in vrf-fp.h.inc call one out-of-line, individually guarded
 * softfloat entry point per element.  For a VLEN-1024 f32 op that is 32 calls
 * to float32_add(), each re-running the entire hardfloat guard chain --
 * can_use_fpu(), the input-flush test, the zero-or-normal precheck, the
 * inf/underflow postcheck -- around a single host addss.  Issue #363 measured
 * that at 95% of the runtime of a vector-FP benchmark, and 6.5x slower than
 * tachy-run, which is an interpreter that simply does the op in host SIMD.
 *
 * Every one of those guards is loop-invariant across the lanes of one vector
 * op, so this header lifts them out and does the whole register at once:
 *
 *   1. tachyum_vfp_fast_ok() tests the preconditions, once per op.
 *   2. The op runs over every lane in host vectors, into a scratch register.
 *   3. A vectorized anomaly test, accumulated across all lanes, asks whether
 *      any lane needed softfloat after all.
 *   4. Clean -> commit the scratch to the destination and the helper is done.
 *      Otherwise nothing is written and the caller falls through to its
 *      ordinary per-element loop, which recomputes the register the slow way.
 *
 * The common case is one well-predicted branch per vector op.  Anything
 * unusual costs one wasted SIMD pass and is then handled by exactly the code
 * that handled it before.  The fallback is deliberately all-or-nothing per
 * vector op rather than per lane -- a per-lane fixup would need the lane's
 * softfloat result to depend on flags the fast lanes did not raise -- and the
 * scratch register is what makes that safe when dst aliases a source.
 *
 *
 * Why the anomaly test is sufficient
 * ----------------------------------
 * On the fast path the host computes the result and QEMU updates no exception
 * flags at all, so the test has to reject every lane where either of those
 * could be wrong.
 *
 * Flags.  float_flag_inexact is required to be sticky-set already -- the same
 * trick can_use_fpu() plays, since a flag that is set cannot be set again, so
 * the op owes nothing.  #266's rule (fp-check.h) is what keeps it sticky when
 * no trap is armed.  The rest are excluded by construction:
 *
 *   invalid, divbyzero       arise only from NaN/Inf/zero operands, and every
 *                            such case yields an Inf or NaN result -> rejected
 *                            by the result test.
 *   overflow                 result is Inf -> rejected.
 *   underflow                result is denormal -> rejected.  A zero result is
 *                            discussed under "zero results" below.  A normal
 *                            result is safe to accept only because cpu.c sets
 *                            float_tininess_after_rounding: a value that is
 *                            tiny before rounding but rounds up to the
 *                            smallest normal is then not tiny and owes no
 *                            underflow.  Under before-rounding tininess it
 *                            would, and this test would be wrong.
 *   input_denormal_used      Tachyum reports this one in FCSR.D (fpu_helper.c)
 *                            and softfloat raises it for a denormal operand of
 *                            any add, sub or mul (softfloat-parts.c.inc), so
 *                            denormal operands are rejected outright.
 *   output_denormal_flushed  only with FTZ, which the gate excludes.
 *
 * Values.  With round-nearest-even and no FTZ/DAZ, host arithmetic on operands
 * that are zero or normal, producing a zero or normal result, is plain IEEE
 * 754 and therefore bit-identical to softfloat.  The two diverge only on NaN
 * payload propagation -- Tachyum sets float_2nan_prop_ab and its own
 * default-NaN pattern in cpu.c, the host has its own rule -- and on denormals,
 * and the test rejects every lane involving either.  This is also why the fast
 * path can never be extended to handle NaN inline: the divergence is real, not
 * an artifact of the guard chain.
 *
 * Zero results.  A zero result is accepted, deliberately: rejecting it would
 * drop a whole vector to the slow path for something as ordinary as adding
 * into a zeroed accumulator.  It is safe for add and sub, where a zero result
 * from zero-or-normal operands is always exact -- the sum of two normals is
 * either exactly zero or at least the smallest denormal in magnitude, which is
 * representable -- so there is no underflow or inexactness to report.  It is
 * not safe for mul, where normal * normal can round to zero with underflow and
 * inexact set, so the mul test additionally rejects a zero result unless one
 * of the operands was itself zero.
 *
 *
 * Known cost: denormal operands
 * -----------------------------
 * The arithmetic runs before the operands are classified, so a vector holding
 * a denormal pays a host denormal assist (on x86, tens to hundreds of cycles)
 * and then falls back and pays the scalar path too.  The scalar path rejects
 * denormals before touching host FP, so it never pays the assist.  That makes
 * denormal-heavy code somewhat slower than it is today, in exchange for the
 * common case being several times faster.  Classifying the operands in a
 * separate pass first would avoid it at ~20-30% of the common-case win; if a
 * workload ever cares, that is the knob.
 */

/* Set to 1 to compile the fast path out, for A/B differential testing. */
#define TACHYUM_VFP_FAST_DISABLED 0

/*
 * How much of a vector register to chew per loop iteration.  GCC splits a
 * vector wider than the host has into the widest it does have, so asking for
 * 64 bytes costs nothing on a narrower host (SSE2 is baseline x86-64, NEON
 * baseline aarch64, and a host with no vector unit at all still gets correct
 * scalar code) while letting a wider host use what it has -- for a 128-byte
 * register that is the difference between 8 iterations and 2.  Capped at the
 * register size so a narrow-VLEN build does not step past the end.
 *
 * Which width you actually get is decided by the host compiler's default
 * -march, not by anything QEMU passes: the -msse2 on the compile line is a
 * floor, not a ceiling, and the build sets no -march at all.  With the
 * toolchain this tree builds against (GCC configured --with-arch=znver5) that
 * means AVX-512, and these helpers really do come out using zmm and k-mask
 * compares.  Read it out of "$CC -Q --help=target | grep -- -march=" rather
 * than off the compile line, which misleads.
 */
#define VFP_CHUNK ((VLEN_BITS / 8) < 64 ? (VLEN_BITS / 8) : 64)
QEMU_BUILD_BUG_ON((VLEN_BITS / 8) % VFP_CHUNK != 0);

typedef uint32_t vfp_u32v __attribute__((vector_size(VFP_CHUNK)));
typedef uint64_t vfp_u64v __attribute__((vector_size(VFP_CHUNK)));
typedef float    vfp_f32v __attribute__((vector_size(VFP_CHUNK)));
typedef double   vfp_f64v __attribute__((vector_size(VFP_CHUNK)));

/*
 * Chunk load, store and bit-reinterpret.  All three go through memcpy rather
 * than a pointer cast: the register is reached through a union member of a
 * different type and at an offset with no alignment guarantee, and memcpy is
 * the one spelling that owes nothing to either.  It compiles to the same
 * single move a cast would.
 */
#define VFP_ACCESS_GEN(sz)                                                    \
    static inline vfp_f##sz##v vfp_ld##sz(const void *p)                      \
    {                                                                         \
        vfp_f##sz##v v;                                                       \
                                                                              \
        __builtin_memcpy(&v, p, sizeof(v));                                   \
        return v;                                                             \
    }                                                                         \
    static inline void vfp_st##sz(void *p, vfp_f##sz##v v)                    \
    {                                                                         \
        __builtin_memcpy(p, &v, sizeof(v));                                   \
    }                                                                         \
    static inline vfp_u##sz##v vfp_bits##sz(vfp_f##sz##v v)                   \
    {                                                                         \
        vfp_u##sz##v u;                                                       \
                                                                              \
        __builtin_memcpy(&u, &v, sizeof(u));                                  \
        return u;                                                             \
    }

VFP_ACCESS_GEN(32)
VFP_ACCESS_GEN(64)

/* Exponent, mantissa and sign-stripping masks, per element width. */
#define VFP_EXP32  0x7f800000u
#define VFP_MANT32 0x007fffffu
#define VFP_ABS32  0x7fffffffu
#define VFP_EXP64  0x7ff0000000000000ull
#define VFP_MANT64 0x000fffffffffffffull
#define VFP_ABS64  0x7fffffffffffffffull

/*
 * The once-per-op precondition.  Note that testing fpe_enables_qemu is
 * redundant -- with a trap armed FP_VEC_ENTER() has already cleared the sticky
 * flags, so the inexact test below would fail -- but it is one predictable
 * branch, and it makes it plain that the fault staging in fp-check.h never has
 * to reason about a lane this file computed.
 */
static inline bool tachyum_vfp_fast_ok(CPUTACHYUMState *env)
{
    const float_status *s = &env->fp_status;

    return !TACHYUM_VFP_FAST_DISABLED &&
           likely(!env->fpe_enables_qemu) &&
           likely(get_float_exception_flags(s) & float_flag_inexact) &&
           likely(get_float_rounding_mode(s) == float_round_nearest_even) &&
           likely(!get_flush_to_zero(s)) &&
           likely(!get_flush_inputs_to_zero(s));
}

/* Is any lane of the anomaly accumulator set?  Asked once per op. */
static inline bool tachyum_vfp_any_lane(const void *chunk)
{
    uint64_t acc = 0;
    unsigned i;

    for (i = 0; i < VFP_CHUNK / sizeof(uint64_t); i++) {
        uint64_t w;

        __builtin_memcpy(&w, (const char *)chunk + i * sizeof(w), sizeof(w));
        acc |= w;
    }
    return acc != 0;
}

/* Host arithmetic, on host vectors. */
#define VFP_HOST_ADD(a, b) ((a) + (b))
#define VFP_HOST_SUB(a, b) ((a) - (b))
#define VFP_HOST_MUL(a, b) ((a) * (b))

/*
 * The op-specific extra anomaly term, as a mask to fold into the rest.  Only
 * mul has one: see "zero results" above.  If either operand is zero the
 * product is exactly zero and no flag is owed; if neither is, a zero product
 * means the real result underflowed all the way to zero, which owes underflow
 * and inexact.
 */
#define VFP_ZERO_NONE(sz, a, b, r) ((vfp_u##sz##v){ 0 })
#define VFP_ZERO_MUL(sz, a, b, r)                                             \
    ((vfp_u##sz##v)(((((r) & VFP_ABS##sz) == 0) &                             \
                     (((a) & VFP_ABS##sz) != 0) &                             \
                     (((b) & VFP_ABS##sz) != 0))))

/*
 * A lane is rejected when an operand is denormal, or when the result is not
 * zero-or-normal.  Both tests are branch-free and accumulate into one mask
 * that is reduced once, after the last lane.
 *
 *   denormal(x)  ((x & ABS) - 1) < MANT, unsigned: zero wraps to all-ones and
 *                so is not flagged, a denormal lands in [0, MANT), and the
 *                smallest normal is MANT + 1.
 *   inf or nan   (r & EXP) == EXP.
 *
 * QEMU_UNINITIALIZED on the scratch register matters: the build uses
 * -ftrivial-auto-var-init=zero, so without it the scratch is zero-filled on
 * entry to every call -- a whole register's worth of stores, paid even when
 * the gate declines and none of it is used.  Every byte is written below
 * before anything reads it.
 */
#define VFP_FAST_GEN(op, sz, HOSTOP, ZEROTERM)                                \
static bool tachyum_vfp_fast_##op##sz(CPUTACHYUMState *env, unsigned dst,     \
                                      unsigned src1, unsigned src2)           \
{                                                                             \
    const unsigned lanes = sizeof(vfp_u##sz##v) / sizeof(uint##sz##_t);       \
    vfp_u##sz##v bad = { 0 };                                                 \
    QEMU_UNINITIALIZED TachyumVectorReg res;                                  \
                                                                              \
    if (!tachyum_vfp_fast_ok(env)) {                                          \
        return false;                                                         \
    }                                                                         \
                                                                              \
    for (unsigned i = 0; i < VRF_SZ##sz; i += lanes) {                        \
        const vfp_f##sz##v fa = vfp_ld##sz(&env->vfpr[src1].f##sz[i]);        \
        const vfp_f##sz##v fb = vfp_ld##sz(&env->vfpr[src2].f##sz[i]);        \
        const vfp_f##sz##v fr = HOSTOP(fa, fb);                               \
        const vfp_u##sz##v ua = vfp_bits##sz(fa);                             \
        const vfp_u##sz##v ub = vfp_bits##sz(fb);                             \
        const vfp_u##sz##v ur = vfp_bits##sz(fr);                             \
                                                                              \
        vfp_st##sz(&res.f##sz[i], fr);                                        \
                                                                              \
        bad |= (vfp_u##sz##v)(((ua & VFP_ABS##sz) - 1) < VFP_MANT##sz);       \
        bad |= (vfp_u##sz##v)(((ub & VFP_ABS##sz) - 1) < VFP_MANT##sz);       \
        bad |= (vfp_u##sz##v)((ur & VFP_EXP##sz) == VFP_EXP##sz);             \
        bad |= (vfp_u##sz##v)(((ur & VFP_ABS##sz) - 1) < VFP_MANT##sz);       \
        bad |= ZEROTERM(sz, ua, ub, ur);                                      \
    }                                                                         \
                                                                              \
    if (unlikely(tachyum_vfp_any_lane(&bad))) {                               \
        return false;                                                         \
    }                                                                         \
    env->vfpr[dst] = res;                                                     \
    return true;                                                              \
}

VFP_FAST_GEN(add, 32, VFP_HOST_ADD, VFP_ZERO_NONE)
VFP_FAST_GEN(add, 64, VFP_HOST_ADD, VFP_ZERO_NONE)
VFP_FAST_GEN(sub, 32, VFP_HOST_SUB, VFP_ZERO_NONE)
VFP_FAST_GEN(sub, 64, VFP_HOST_SUB, VFP_ZERO_NONE)
VFP_FAST_GEN(mul, 32, VFP_HOST_MUL, VFP_ZERO_MUL)
VFP_FAST_GEN(mul, 64, VFP_HOST_MUL, VFP_ZERO_MUL)

/*
 * The default for every op that has no fast path.  GEN_VEC_FP_HELPER2 passes
 * this, the compiler folds the test away, and those helpers keep exactly the
 * code they had.
 */
static inline bool tachyum_vfp_fast_never(CPUTACHYUMState *env, unsigned dst,
                                          unsigned src1, unsigned src2)
{
    return false;
}

#endif /* TARGET_TACHYUM_FP_FAST_H */
