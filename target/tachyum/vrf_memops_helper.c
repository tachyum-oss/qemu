/*
 * Tachyum Vector Register File Memory Operation Helpers for QEMU.
 *
 * Predicate-masked vector load and store helpers (the vld and vst families),
 * split out of vec_helper.c.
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
#include "cpu.h"
#include "accel/tcg/cpu-ldst.h"
#include "accel/tcg/probe.h"
#include "exec/target_page.h"
#include "exec/helper-proto.h"
#include "predicate.h"

/*
 * helper-proto.h above already pulled vrf-memops.h.inc in decl mode (via
 * helper.h).  That include self-cleaned its macros, so re-including it here in
 * body mode is clean and emits the vgthr/vsctr/vstd/vsts/mst helper bodies.
 */
#define GEN_VEC_HELPER_DEFINES
#include "vrf-memops.h.inc"


/*
 * Enforce a masked memory op's alignment requirement on its *base* address,
 * before any element is touched.
 *
 * One base check covers every element: for a contiguous op element i sits at
 * addr + i*step, so addr % step == 0 implies every element is naturally
 * aligned.  The per-element MO_ALIGN_* bits the contiguous helpers used to
 * carry are therefore redundant with it, and are gone.  (The strided helpers
 * keep theirs: they have no aligned variant, so there is nothing a base check
 * would buy them.)
 *
 * Checking the base rather than the elements is also what the *aligned*
 * variants (vlda/vsta, VEC_ALIGN) require and what a per-element MemOp cannot
 * express: the helper walks the predicate, so the first element it touches is
 * not necessarily lane 0 -- and under an all-zero mask it touches none at all,
 * while the alignment requirement still holds.  Hence align_mask arrives from
 * translate time as (aligned ? VEC_ALIGN : element_size) - 1.
 */
static inline void check_base_align(CPUTACHYUMState *env, uint64_t addr,
                                    uint32_t align_mask,
                                    MMUAccessType access_type, uintptr_t ra)
{
    if (unlikely(addr & align_mask)) {
        tachyum_raise_unaligned(env, addr, access_type, ra);
    }
}


/*
 * Probe a contiguous guest range for `type` access, page by page, raising a
 * fault on the first inaccessible page.  Used to make the masked memory ops
 * all-or-nothing: we validate every byte the op will touch before touching any,
 * so a fault leaves the architectural state -- guest memory for a store, the
 * destination register for a load -- unmodified.  Tachyum has no
 * partial-completion semantics.
 */
static inline void probe_vec_range(CPUTACHYUMState *env, uint64_t addr,
                                   uint64_t nbytes, MMUAccessType type,
                                   int mmu_idx, uint64_t ra)
{
    while (nbytes) {
        uint64_t to_page_end = -(addr | TARGET_PAGE_MASK);
        uint64_t chunk = nbytes < to_page_end ? nbytes : to_page_end;
        probe_access(env, addr, chunk, type, mmu_idx, ra);
        addr += chunk;
        nbytes -= chunk;
    }
}

/*
 * Probe a contiguous range and, when it is a single page of plain RAM, hand
 * back the host pointer so the caller can move the lanes directly.
 *
 * Returning a host pointer is what makes the fast path safe as well as quick:
 * probe_access() itself does the work that would otherwise justify going
 * through cpu_ld*_mmu / cpu_st*_mmu per element.  It calls
 * cpu_check_watchpoint() on TLB_WATCHPOINT -- with BP_MEM_READ or BP_MEM_WRITE
 * per `type`, so read and write watchpoints both still fire -- and
 * notdirty_write() on TLB_NOTDIRTY, so
 * a store landing on a page holding translated code still invalidates it.  It
 * returns NULL for MMIO, where the access has to go through the memory API; the
 * caller falls back to the per-element path for that.
 *
 * The range having been probed in full before any element moves is what keeps a
 * masked op all-or-nothing under fault, in every arm.
 *
 * User-mode note: for a store probe_access() tests PAGE_WRITE_ORG, so it
 * succeeds on a code page that QEMU has write-protected without unprotecting
 * it.  A host store then takes SIGSEGV and QEMU's handler runs page_unprotect()
 * and restarts it -- the same mechanism target/arm's SVE host path relies on.
 */
static inline void *probe_vec_host(CPUTACHYUMState *env, uint64_t addr,
                                   uint64_t nbytes, MMUAccessType type,
                                   int mmu_idx, uint64_t ra)
{
    uint64_t to_page_end = -(addr | TARGET_PAGE_MASK);

    if (nbytes <= to_page_end) {
        return probe_access(env, addr, nbytes, type, mmu_idx, ra);
    }
    probe_vec_range(env, addr, nbytes, type, mmu_idx, ra);
    return NULL;
}


/*
 * Masked vector load, split by predication mode and made all-or-nothing under
 * fault.
 *
 * The Tachyum ISA has no partial-completion semantics: a fault mid-vector must
 * leave the destination register unmodified.  Two mechanisms give that here,
 * and which one a helper uses is what decides whether it can go fast:
 *
 *   probed    the contiguous loads probe the whole span they will read before
 *             reading any of it.  A successful probe means no lane can fault,
 *             so the lanes may be deposited straight into env->vfpr[dst], and
 *             when the span is a single page of plain RAM probe_vec_host()
 *             hands back a host pointer to read them through.
 *   scratch   the fallback (MMIO, page-crossing) and the strided loads, which
 *             have no single span to probe, read into a scratch register and
 *             commit to env->vfpr[dst] only once every active element is in;
 *             a fault discards the scratch and never touches the destination.
 *
 * The probe covers the span from the first active lane to the last, inactive
 * lanes in between included -- they are not read, but a contiguous load
 * nominally spans that whole range, so probing it as one page walk is
 * architecturally fine (the same model as ARM SVE's contiguous FAULT_ALL) and
 * far cheaper than one probe per active lane.  It never extends past the last
 * active lane, so a zeroing load's inactive tail costs nothing.
 *
 * The host path is what makes these cheap.  The per-element cpu_ld*_mmu path
 * repeats a TLB lookup, a plugin-callback test and a call for every lane, and
 * the old idiom paid a variable shift of the whole PRED_T -- 128 bits at VLEN
 * 1024 -- per element on top; that shift alone was 16.8% of the equivalent
 * store helper's self time before the stores were rewritten.  Reducing the
 * predicate to 64-bit words once turns the lane walk into a ctz apiece.
 *
 * The predication mode (zeroing vs merging) is decided at translate time, so
 * each helper is branch-free on mode:
 *   _merge  inactive/tail lanes keep the destination's old value
 *   _zero   inactive/tail lanes become 0
 *
 * GEN_VLD_CONTIG covers the contiguous plain (vld) and endian-swapped (vlde)
 * loads; HLDFN is the host-side accessor matching MEMOP's byte order.
 * GEN_VLD_STRIDE covers the strided (vlds) loads, whose element i sits at
 * addr + i * element_size * stride: not contiguous, so no span and no host
 * pointer, but the word-based predicate walk applies unchanged.
 *
 * The contiguous helpers take align_mask and check the base address up front
 * (see check_base_align() above), which is how the aligned vld/vlda variants
 * are told apart -- and doing it before the probe pass lets an aligned
 * variant's alignment fault win over any page fault.  Their element MemOps
 * carry no MO_ALIGN_* of their own.
 *
 * Host loads give up the per-element single-copy atomicity cpu_ld*_mmu gives an
 * unaligned element, deliberately and for the same reason the stores do: it
 * matches target/arm's SVE host path, and a naturally-aligned element -- what
 * the aligned vld variants guarantee and a sane base address gives the rest --
 * is atomic on any host QEMU supports.
 */
#define GEN_VLD_CONTIG(BASE, FLD, LDFN, HLDFN, MEMOP)                          \
    void HELPER(BASE##_merge)(CPUTACHYUMState *env, const uint32_t dst,        \
                              const uint32_t pred, uint64_t addr,              \
                              const uint32_t align_mask)                       \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS], off, len;                                      \
        void *host;                                                            \
                                                                               \
        check_base_align(env, addr, align_mask, MMU_DATA_LOAD, ra);            \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        len = pred_active_span(w, step, &off);                                 \
        if (len == 0)                                                          \
            return;                                                            \
        host = probe_vec_host(env, addr + off, len, MMU_DATA_LOAD, mmu, ra);   \
        if (host) {                                                            \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                env->vfpr[dst].FLD[i] =                                        \
                    HLDFN((char *)host + i * step - off);                      \
        } else {                                                               \
            TachyumVectorReg tmp = env->vfpr[dst];                             \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                tmp.FLD[i] = cpu_##LDFN(env, addr + i * step, oi, ra);         \
            env->vfpr[dst] = tmp;                                              \
        }                                                                      \
    }                                                                          \
    void HELPER(BASE##_zero)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t pred, uint64_t addr,               \
                             const uint32_t align_mask)                        \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS], off, len;                                      \
        void *host;                                                            \
                                                                               \
        check_base_align(env, addr, align_mask, MMU_DATA_LOAD, ra);            \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        len = pred_active_span(w, step, &off);                                 \
        if (len == 0) {                                                        \
            memset(&env->vfpr[dst], 0, sizeof env->vfpr[dst]);                 \
            return;                                                            \
        }                                                                      \
        host = probe_vec_host(env, addr + off, len, MMU_DATA_LOAD, mmu, ra);   \
        if (host) {                                                            \
            /* after the probe: nothing below this can fault */                \
            memset(&env->vfpr[dst], 0, sizeof env->vfpr[dst]);                 \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                env->vfpr[dst].FLD[i] =                                        \
                    HLDFN((char *)host + i * step - off);                      \
        } else {                                                               \
            TachyumVectorReg tmp;                                              \
            memset(&tmp, 0, sizeof tmp);                                       \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                tmp.FLD[i] = cpu_##LDFN(env, addr + i * step, oi, ra);         \
            env->vfpr[dst] = tmp;                                              \
        }                                                                      \
    }

#define GEN_VLD_STRIDE(BASE, FLD, LDFN, MEMOP)                                 \
    void HELPER(BASE##_merge)(CPUTACHYUMState *env, const uint32_t dst,        \
                              const uint32_t pred, uint64_t addr,              \
                              const uint64_t stride)                           \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        MemOpIdx oi = make_memop_idx(MEMOP,                                    \
                                     tachyum_env_mmu_index(env, false));       \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS];                                                \
        TachyumVectorReg tmp = env->vfpr[dst];                                 \
                                                                               \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        PRED_FOREACH_ACTIVE(w, step, i)                                        \
            tmp.FLD[i] = cpu_##LDFN(env, addr + i * step * stride, oi, ra);    \
        env->vfpr[dst] = tmp;                                                  \
    }                                                                          \
    void HELPER(BASE##_zero)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t pred, uint64_t addr,               \
                             const uint64_t stride)                            \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        MemOpIdx oi = make_memop_idx(MEMOP,                                    \
                                     tachyum_env_mmu_index(env, false));       \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS];                                                \
        TachyumVectorReg tmp;                                                  \
                                                                               \
        memset(&tmp, 0, sizeof tmp);                                           \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        PRED_FOREACH_ACTIVE(w, step, i)                                        \
            tmp.FLD[i] = cpu_##LDFN(env, addr + i * step * stride, oi, ra);    \
        env->vfpr[dst] = tmp;                                                  \
    }

GEN_VLD_CONTIG(vld_b,  u8,  ldb_mmu, ldub_p,    MO_UB)
GEN_VLD_CONTIG(vld_h,  u16, ldw_mmu, lduw_le_p, MO_UW)
GEN_VLD_CONTIG(vld_w,  u32, ldl_mmu, ldl_le_p,  MO_UL)
GEN_VLD_CONTIG(vld_l,  u64, ldq_mmu, ldq_le_p,  MO_UQ)

GEN_VLD_CONTIG(vlde_h, u16, ldw_mmu, lduw_be_p, MO_UW | MO_BSWAP)
GEN_VLD_CONTIG(vlde_w, u32, ldl_mmu, ldl_be_p,  MO_UL | MO_BSWAP)
GEN_VLD_CONTIG(vlde_l, u64, ldq_mmu, ldq_be_p,  MO_UQ | MO_BSWAP)

GEN_VLD_STRIDE(vlds_b, u8,  ldb_mmu, MO_UB)
GEN_VLD_STRIDE(vlds_h, u16, ldw_mmu, MO_UW | MO_ALIGN_2)
GEN_VLD_STRIDE(vlds_w, u32, ldl_mmu, MO_UL | MO_ALIGN_4)
GEN_VLD_STRIDE(vlds_l, u64, ldq_mmu, MO_UQ | MO_ALIGN_8)

#undef GEN_VLD_CONTIG
#undef GEN_VLD_STRIDE


/*
 * Masked compacting load (vldd), split by predication mode and made
 * all-or-nothing under fault, like the contiguous loads above.
 *
 * vldd *compacts in the destination*: the source address is positional (element
 * i lives at addr + i*step, advancing every lane), but only active lanes are
 * read, and they are packed densely into the destination -- dst[0], dst[1], ...
 * -- so the destination index advances only on active lanes.  This is the sole
 * difference from GEN_VLD_CONTIG, whose destination index tracks the source
 * position.  In zeroing mode the destination tail past the last packed element
 * is cleared; in merging mode it keeps the destination's old value.
 *
 * Because the source is positional and contiguous, vldd probes and takes the
 * host pointer exactly like GEN_VLD_CONTIG -- only the destination index
 * differs.  PRED_FOREACH_ACTIVE yields the lanes in increasing order, which is
 * the order the packing needs, so `d` just advances alongside it.  Where the
 * probe cannot hand back a host pointer the load falls back to a scratch
 * register committed at the end, so a fault mid-vector leaves the destination
 * unmodified either way.
 *
 * vldd has no aligned variant and (matching its pre-split behavior) enforces no
 * element alignment, so there is no align_mask and its element MemOps carry no
 * MO_ALIGN_*.
 */
#define GEN_VLDD(BASE, FLD, LDFN, HLDFN, MEMOP)                                \
    void HELPER(BASE##_merge)(CPUTACHYUMState *env, const uint32_t dst,        \
                              const uint32_t pred, uint64_t addr)              \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS], off, len;                                      \
        unsigned d = 0;                                                        \
        void *host;                                                            \
                                                                               \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        len = pred_active_span(w, step, &off);                                 \
        if (len == 0)                                                          \
            return;                                                            \
        host = probe_vec_host(env, addr + off, len, MMU_DATA_LOAD, mmu, ra);   \
        if (host) {                                                            \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                env->vfpr[dst].FLD[d++] =                                      \
                    HLDFN((char *)host + i * step - off);                      \
        } else {                                                               \
            TachyumVectorReg tmp = env->vfpr[dst];                             \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                tmp.FLD[d++] = cpu_##LDFN(env, addr + i * step, oi, ra);       \
            env->vfpr[dst] = tmp;                                              \
        }                                                                      \
    }                                                                          \
    void HELPER(BASE##_zero)(CPUTACHYUMState *env, const uint32_t dst,         \
                             const uint32_t pred, uint64_t addr)               \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS], off, len;                                      \
        unsigned d = 0;                                                        \
        void *host;                                                            \
                                                                               \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        len = pred_active_span(w, step, &off);                                 \
        if (len == 0) {                                                        \
            memset(&env->vfpr[dst], 0, sizeof env->vfpr[dst]);                 \
            return;                                                            \
        }                                                                      \
        host = probe_vec_host(env, addr + off, len, MMU_DATA_LOAD, mmu, ra);   \
        if (host) {                                                            \
            /* after the probe: nothing below this can fault */                \
            memset(&env->vfpr[dst], 0, sizeof env->vfpr[dst]);                 \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                env->vfpr[dst].FLD[d++] =                                      \
                    HLDFN((char *)host + i * step - off);                      \
        } else {                                                               \
            TachyumVectorReg tmp;                                              \
            memset(&tmp, 0, sizeof tmp);                                       \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                tmp.FLD[d++] = cpu_##LDFN(env, addr + i * step, oi, ra);       \
            env->vfpr[dst] = tmp;                                              \
        }                                                                      \
    }

/*
 * MO_TE* (target-endian), matching the byte order the old cpu_ld*_data
 * accessors gave: a guest memory load must follow the target's endianness, not
 * the host's.  On Tachyum (little-endian) this is identical to a plain MO_U* on
 * a little-endian host, but MO_TE* keeps it correct on a big-endian host too --
 * as does the matching _le_p host accessor, which byte-swaps or not according
 * to the *host*.
 */
GEN_VLDD(vldd_b, u8,  ldb_mmu, ldub_p,    MO_UB)
GEN_VLDD(vldd_h, u16, ldw_mmu, lduw_le_p, MO_TEUW)
GEN_VLDD(vldd_w, u32, ldl_mmu, ldl_le_p,  MO_TEUL)
GEN_VLDD(vldd_l, u64, ldq_mmu, ldq_le_p,  MO_TEUQ)

#undef GEN_VLDD


/*
 * Masked contiguous vector store, split by predication mode and made
 * all-or-nothing under fault.  Stores cannot use the load's scratch trick
 * (memory is the architectural state), so each helper probes every location it
 * will write before committing any store.  Both modes write a bounded
 * contiguous span, so one page-walking probe of that span covers every lane:
 *
 *   _merge  writes only active lanes; probes the span between the first and
 *           the last of them (pred_active_span()).  Inactive lanes between the
 *           two are not written, yet the probe covers them anyway: a
 *           contiguous store nominally spans that whole range, so probing it
 *           as one page walk is architecturally fine -- the same model as ARM
 *           SVE's contiguous FAULT_ALL -- and far cheaper than one probe per
 *           active lane.
 *   _zero   writes active lanes plus zeros for inactive/tail lanes across the
 *           full vector, i.e. a contiguous run; probes the whole run
 *
 * When that probe yields a host pointer -- one page, plain RAM, which is the
 * overwhelmingly common case -- the lanes are written straight to it.  That is
 * what makes these cheap: the per-element cpu_st*_mmu path repeats a TLB
 * lookup, a plugin-callback test and a call for every lane, and it dominated
 * this port's integer vector profile (helper_vst_{l,w,b}_merge at 17.2/15.3/
 * 6.5%, plus ~22% more beneath them in do_st*_mmu and cpu_mmu_lookup).  See
 * probe_vec_host() above for why the fast path is safe.  MMIO and
 * page-crossing stores keep the per-element path.
 *
 * Host stores give up the per-element single-copy atomicity that cpu_st*_mmu
 * provides for an unaligned element.  That is deliberate and matches upstream:
 * target/arm's SVE host path does the same, and a naturally-aligned element --
 * what the aligned vst variants guarantee, and what a sane base address gives
 * the rest -- is atomic on any host QEMU supports.
 *
 * GEN_VST_CONTIG covers the plain (vst) and endian-swapped (vste, via
 * MO_BSWAP) stores; HSTFN is the host-side accessor matching MEMOP's byte
 * order.  Like the loads, they check the base address against align_mask up
 * front -- before the probe pass, so an aligned variant's alignment fault wins
 * over any page fault -- and their element MemOps carry no MO_ALIGN_* of their
 * own.
 */
#define GEN_VST_CONTIG(BASE, FLD, STFN, HSTFN, MEMOP)                          \
    void HELPER(BASE##_merge)(CPUTACHYUMState *env, const uint32_t src,        \
                              const uint32_t pred, uint64_t addr,              \
                              const uint32_t align_mask)                       \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS], off, len;                                      \
        void *host;                                                            \
                                                                               \
        check_base_align(env, addr, align_mask, MMU_DATA_STORE, ra);           \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        /* One probe covers every lane: every written byte lies in the         \
         * contiguous span from the first active lane to the last. */          \
        len = pred_active_span(w, step, &off);                                 \
        if (len == 0)                                                          \
            return;                                                            \
        host = probe_vec_host(env, addr + off, len,                            \
                              MMU_DATA_STORE, mmu, ra);                        \
        if (host) {                                                            \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                HSTFN((char *)host + i * step - off,                           \
                      env->vfpr[src].FLD[i]);                                  \
        } else {                                                               \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                cpu_##STFN(env, addr + i * step,                               \
                           env->vfpr[src].FLD[i], oi, ra);                     \
        }                                                                      \
    }                                                                          \
    void HELPER(BASE##_zero)(CPUTACHYUMState *env, const uint32_t src,         \
                             const uint32_t pred, uint64_t addr,               \
                             const uint32_t align_mask)                        \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS];                                                \
        void *host;                                                            \
        /* zero-fill the tail across the runtime vector width, not the         \
         * compile-time register size -- otherwise a VLEN<1024 store would     \
         * zero (and probe) guest memory past the vector.  vec_size is a       \
         * multiple of step, so n*step == vec_size bytes exactly. */           \
        const unsigned n = env->vec_size / step;                               \
                                                                               \
        check_base_align(env, addr, align_mask, MMU_DATA_STORE, ra);           \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        /* Every lane is written here, active or not, so the whole vector is   \
         * one contiguous run: no span to compute. */                          \
        host = probe_vec_host(env, addr, (uint64_t)n * step,                   \
                              MMU_DATA_STORE, mmu, ra);                        \
        if (host) {                                                            \
            for (unsigned i = 0; i < n; i++)                                   \
                HSTFN((char *)host + i * step,                                 \
                      pred_word_test(w, step, i) ? env->vfpr[src].FLD[i] : 0); \
        } else {                                                               \
            for (unsigned i = 0; i < n; i++)                                   \
                cpu_##STFN(env, addr + (uint64_t)i * step,                     \
                           pred_word_test(w, step, i)                          \
                               ? env->vfpr[src].FLD[i] : 0, oi, ra);           \
        }                                                                      \
    }

GEN_VST_CONTIG(vst_b,  u8,  stb_mmu, stb_p,    MO_UB)
GEN_VST_CONTIG(vst_h,  u16, stw_mmu, stw_le_p, MO_UW)
GEN_VST_CONTIG(vst_w,  u32, stl_mmu, stl_le_p, MO_UL)
GEN_VST_CONTIG(vst_l,  u64, stq_mmu, stq_le_p, MO_UQ)

GEN_VST_CONTIG(vste_h, u16, stw_mmu, stw_be_p, MO_UW | MO_BSWAP)
GEN_VST_CONTIG(vste_w, u32, stl_mmu, stl_be_p, MO_UL | MO_BSWAP)
GEN_VST_CONTIG(vste_l, u64, stq_mmu, stq_be_p, MO_UQ | MO_BSWAP)

#undef GEN_VST_CONTIG


/*
 * Masked compacting store (vstd), the store-side dual of GEN_VLDD: the source
 * lanes are positional, the *destination addresses* are packed.  Active lane i
 * goes to addr + d*step with d advancing only on active lanes, so the run of
 * memory written starts at addr and is as long as there are active lanes --
 * pred_active_count(), where the contiguous stores take pred_active_span().
 *
 * That run is contiguous in both modes, so one page-walking probe of it covers
 * every lane and makes the store all-or-nothing, and where the probe hands back
 * a host pointer the lanes go straight to it -- exactly GEN_VST_CONTIG's shape:
 *
 *   _merge  writes the active lanes only, i.e. count*step bytes at addr
 *   _zero   writes those and then zero-fills to a full vector's worth, i.e.
 *           vec_size bytes at addr, whatever the mask is
 *
 * The zeroing tail is bounded by the runtime vector width, not the compile-time
 * register size, for the same reason GEN_VST_CONTIG's is: at VLEN < 1024 the
 * difference is guest memory past the vector.
 *
 * p0 and m0 never arrive here -- translate_VSTD() emits the full-vector chunk
 * copy for p0 (with every lane active the compaction is the identity, so vstd
 * *is* vst) and a single element-0 store for m0, which is neither of these two
 * modes (store_zeroes_inactive(); see issue #406).  So, unlike the pre-split
 * helper, the mask walk here cannot be reached with predr[p0]'s all-ones
 * standing in for a real predicate.
 *
 * Like vldd, vstd has no aligned variant and enforces no element alignment, so
 * there is no align_mask and the element MemOps carry no MO_ALIGN_*.
 */
#define GEN_VSTD(BASE, FLD, STFN, HSTFN, MEMOP)                                \
    void HELPER(BASE##_merge)(CPUTACHYUMState *env, const uint32_t src,        \
                              const uint32_t pred, uint64_t addr)              \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS];                                                \
        unsigned d = 0, n;                                                     \
        void *host;                                                            \
                                                                               \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        n = pred_active_count(w);                                              \
        if (n == 0)                                                            \
            return;                                                            \
        host = probe_vec_host(env, addr, (uint64_t)n * step,                   \
                              MMU_DATA_STORE, mmu, ra);                        \
        if (host) {                                                            \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                HSTFN((char *)host + d++ * step, env->vfpr[src].FLD[i]);       \
        } else {                                                               \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                cpu_##STFN(env, addr + (uint64_t)d++ * step,                   \
                           env->vfpr[src].FLD[i], oi, ra);                     \
        }                                                                      \
    }                                                                          \
    void HELPER(BASE##_zero)(CPUTACHYUMState *env, const uint32_t src,         \
                             const uint32_t pred, uint64_t addr)               \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        const unsigned n = env->vec_size / step;                               \
        uint64_t w[PRED_WORDS];                                                \
        unsigned d = 0;                                                        \
        void *host;                                                            \
                                                                               \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        host = probe_vec_host(env, addr, (uint64_t)n * step,                   \
                              MMU_DATA_STORE, mmu, ra);                        \
        if (host) {                                                            \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                HSTFN((char *)host + d++ * step, env->vfpr[src].FLD[i]);       \
            while (d < n)                                                      \
                HSTFN((char *)host + d++ * step, 0);                           \
        } else {                                                               \
            PRED_FOREACH_ACTIVE(w, step, i)                                    \
                cpu_##STFN(env, addr + (uint64_t)d++ * step,                   \
                           env->vfpr[src].FLD[i], oi, ra);                     \
            while (d < n)                                                      \
                cpu_##STFN(env, addr + (uint64_t)d++ * step, 0, oi, ra);       \
        }                                                                      \
    }

/* MO_TE*, matching the byte order the cpu_st*_data accessors this replaces
 * gave -- see the note on GEN_VLDD's invocations above. */
GEN_VSTD(vstd_b, u8,  stb_mmu, stb_p,    MO_UB)
GEN_VSTD(vstd_h, u16, stw_mmu, stw_le_p, MO_TEUW)
GEN_VSTD(vstd_w, u32, stl_mmu, stl_le_p, MO_TEUL)
GEN_VSTD(vstd_l, u64, stq_mmu, stq_le_p, MO_TEUQ)

#undef GEN_VSTD


/*
 * Masked strided store (vsts), the store-side dual of GEN_VLD_STRIDE: element i
 * goes to addr + i * step * stride, with a signed element stride.
 *
 * There is no span to probe here -- the lanes are scattered by the stride, and
 * a stride of 0 or a negative one is legal -- so all-or-nothing costs a probe
 * pass of its own: every location the store will write is validated first, in
 * the order it will be written, and only then does the store pass run.  Two
 * walks of the predicate rather than one, which is the price of the ISA's
 * no-partial-completion rule for an op whose addresses do not form a range.
 *
 * A probe cannot hand back a host pointer to write through the way the
 * contiguous stores do: the lanes are not one region, so the store pass stays
 * on cpu_st*_mmu.  What it does buy beyond fault atomicity is a warm TLB entry
 * per lane, so the second walk hits the fast path.
 *
 * Alignment: the strided *loads* have always enforced the element's natural
 * alignment (MO_ALIGN_2/4/8 on their element MemOps); the strided stores went
 * through cpu_st*_data, which is MO_UNALN, and enforced none.  Normalizing the
 * store onto its load's rule is the last piece of the alignment cleanup the
 * contiguous families got.  It is done as one check of the *base* address
 * rather than per element -- element i sits at addr + i*step*stride and
 * step*stride is a multiple of step, so every element is naturally aligned iff
 * the base is -- which is also what keeps it all-or-nothing: the alignment
 * fault is raised before the probe pass, so it cannot arrive after some lane
 * has already been stored.  The element MemOps therefore carry no MO_ALIGN_*.
 *
 * p0 and m0 are handled inline by translate_VSTS() and never reach here, so
 * "inactive" is unambiguously "write 0" (zeroing) or "leave alone" (merging).
 */
#define GEN_VST_STRIDE(BASE, FLD, STFN, MEMOP)                                 \
    void HELPER(BASE##_merge)(CPUTACHYUMState *env, const uint32_t src,        \
                              const uint32_t pred, uint64_t addr,              \
                              const uint64_t stride)                           \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        uint64_t w[PRED_WORDS];                                                \
                                                                               \
        check_base_align(env, addr, step - 1, MMU_DATA_STORE, ra);             \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        PRED_FOREACH_ACTIVE(w, step, i)                                        \
            probe_vec_range(env, addr + i * step * stride, step,               \
                            MMU_DATA_STORE, mmu, ra);                          \
        PRED_FOREACH_ACTIVE(w, step, i)                                        \
            cpu_##STFN(env, addr + i * step * stride,                          \
                       env->vfpr[src].FLD[i], oi, ra);                         \
    }                                                                          \
    void HELPER(BASE##_zero)(CPUTACHYUMState *env, const uint32_t src,         \
                             const uint32_t pred, uint64_t addr,               \
                             const uint64_t stride)                            \
    {                                                                          \
        uint64_t ra = GETPC();                                                 \
        int mmu = tachyum_env_mmu_index(env, false);                           \
        MemOpIdx oi = make_memop_idx(MEMOP, mmu);                              \
        const unsigned step = sizeof(env->vfpr[0].FLD[0]);                     \
        /* every lane's address is written, active or not, so the probe and    \
         * the store both run over the runtime lane count */                   \
        const unsigned n = env->vec_size / step;                               \
        uint64_t w[PRED_WORDS];                                                \
                                                                               \
        check_base_align(env, addr, step - 1, MMU_DATA_STORE, ra);             \
        pred_to_words(clamp_pred_to_vec_size(env->predr[pred & PRED_mask],     \
                                             env->vec_size), step, w);         \
        for (unsigned i = 0; i < n; i++)                                       \
            probe_vec_range(env, addr + i * step * stride, step,               \
                            MMU_DATA_STORE, mmu, ra);                          \
        for (unsigned i = 0; i < n; i++)                                       \
            cpu_##STFN(env, addr + i * step * stride,                          \
                       pred_word_test(w, step, i)                              \
                           ? env->vfpr[src].FLD[i] : 0, oi, ra);               \
    }

GEN_VST_STRIDE(vsts_b, u8,  stb_mmu, MO_UB)
GEN_VST_STRIDE(vsts_h, u16, stw_mmu, MO_TEUW)
GEN_VST_STRIDE(vsts_w, u32, stl_mmu, MO_TEUL)
GEN_VST_STRIDE(vsts_l, u64, stq_mmu, MO_TEUQ)

#undef GEN_VST_STRIDE


/*
 * Probe the region a matrix store (mst/msttrans) is about to write, so that a
 * fault leaves guest memory untouched rather than part-written.
 *
 * The store itself is inline TCG -- translate_VST_matrix() walks the geometry at
 * translation time, where every element index and predicate bit position is a
 * constant -- but the region it covers is not something the generated code can
 * pre-validate cheaply, so the walk is done once here and the stores follow
 * behind it.  Nothing between the probe and the stores can invalidate the TLB
 * entries it filled, so no element can fault afterwards.
 *
 * Geometry: `rows` rows of `row_bytes` contiguous bytes, row y based at
 * addr + y*pitch (pitch is the guest's row-stride register, so rows may
 * overlap, be spaced apart, or run backwards -- none of which matters to a
 * per-row probe).  Element x of row y is the vector element
 *
 *     idx = transposed ? y + x*rows : x + y*cols
 *
 * whose predicate bit sits at idx*elem_sz, predr[] being byte-granular.  The
 * transposed walk is why this cannot just test consecutive predicate bits: it
 * visits the register in a permuted order (see matrix_pred_walk_init()).
 *
 * How much of a row is probed follows the store's own rule:
 *
 *   zeroing (p1..p7) and p0   every location is written, so the whole row is
 *                             probed, mask or no mask
 *   merging (m1..m7)          only active lanes are written; probe the span
 *                             from the first active element of the row to the
 *                             last, and skip a row with none -- the same
 *                             first-to-last model GEN_VST_CONTIG uses, so an
 *                             inactive lane between two active ones is covered
 *                             but a fully inactive row costs nothing
 *
 * Rows are walked in increasing y and elements in increasing x, the order the
 * store loop uses, so a fault reports the address the store itself would have
 * -- exactly so under p0 and zeroing, where the probed set is the written set,
 * and up to an inactive lane inside a merging row's span, which is the same
 * approximation GEN_VST_CONTIG's span probe already makes.
 *
 * m0 never arrives here: it stores element 0 and nothing else, a single access
 * that is atomic on its own, and translate_VST_matrix() returns before emitting
 * the call.
 *
 * cfg packs the translate-time geometry: element size in bytes, row size in
 * bytes, and the transposed flag.
 */
void HELPER(mst_probe)(CPUTACHYUMState *env, uint64_t addr, uint64_t pitch,
                       uint32_t pred, uint32_t cfg)
{
    uint64_t ra = GETPC();
    int mmu = tachyum_env_mmu_index(env, false);
    const unsigned elem_sz = cfg & 0xff;
    const unsigned row_bytes = (cfg >> 8) & 0xff;
    const bool transposed = (cfg >> 16) & 1;
    const unsigned rows = env->vec_size / row_bytes;
    const unsigned cols = row_bytes / elem_sz;
    const bool merge = is_merge_mode(pred);
    PRED_T mask = 0;

    if (merge) {
        mask = clamp_pred_to_vec_size(env->predr[pred & PRED_mask],
                                      env->vec_size);
    }

    for (unsigned y = 0; y < rows; y++, addr += pitch) {
        int first = -1, last = -1;

        if (!merge) {
            probe_vec_range(env, addr, row_bytes, MMU_DATA_STORE, mmu, ra);
            continue;
        }
        for (unsigned x = 0; x < cols; x++) {
            unsigned idx = transposed ? y + x * rows : x + y * cols;

            if (mask & ((PRED_T)1 << (idx * elem_sz))) {
                if (first < 0) {
                    first = x;
                }
                last = x;
            }
        }
        if (first >= 0) {
            probe_vec_range(env, addr + (uint64_t)first * elem_sz,
                            (uint64_t)(last - first + 1) * elem_sz,
                            MMU_DATA_STORE, mmu, ra);
        }
    }
}
