/*
 * Tachyum Atomic Emulation Helpers for QEMU.
 *
 * Copyright (c) 2020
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
#include "qemu/main-loop.h"
#include "accel/tcg/cpu-ldst.h"
#include "accel/tcg/probe.h"
#include "exec/helper-proto.h"
#include "qemu/atomic128.h"
#include "tcg/tcg.h"
#include "fpu/softfloat.h"

#include <stdio.h>

void HELPER(paired_cmpxchg64)(CPUTACHYUMState *env, uint64_t addr,
    uint64_t new_lo_regno, uint64_t new_hi_regno, uint64_t cmp_lo, uint64_t cmp_hi)
{
    Int128 oldv, cmpv, newv;
    uintptr_t ra = GETPC();
    MemOpIdx oi;

    assert(HAVE_CMPXCHG128);

    oi = make_memop_idx(MO_LEUQ | MO_ALIGN_16, tachyum_env_mmu_index(env, false));
    cmpv = int128_make128(cmp_lo, cmp_hi);
    newv = int128_make128(env->gpr[new_lo_regno], env->gpr[new_hi_regno]);
    oldv = cpu_atomic_cmpxchgo_le_mmu(env, addr, cmpv, newv, oi, ra);
    env->gpr[new_lo_regno] = int128_getlo(oldv);
    env->gpr[new_hi_regno] = int128_gethi(oldv);
}

/*
 * Vector 128-bit atomic compare-and-exchange (caxx): compare the 128-bit
 * memory operand against {cmp_lo, cmp_hi}; on a match store {new_lo, new_hi}.
 * The previous 128-bit memory contents are *returned* (not written to any
 * register file).  caxx's destination Xd is a vector register — supplying the
 * comparand on input and receiving the old value on output — so the caller
 * passes Xd's contents as the comparand and writes the returned old value into
 * vfpr[Xd]; the new value comes from vfpr[Xb].  Unlike paired_cmpxchg64, whose
 * GPR callers want the comparand/new value in gpr[] and the old value deposited
 * back there, this variant must not touch any register file itself (issue
 * #397).
 */
Int128 HELPER(paired_cmpxchg128)(CPUTACHYUMState *env, uint64_t addr,
    uint64_t cmp_lo, uint64_t cmp_hi, uint64_t new_lo, uint64_t new_hi)
{
    Int128 oldv, cmpv, newv;
    uintptr_t ra = GETPC();
    MemOpIdx oi;

    assert(HAVE_CMPXCHG128);

    oi = make_memop_idx(MO_LEUQ | MO_ALIGN_16, tachyum_env_mmu_index(env, false));
    cmpv = int128_make128(cmp_lo, cmp_hi);
    newv = int128_make128(new_lo, new_hi);
    oldv = cpu_atomic_cmpxchgo_le_mmu(env, addr, cmpv, newv, oi, ra);
    return oldv;
}

/*
 * Atomic 128-bit exchange: store the {new_lo, new_hi} pair to memory and write
 * the previous 128-bit memory contents into the gpr[dst_lo_regno:dst_hi_regno]
 * pair. xchg is unconditional (not RMW on the destination pair), so unlike
 * paired_cmpxchg64 the caller supplies no comparand — this helper obtains the
 * old value itself.
 */
void HELPER(paired_xchg64)(CPUTACHYUMState *env, uint64_t addr,
    uint64_t new_lo, uint64_t new_hi, uint64_t dst_lo_regno, uint64_t dst_hi_regno)
{
    Int128 oldv, newv, cmpv;
    uintptr_t ra = GETPC();
    int mem_idx = tachyum_env_mmu_index(env, false);
    MemOpIdx oi = make_memop_idx(MO_LEUQ | MO_ALIGN_16, mem_idx);
    MemOpIdx oi8 = make_memop_idx(MO_LEUQ, mem_idx);

    assert(HAVE_CMPXCHG128);

    newv = int128_make128(new_lo, new_hi);
    /*
     * xchg must be atomic, but no host primitive performs a 128-bit atomic
     * exchange (only cmpxchg — even x86-64 has cmpxchg16b but no 128-bit
     * xchg), so emulate it with a cmpxchg retry loop rather than a
     * non-atomic load+store: reload the current 128-bit value as the
     * comparand each iteration (a torn read just makes the cmpxchg miss and
     * retry).
     */
    do {
        uint64_t lo = cpu_ldq_mmu(env, addr, oi8, ra);
        uint64_t hi = cpu_ldq_mmu(env, addr + 8, oi8, ra);
        cmpv = int128_make128(lo, hi);
        oldv = cpu_atomic_cmpxchgo_le_mmu(env, addr, cmpv, newv, oi, ra);
    } while (!int128_eq(oldv, cmpv));
    env->gpr[dst_lo_regno] = int128_getlo(oldv);
    env->gpr[dst_hi_regno] = int128_gethi(oldv);
}

/*
 * Vector 128-bit atomic exchange (xchgx): store the {new_lo, new_hi} pair to
 * memory and *return* the previous 128-bit memory contents.  xchgx's
 * destination Xd is a vector register, so the caller writes the returned old
 * value into vfpr[Xd]; unlike paired_xchg64 above — whose GPR caller (xchgl.p)
 * wants the old value deposited into gpr[] — this variant must not touch any
 * register file itself (issue #394).
 */
Int128 HELPER(paired_xchg128)(CPUTACHYUMState *env, uint64_t addr,
    uint64_t new_lo, uint64_t new_hi)
{
    Int128 oldv, newv, cmpv;
    uintptr_t ra = GETPC();
    int mem_idx = tachyum_env_mmu_index(env, false);
    MemOpIdx oi = make_memop_idx(MO_LEUQ | MO_ALIGN_16, mem_idx);
    MemOpIdx oi8 = make_memop_idx(MO_LEUQ, mem_idx);

    assert(HAVE_CMPXCHG128);

    newv = int128_make128(new_lo, new_hi);
    /* Atomic exchange via a cmpxchg retry loop, as paired_xchg64. */
    do {
        uint64_t lo = cpu_ldq_mmu(env, addr, oi8, ra);
        uint64_t hi = cpu_ldq_mmu(env, addr + 8, oi8, ra);
        cmpv = int128_make128(lo, hi);
        oldv = cpu_atomic_cmpxchgo_le_mmu(env, addr, cmpv, newv, oi, ra);
    } while (!int128_eq(oldv, cmpv));
    return oldv;
}

#if defined(CONFIG_ATOMIC128)
void HELPER(paired_lld64)(CPUTACHYUMState *env, uint64_t addr, uint64_t lo_regno, uint64_t hi_regno)
{
    uintptr_t ra = GETPC();

    MemOpIdx oi;
    Int128 oldv;
    oi = make_memop_idx(MO_LEUQ | MO_ALIGN_16, tachyum_env_mmu_index(env, false));
    oldv = cpu_ld16_mmu(env, addr, oi, ra);
    env->gpr[lo_regno] = int128_getlo(oldv);
    env->gpr[hi_regno] = int128_gethi(oldv);
    env->atomic.addr = addr;
    env->atomic.val = env->gpr[lo_regno];
    env->atomic.val128 = env->gpr[hi_regno];
}

/*
 * Vector 128-bit load-linked (lldx/lldax): atomically load the 128-bit memory
 * operand, seed the LL/SC reservation (env->atomic.*) so a later stcx can
 * validate it, and *return* the loaded value.  lldx's destination Xd is a
 * vector register, so the caller writes the returned value into vfpr[Xd]; this
 * variant must not touch gpr[] (issue #397).  paired_lld64 stays for its
 * genuine GPR caller (lldl.p).
 */
Int128 HELPER(paired_lld128)(CPUTACHYUMState *env, uint64_t addr)
{
    uintptr_t ra = GETPC();
    MemOpIdx oi;
    Int128 oldv;

    oi = make_memop_idx(MO_LEUQ | MO_ALIGN_16, tachyum_env_mmu_index(env, false));
    oldv = cpu_ld16_mmu(env, addr, oi, ra);
    env->atomic.addr = addr;
    env->atomic.val = int128_getlo(oldv);
    env->atomic.val128 = int128_gethi(oldv);
    return oldv;
}
#endif /* CONFIG_ATOMIC128 */

uint64_t HELPER(paired_stc64)(CPUTACHYUMState *env, uint64_t addr, uint64_t new_lo, uint64_t new_hi)
{
    Int128 oldv, cmpv, newv;
    uintptr_t ra = GETPC();
    MemOpIdx oi;
    bool success;

    assert(HAVE_CMPXCHG128);

    oi = make_memop_idx(MO_LEUQ | MO_ALIGN_16, tachyum_env_mmu_index(env, false));
    cmpv = int128_make128(env->atomic.val, env->atomic.val128);
    newv = int128_make128(new_lo, new_hi);
    oldv = cpu_atomic_cmpxchgo_le_mmu(env, addr, cmpv, newv, oi, ra);
    success = int128_eq(oldv, cmpv);

    return !success;
}

/*
 * A store-conditional whose reservation does not match completes as a failure
 * without storing anything -- but it still performs the store's address checks
 * (issue #446).  translate.c's early-out for the mismatch case does no memory
 * access at all, so this helper supplies the checks the skipped store would
 * have made: the natural-alignment check the MO_ALIGN_* memop carries, then a
 * store-intent MMU lookup.
 *
 * Two things say the failed stc still faults.  The reservation is tracked by
 * *physical* address (that is how the hardware and the gdb simulator match it
 * against a cache line), so translation has to happen before the comparison can
 * even be made -- a fault in that translation cannot be conditional on the
 * comparison's outcome.  And the gdb sim's stc/strc executor
 * (sim/tachyum/exec-fns.h, GEN_STC_EXECFN) does exactly that ordering:
 * _CHK_ALIGN then GET_PA_SCAL(..., WRITE_ACCESS) unconditionally, and only then
 * the lock check that decides success.  The ISA's per-instruction exception
 * list for the stc and strc families (isa-gen input/yaml/isa_inst_master.yml)
 * likewise names F_UNALGN_D, F_PAGE_D, F_RIGHTS_D and F_DIRTY_D with no
 * outcome qualifier.  RISC-V reached the same conclusion for its own SC in
 * f5ab17c3e1, which is where the shape of this helper comes from.
 *
 * The cmpxchg on the reservation-*match* path needs none of this: it is a real
 * store-intent access and raises these faults by itself.
 */
void HELPER(stc_probe_write)(CPUTACHYUMState *env, uint64_t addr, uint64_t size)
{
    uintptr_t ra = GETPC();

    if (unlikely(addr & (size - 1))) {
        tachyum_raise_unaligned(env, addr, MMU_DATA_STORE, ra);
    }
    probe_write(env, addr, size, tachyum_env_mmu_index(env, false), ra);
}

/*
 * FP atomic read-modify-write: af{add,sub,min,max} over bf16 / f32 / f64
 * (issue #317).
 *
 * TCG has no native float-atomic fetch-op, so each is a compare-and-swap
 * retry loop here in C that computes the float op (via softfloat) on the
 * value currently in memory, mirroring the cmpxchg-loop precedent the
 * integer atomics use for ops without a native TCG primitive (e.g. anand).
 *
 * The _a / _r / _ar memory-model variants are realised as TCG barriers
 * emitted around the helper call in translate.c, exactly as for the integer
 * atomics, so these helpers only implement the plain RMW.
 *
 * Semantics (matching the integer atomic conventions; afsub is mem - val,
 * like the integer asub):
 *   afadd: mem' = mem + val          afsub: mem' = mem - val
 *   afmin: mem' = (mem < val) ? mem : val
 *   afmax: mem' = (mem > val) ? mem : val
 * afmin/afmax have no numeric/non-numeric split in the ISA; they are pinned
 * to this simple comparison-select rule, using the quiet ordered compare:
 * when either operand is NaN the compare is false, so the second operand
 * (val) is returned, and quiet NaNs do not raise Invalid.
 *
 * The pre-op in-memory value is returned (zero-extended); the result-
 * returning *x forms write it to RD, the no-result forms discard it.  FPSR
 * sticky flags accumulate via softfloat; FP traps are not raised mid-RMW.
 */
enum { AFOP_ADD, AFOP_SUB, AFOP_MIN, AFOP_MAX };

#define GEN_AF_RMW(TY, CT, MEMCT, LDFN, CMPXCHG, MOSZ, ADDFN, SUBFN, LTQFN)   \
    static CT af_step_##TY(CPUTACHYUMState *env, CT a, CT b, int op)          \
    {                                                                         \
        switch (op) {                                                         \
        case AFOP_ADD: return ADDFN(a, b, &env->fp_status);                     \
        case AFOP_SUB: return SUBFN(a, b, &env->fp_status);                     \
        case AFOP_MIN: return LTQFN(a, b, &env->fp_status) ? a : b;             \
        case AFOP_MAX: return LTQFN(b, a, &env->fp_status) ? a : b;             \
        }                                                                     \
        g_assert_not_reached();                                               \
    }                                                                         \
    static uint64_t af_rmw_##TY(CPUTACHYUMState *env, uint64_t addr,          \
                                uint64_t val, int op, uintptr_t ra)           \
    {                                                                         \
        MemOpIdx oi = make_memop_idx(MOSZ | MO_ALIGN,                         \
                                     tachyum_env_mmu_index(env, false));      \
        CT b = (CT)val;                                                       \
        CT old = (CT)LDFN(env, addr, oi, ra);                                 \
        for (;;) {                                                            \
            CT nv = af_step_##TY(env, old, b, op);                            \
            MEMCT got = CMPXCHG(env, addr, old, nv, oi, ra);                  \
            if ((CT)got == old) {                                             \
                return old;                                                   \
            }                                                                 \
            old = (CT)got;                                                    \
        }                                                                     \
    }

GEN_AF_RMW(bf, uint16_t, uint32_t, cpu_ldw_mmu, cpu_atomic_cmpxchgw_le_mmu,
           MO_LEUW, bfloat16_add, bfloat16_sub, bfloat16_lt_quiet)
GEN_AF_RMW(f, uint32_t, uint32_t, cpu_ldl_mmu, cpu_atomic_cmpxchgl_le_mmu,
           MO_LEUL, float32_add, float32_sub, float32_lt_quiet)
GEN_AF_RMW(d, uint64_t, uint64_t, cpu_ldq_mmu, cpu_atomic_cmpxchgq_le_mmu,
           MO_LEUQ, float64_add, float64_sub, float64_lt_quiet)

#define GEN_AF_HELPERS(TY)                                                    \
    uint64_t HELPER(afadd_##TY)(CPUTACHYUMState *env, uint64_t addr,          \
                                uint64_t val)                                 \
    { return af_rmw_##TY(env, addr, val, AFOP_ADD, GETPC()); }                  \
    uint64_t HELPER(afsub_##TY)(CPUTACHYUMState *env, uint64_t addr,          \
                                uint64_t val)                                 \
    { return af_rmw_##TY(env, addr, val, AFOP_SUB, GETPC()); }                  \
    uint64_t HELPER(afmin_##TY)(CPUTACHYUMState *env, uint64_t addr,          \
                                uint64_t val)                                 \
    { return af_rmw_##TY(env, addr, val, AFOP_MIN, GETPC()); }                  \
    uint64_t HELPER(afmax_##TY)(CPUTACHYUMState *env, uint64_t addr,          \
                                uint64_t val)                                 \
    { return af_rmw_##TY(env, addr, val, AFOP_MAX, GETPC()); }

GEN_AF_HELPERS(bf)
GEN_AF_HELPERS(f)
GEN_AF_HELPERS(d)
