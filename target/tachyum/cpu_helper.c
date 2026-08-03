/*
 * TACHYUM emulation helpers for qemu.
 *
 * Copyright (c) 2019 Tachyum, Inc.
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
#include "qemu/qemu-print.h"
#include "cpu.h"
#include "exec/cputlb.h"
#include "exec/target_page.h"
#include "exec/watchpoint.h"
#include "exec/helper-proto.h"
#include "exec/helper-gen.h"
#include "tcg/tcg-op.h"
#include "trace.h"

#ifdef CONFIG_USER_ONLY
#include "user/cpu_loop.h"
#endif

#if !defined(CONFIG_USER_ONLY)
#include "system/runstate.h"
#include "hw/tachy/tachy_timer.h"
#include "hw/tachy/tachy_tic.h"
#include "hw/tachy/tachy_ipi.h"
#include "hw/tachy/tachy_mcrgen.h"
#include "hw/tachy/tachy_pmu.h"
#include "hw/tachy/tachy_tile_uart.h"
#include "hw/tachy/tachy_wdt.h"
#endif

/* TODO: XO only is possible but not used */

/*
 * Exception backup set.
 *
 * xESR has no X-nested counterpart -- there is one per privilege level, not
 * one per backup set -- so both the plain and the X entry of a level name the
 * same register.
 */
const struct TachyumExcBSet excbset[] = {
[EXCBSET_KERN]      = { CSR_KCSR,  CSR_KDCSR,  CSR_KIVT,  CSR_KIP,  CSR_KISR,  CSR_KIFA,  CSR_KESR },
[EXCBSET_KERNX]     = { CSR_KXCSR, CSR_KXDCSR, CSR_KIVT,  CSR_KXIP, CSR_KXISR, CSR_KXIFA, CSR_KESR },
[EXCBSET_HYPV]      = { CSR_HCSR,  CSR_HDCSR,  CSR_HIVT,  CSR_HIP,  CSR_HISR,  CSR_HIFA,  CSR_HESR },
[EXCBSET_HYPVX]     = { CSR_HXCSR, CSR_HXDCSR, CSR_HIVT,  CSR_HXIP, CSR_HXISR, CSR_HXIFA, CSR_HESR },
[EXCBSET_HYPVT]     = { CSR_HCSR,  CSR_HDCSR,  CSR_HKIVT, CSR_HIP,  CSR_HISR,  CSR_HIFA,  CSR_HESR },
[EXCBSET_HYPVTX]    = { CSR_HXCSR, CSR_HXDCSR, CSR_HKIVT, CSR_HXIP, CSR_HXISR, CSR_HXIFA, CSR_HESR },
[EXCBSET_SYSM]      = { CSR_SCSR,  CSR_SDCSR,  CSR_SIVT,  CSR_SIP,  CSR_SISR,  CSR_SIFA,  CSR_SESR },
[EXCBSET_SYSMX]     = { CSR_SXCSR, CSR_SXDCSR, CSR_SIVT,  CSR_SXIP, CSR_SXISR, CSR_SXIFA, CSR_SESR },
};

/* Exception restore set */
const struct TachyumExcRSet excrset[] = {
[EXCRSET_KERN]   = { CSR_KCSR,  CSR_KIP },
[EXCRSET_KERNX]  = { CSR_KXCSR, CSR_KXIP },
[EXCRSET_HYPV]   = { CSR_HCSR,  CSR_HIP },
[EXCRSET_HYPVX]  = { CSR_HXCSR, CSR_HXIP },
[EXCRSET_SYSM]   = { CSR_SCSR, CSR_SIP },
[EXCRSET_SYSMX]  = { CSR_SXCSR, CSR_SXIP },
};

/* Control set */
const struct TachyumCtrSet ctrset[] = {
[CTRSET_KERN]   = { KERN_LVL, CSR_KGCR, CSR_KTIMEC, CSR_KTIMER, CSR_KIRQ, CSR_KIRQL,
                   CSR_KIRQLM, CSR_KIRQP0, CSR_KIRQP1, CSR_KIRQP2, CSR_KIRQP3 },
[CTRSET_HYPV]   = { HYPV_LVL, CSR_HGCR, CSR_HTIMEC, CSR_HTIMER, CSR_HIRQ, CSR_HIRQL,
                   CSR_HIRQLM, CSR_HIRQP0, CSR_HIRQP1, CSR_HIRQP2, CSR_HIRQP3 },
[CTRSET_SYSM]   = { SYSM_LVL, CSR_SGCR, CSR_STIMEC, CSR_STIMER, CSR_SIRQ, CSR_SIRQL,
                   CSR_SIRQLM, CSR_SIRQP0, CSR_SIRQP1, CSR_SIRQP2, CSR_SIRQP3 },
};

void G_NORETURN tachyum_raise_isr_exception(CPUTACHYUMState *env, target_ulong isr, target_ulong host_pc)
{
#if !defined(CONFIG_USER_ONLY)
    isr |= env->isr_info;
    tachyum_set_except_isr(env, isr);
    /* clear to prevent false isr_info in rare nested exception */
    env->isr_info = 0;
#else
    tachyum_set_except_isr(env, isr);
#endif
    do_raise_exception_err(env, FIELD_EX64(isr, xISR, VECTOR), host_pc);
}

void G_NORETURN tachyum_raise_full_exception(CPUTACHYUMState *env, target_ulong isr, target_ulong pc, target_ulong addr)
{
    tachyum_set_except_ifa(env, addr);
    tachyum_raise_isr_exception(env, isr, pc);
}

void G_NORETURN tachyum_raise_full_exception_to_lvl(CPUTACHYUMState *env, target_ulong isr, target_ulong pc, target_ulong addr, target_ulong lvl)
{
    tachyum_set_except_lvl(env, lvl);
    tachyum_raise_full_exception(env, isr, pc, addr);
}

#if !defined(CONFIG_USER_ONLY)
void G_NORETURN tachyum_raise_priv_insn_exception(CPUTACHYUMState *env, target_ulong isr, target_ulong host_pc)
{
    if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
        tachyum_raise_full_exception_to_lvl(env, isr, host_pc, host_pc, HYPV_LVL);
    }
    tachyum_raise_isr_exception(env, isr, host_pc);
}
#endif

/* Prepare exception index according to ISR register. 'do_interrupt' must be called explicitely. */
static inline void tachyum_raise_isr_interrupt(CPUTACHYUMState *env, target_ulong isr, TachyumCPL at_cpl)
{
    CPUState *cs = (CPUState*)env_archcpu(env);
#if !defined(CONFIG_USER_ONLY)
    tachyum_set_except_isr(env, isr);
#endif
    cs->exception_index = FIELD_EX64(isr, xISR, VECTOR);
    tachyum_set_except_lvl(env, at_cpl);
}


/*
 * Software-managed TLB invalidation contract.
 *
 * The architecture requires software to PURGE before it changes any property
 * of a *live* ASID -- including the page-table root pointer (xMMU) and the
 * page size (xGCR.PS). Hardware does not snoop those registers, so neither
 * does this model: writes to xMMU / xGCR deliberately do not flush the QEMU
 * softTLB. A guest that reuses an ASID for a new address space without
 * purging first is architecturally undefined and will see stale translations
 * here, exactly as it would on hardware.
 *
 * Consequently the per-mmu_idx tag below only needs to capture the identity
 * bits hardware itself matches on -- (CPL class, GID, ASID). It is a lazy
 * substitute for the ASID/GID retagging a real TLB does in hardware: when the
 * tuple behind an mmu_idx changes, the whole index is flushed, because QEMU's
 * softTLB has no room for the tag. Everything else -- root pointer, page
 * size, and any other translation-affecting state -- is software's problem
 * and arrives via the PURGE* helpers in op_helper.c.
 *
 * Note that xGCR.ME (MMU enable) needs no tagging either: with the MMU off,
 * tachyum_env_mmu_index() selects a distinct MMUIDX_*_NOMMU index, so
 * translated and untranslated entries can never alias.
 */
FIELD(TLBVAL, ASID, 0, 20)
FIELD(TLBVAL, GID, 32, 16)
FIELD(TLBVAL, CPL, 60, 2)

#define TACHYUM_TLBVAL(cpl, gid, asid)     \
    (FIELD_DP64(0, TLBVAL, CPL, (cpl)) | \
     FIELD_DP64(0, TLBVAL, GID, (gid)) | \
     FIELD_DP64(0, TLBVAL, ASID, (asid)))

int tachyum_env_mmu_index(CPUTACHYUMState *env, bool ifetch)
{
#if defined(CONFIG_USER_ONLY)
    return 0;
#else
    uint64_t mmuidx = 0, expected;
    uint64_t cpl = FIELD_EX64(env->spr[CSR_CSR], xCSR, CPL);
    //NOTE: Set to 0 when KUM is removed
    uint64_t kum = FIELD_EX64(env->spr[CSR_CSR], xCSR, KUM);
    uint64_t kasid = FIELD_EX64(env->spr[CSR_KASID], KASID, ASID);
    uint64_t hgid = FIELD_EX64(env->spr[CSR_HGID], HGID, GID);

    /* Change CPL on behalf of unprivileged instructions - evaluate as KUM bit for now */
    if (env->unpriv_cpl) {
        kum = (env->unpriv_cpl & 0x3) == USER_LVL;
    }

    switch (cpl) {
        case SYSM_LVL:
            if (kum) {
                mmuidx = MMUIDX_NATIVE_PRIV_NONPRIV;
                expected = TACHYUM_TLBVAL(SYSM_LVL, 0, kasid);
            } else {
                mmuidx = MMUIDX_NATIVE_PRIV;
                expected = TACHYUM_TLBVAL(SYSM_LVL, 0, 0);
            }
        break;
        case HYPV_LVL:
            if ((env->spr[CSR_HGCR] & R_xGCR_ME_MASK) == 0) {
                mmuidx = MMUIDX_NATIVE_NOMMU;
                expected = TACHYUM_TLBVAL(0, 0, 0);
            } else if (kum) {
                mmuidx = MMUIDX_NATIVE_PRIV_NONPRIV;
                expected = TACHYUM_TLBVAL(HYPV_LVL, 0, kasid);
            } else {
                mmuidx = MMUIDX_NATIVE_PRIV;
                expected = TACHYUM_TLBVAL(HYPV_LVL, 0, 0);
            }
        break;
        case KERN_LVL:
            if (hgid) {
                if ((env->spr[CSR_KGCR] & R_xGCR_ME_MASK) == 0) {
                    mmuidx = MMUIDX_GUEST_NOMMU;
                    expected = TACHYUM_TLBVAL(0, 0, 0);
                } else if (kum) {
                    mmuidx = MMUIDX_GUEST_PRIV_NONPRIV;
                    expected = TACHYUM_TLBVAL(KERN_LVL, hgid, kasid);
                } else {
                    mmuidx = MMUIDX_GUEST_PRIV;
                    expected = TACHYUM_TLBVAL(KERN_LVL, hgid, 0);
                }
            } else {
                if ((env->spr[CSR_KGCR] & R_xGCR_ME_MASK) == 0) {
                    mmuidx = MMUIDX_NATIVE_NOMMU;
                    expected = TACHYUM_TLBVAL(0, 0, 0);
                } else if (kum) {
                    mmuidx = MMUIDX_NATIVE_PRIV_NONPRIV;
                    expected = TACHYUM_TLBVAL(KERN_LVL, 0, kasid);
                } else {
                    mmuidx = MMUIDX_NATIVE_PRIV;
                    expected = TACHYUM_TLBVAL(KERN_LVL, 0, 0);
                }
            }
        break;
        case USER_LVL:
            if (hgid) {
                mmuidx   = MMUIDX_GUEST_NONPRIV;
                expected = TACHYUM_TLBVAL(USER_LVL, hgid, kasid);
            } else {
                mmuidx   = MMUIDX_NATIVE_NONPRIV;
                expected = TACHYUM_TLBVAL(USER_LVL, 0, kasid);
            }
        break;
        default:
            printf("CPL level is not supported\n");
            exit(0);
    }

    if (env->mmuidx_tbl[mmuidx] != expected) {
        tlb_flush_by_mmuidx(env_cpu(env), 1 << mmuidx);
        env->mmuidx_tbl[mmuidx] = expected;
    }

    return mmuidx;
#endif
}

void tachyum_breakpoint_insert(CPUTACHYUMState *env, int idx, target_ulong address)
{
    cpu_breakpoint_insert(env_cpu(env), address, BP_CPU,  &env->cpu_breakpoint[idx]);
}

void tachyum_breakpoint_remove(CPUTACHYUMState *env, int idx)
{
    if (!env->cpu_breakpoint[idx]) {
        return;
    }

    cpu_breakpoint_remove_by_ref(env_cpu(env), env->cpu_breakpoint[idx]);
    env->cpu_breakpoint[idx] = NULL;
}

void tachyum_watchpoint_insert(CPUTACHYUMState *env, int idx, target_ulong address,
                            target_ulong len, tachyum_wp_t wp_type)
{
    int flags = 0;

    switch (wp_type) {
    case TACHYUM_WP_DISABLED:
        /* nothing to do */
        break;
    case TACHYUM_WP_READ:
        flags = BP_CPU | BP_MEM_READ;
        break;
    case TACHYUM_WP_WRITE:
        flags = BP_CPU | BP_MEM_WRITE;
        break;
    case TACHYUM_WP_READ_WRITE:
        flags = BP_CPU | BP_MEM_ACCESS;
        break;
    }

    if (flags != 0) {
        cpu_watchpoint_insert(env_cpu(env), address, len, flags,
                              &env->cpu_watchpoint[idx]);
    }
}

void tachyum_watchpoint_remove(CPUTACHYUMState *env, int idx)
{
    if (!env->cpu_watchpoint[idx]) {
        return;
    }

    cpu_watchpoint_remove_by_ref(env_cpu(env), env->cpu_watchpoint[idx]);
    env->cpu_watchpoint[idx] = NULL;
}

#define WP_STATUS_READ_DETECTED 0x40
#define WP_STATUS_WRITE_DETECTED 0x80

static bool check_watchpoints(CPUTACHYUMState *env)
{
    TACHYUMCPU *cpu = env_archcpu(env);

    bool result = false;
    unsigned long kdbgst = 0;
    for (int i = 0; i < cpu->num_watchpoints; i++) {
        if (env->cpu_watchpoint[i]) {
            if (env->cpu_watchpoint[i]->flags & BP_WATCHPOINT_HIT_READ) {
                kdbgst |= WP_STATUS_READ_DETECTED << (i * 8);
                result = true;
            }
            if (env->cpu_watchpoint[i]->flags & BP_WATCHPOINT_HIT_WRITE) {
                kdbgst |= WP_STATUS_WRITE_DETECTED << (i * 8);
                result = true;
            }
        }
    }
    if (result) {
        // We set kdbgst register only if there is detected watchpoint
        env->spr[CSR_KDBGST] = kdbgst;
    }
    return result;
}


void tachyum_debug_excp_handler(CPUState *cs)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    CPUBreakpoint *bp;

    if (cs->watchpoint_hit) {
        if (cs->watchpoint_hit->flags & BP_WATCHPOINT_HIT) {
            vaddr hitaddr = cs->watchpoint_hit->hitaddr;
            cs->watchpoint_hit = NULL;
            if (check_watchpoints(env)) {
                /* TODO: Use appropriate ISR_R if only READ watchpoint */
                tachyum_raise_full_exception(env, ASSEMBLE_xISR_RWX(V_DEBUG, T_DEBUG_D, R_xISR_WRITE_MASK), env->pc, hitaddr);
            } else {
                cpu_loop_exit_noexc(cs);
            }
        }
    } else {
        QTAILQ_FOREACH(bp, &cs->breakpoints, entry) {
            if (bp->pc == env->pc) {
                if (bp->flags & BP_CPU) {
                    // the value is going to 'kifa'
                    tachyum_raise_full_exception(env, ASSEMBLE_xISR_RWX(V_DEBUG, F_DEBUG_I, R_xISR_EXEC_MASK), env->pc, env->pc);
                }
                break;
            }
        }
    }
}

bool tachyum_debug_check_breakpoint(CPUState *cs)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    for (int i = 0; i < ARRAY_SIZE(env->cpu_breakpoint); i++) {
        // TODO check also global debug flag ?
        if (env->cpu_breakpoint[i]->pc == env->pc &&
            env->cpu_breakpoint[i]->flags & BP_CPU) {
            return true;
        }
    }
    return false;

}

void helper_raise_div0(CPUTACHYUMState *env)
{
    // cannot call helper_raise_exception() with assembled ISR
    tachyum_raise_isr_exception(env, ASSEMBLE_xISR_RWX(V_DIVIDE_ERROR, F_IDIV_BY_ZERO, 0), GETPC());
}

uint64_t helper_bgthr32(uint64_t src1, uint64_t src2)
{
    int k = 0;
    uint64_t result = 0;

    for (unsigned j = 0; j < 32; j++)
        if ((src2 >> j) & 1)
            result |= ((src1 >> j) & 1) << k++;
    return result;
}

uint64_t helper_bgthr64(uint64_t src1, uint64_t src2)
{
    int k = 0;
    uint64_t result = 0;

    for (unsigned j = 0; j < 64; j++)
        if ((src2 >> j) & 1)
            result |= ((src1 >> j) & 1) << k++;
    return result;
}

uint64_t helper_bsctr32(uint64_t src1, uint64_t src2)
{
    int k = 0;
    uint64_t result = 0;

    for (unsigned j = 0; j < 32; j++)
        if ((src2 >> j) & 1)
            result |= ((src1 >> k++) & 1) << j;
    return result;
}

uint64_t helper_bsctr32x(uint64_t src1, uint64_t src2, uint64_t src3)
{
    int k = 0;
    uint64_t result = 0;

    for (unsigned j = 0; j < 32; j++)
        if ((src2 >> j) & 1)
            result |= ((src1 >> k++) & 1) << j;
        else
            result |= ((src3 >> j) & 1) << j;
    return result;
}

uint64_t helper_bsctr64(uint64_t src1, uint64_t src2)
{
    int k = 0;
    uint64_t result = 0;

    for (unsigned j = 0; j < 64; j++)
        if ((src2 >> j) & 1)
            result |= ((src1 >> k++) & 1) << j;
    return result;
}

uint64_t helper_bsctr64x(uint64_t src1, uint64_t src2, uint64_t src3)
{
    int k = 0;
    uint64_t result = 0;

    for (unsigned j = 0; j < 64; j++)
        if ((src2 >> j) & 1)
            result |= ((src1 >> k++) & 1) << j;
        else
            result |= ((src3 >> j) & 1) << j;
    return result;
}


#if !defined(CONFIG_USER_ONLY)

static inline void tachyum_lic_set_irqp(CPUTACHYUMState *env, tachyum_irql_t prio, const TachyumCtrSet *ctrset)
{
    uint64_t cell_id = prio / 64;
    uint64_t bit_pos = prio % 64;
    switch (cell_id) {
        case 0: env->spr[ctrset->irqp0] |= (1UL << (bit_pos)); break;
        case 1: env->spr[ctrset->irqp1] |= (1UL << (bit_pos)); break;
        case 2: env->spr[ctrset->irqp2] |= (1UL << (bit_pos)); break;
        case 3: env->spr[ctrset->irqp3] |= (1UL << (bit_pos)); break;
    }
}

static inline void tachyum_lic_clr_irqp(CPUTACHYUMState *env, tachyum_irql_t prio, const TachyumCtrSet *ctrset)
{
    uint64_t cell_id = prio / 64;
    uint64_t bit_pos = prio % 64;
    switch (cell_id) {
        case 0: env->spr[ctrset->irqp0] &= ~(1UL << (bit_pos)); break;
        case 1: env->spr[ctrset->irqp1] &= ~(1UL << (bit_pos)); break;
        case 2: env->spr[ctrset->irqp2] &= ~(1UL << (bit_pos)); break;
        case 3: env->spr[ctrset->irqp3] &= ~(1UL << (bit_pos)); break;
    }
}

static inline tachyum_irql_t tachyum_lic_find_in_irqp(CPUTACHYUMState *env, const TachyumCtrSet *ctrset)
{
    uint64_t cell;

    cell = env->spr[ctrset->irqp0];
    if (cell) return ctz64(cell);
    cell = env->spr[ctrset->irqp1];
    if (cell) return ctz64(cell) + 64;
    cell = env->spr[ctrset->irqp2];
    if (cell) return ctz64(cell) + 64 * 2;
    cell = env->spr[ctrset->irqp3];
    if (cell) return ctz64(cell) + 64 * 3;

    return PRIO_IDLE;
}

void tachyum_lic_raise_cpuirql(CPUTACHYUMState *env, tachyum_irql_t prio, const TachyumCtrSet *ctrset)
{
    env->spr[ctrset->irql] = FIELD_DP64(env->spr[ctrset->irql], xIRQL, IRQL, prio);
    tachyum_lic_set_irqp(env, prio, ctrset);
}

void tachyum_lic_restore_cpuirql(CPUTACHYUMState *env, const TachyumCtrSet *ctrset)
{
    tachyum_lic_clr_irqp(env, FIELD_EX64(env->spr[ctrset->irql], xIRQL, IRQL), ctrset);
    env->spr[ctrset->irql] = FIELD_DP64(env->spr[ctrset->irql], xIRQL, IRQL, tachyum_lic_find_in_irqp(env, ctrset));
}

bool tachyum_cpu_has_pending_irq(CPUState *cs)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    TachyumCPL cpl = tachyum_cpl(env);

    return tachyum_timer_can_release_wfi(env, cpl) | \
           tachyum_tic_can_release_wfi(env, env->spr[CSR_HGID]) | \
           tachyum_ipi_can_release_wfi(env, cpl) | \
           tachyum_mcrgen_can_release_wfi(env, cpl);
}

static inline void tachyum_lic_ack_maskable_source(CPUTACHYUMState *env, uint64_t interrupt_request, uint64_t accepted_request, TachyumCPL cpl)
{
    /* Ack every pending source */
    if (interrupt_request & CPU_INTERRUPT_TIMER) {
        tachyum_timer_cpu_acked(env, !!(accepted_request & CPU_INTERRUPT_TIMER), cpl);
    }

    if (interrupt_request & CPU_INTERRUPT_IPI) {
        tachyum_ipi_cpu_acked(env, !!(accepted_request & CPU_INTERRUPT_IPI), cpl);
    }

    if (interrupt_request & CPU_INTERRUPT_EXTINT) {
        tachyum_tic_cpu_acked(env, !!(accepted_request & CPU_INTERRUPT_EXTINT), cpl);
    }

    if (interrupt_request & CPU_INTERRUPT_PMU) {
        tachyum_pmu_cpu_acked(env, !!(accepted_request & CPU_INTERRUPT_PMU));
    }

    if (interrupt_request & CPU_INTERRUPT_MCR) {
        tachyum_mcrgen_cpu_acked(env, !!(accepted_request & CPU_INTERRUPT_MCR), cpl);
    }
}

static bool tachyum_lic_accept_maskable(CPUTACHYUMState *env, uint64_t interrupt_request)
{
    uint64_t irq_isr = 0;
    uint64_t accepted_request = 0;
    tachyum_irqattr tmp_irqattr, highest_irqattr, current_irqattr;
    TachyumCPL cpl;
    TachyumCtrId ctrid;
    TachyumCPL current_cpl = tachyum_cpl(env);

    for (ctrid = CTRSET_SYSM; ctrid <= CTRSET_KERN && !accepted_request; ctrid++) {
        cpl = ctrset[ctrid].cpl;

        /* Do not evaluate less privilege than current level */
        if (current_cpl < cpl)
            break;

        /* Level is not supported, skip */
        if (!tachyum_cpl_is_supported(env, cpl))
            continue;

        /* Choose top priority from xIRQ / xIRQLM */
        current_irqattr = highest_irqattr = tachyum_select_higher_irqattr(
            create_irqattr(cpl, env->spr[ctrset[ctrid].irqlm]),
            create_irqattr(cpl, env->spr[ctrset[ctrid].irql]));

        /* Temporary maskable NMI */
        if (!tachyum_is_in_guest(env, current_cpl) && (interrupt_request & CPU_INTERRUPT_MCR)) {
            if (tachyum_mcrgen_offers_irqattr(env, &tmp_irqattr, &irq_isr, cpl)) {
                highest_irqattr = tmp_irqattr;
                accepted_request = CPU_INTERRUPT_MCR;
            }
        }

        /* IPI IRQ*/
        if (!tachyum_is_in_guest(env, current_cpl) && (interrupt_request & CPU_INTERRUPT_IPI)) { //tachyum_is_in_guest workaround
            if (tachyum_ipi_offers_irqattr(env, &tmp_irqattr, &irq_isr, cpl)) {
                if (tachyum_has_higher_irqattr(tmp_irqattr, highest_irqattr)) {
                    highest_irqattr = tmp_irqattr;
                    accepted_request = CPU_INTERRUPT_IPI;
                }
            }
        }

        /* External IRQ*/
        if (interrupt_request & CPU_INTERRUPT_EXTINT) { //tachyum_is_in_guest workaround
            TachyumGID gid = tachyum_is_in_guest(env, current_cpl) && cpl == KERN_LVL ? env->spr[CSR_HGID] : 0;
            if (tachyum_tic_offers_irqattr(env, &tmp_irqattr, cpl, gid)) {
                if (tachyum_has_higher_irqattr(tmp_irqattr, highest_irqattr)) {
                    irq_isr = ASSEMBLE_xISR_RWX(V_EXTINT, I_INT, 0);
                    highest_irqattr = tmp_irqattr;
                    accepted_request = CPU_INTERRUPT_EXTINT;
                }
            }
        }

        /* TILE UART / EPIN1 */
        if ((interrupt_request & CPU_TILEUART_INT) && (!tachyum_is_in_guest(env, current_cpl))) {
            /* Take priority from KTIMEC register */
            if (tachyum_uart_offers_irqattr(env, &tmp_irqattr, &irq_isr, cpl)) {
                if (tachyum_has_higher_irqattr(tmp_irqattr, highest_irqattr)) {
                    highest_irqattr = tmp_irqattr;
                    accepted_request = CPU_TILEUART_INT;
                }
            }
        }

        /* Performance monitor unit */
        if (interrupt_request & CPU_INTERRUPT_PMU) {
            if (tachyum_pmu_offers_irqattr(env, &tmp_irqattr, cpl)) {
                if (tachyum_has_higher_irqattr(tmp_irqattr, highest_irqattr)) {
                    irq_isr = ASSEMBLE_xISR_RWX(V_PERF, I_PERF, 0);
                    highest_irqattr = tmp_irqattr;
                    accepted_request = CPU_INTERRUPT_PMU;
                }
            }
        }

        /* Local Timer IRQ*/
        if (interrupt_request & CPU_INTERRUPT_TIMER) {
            if (tachyum_timer_offers_irqattr(env, &tmp_irqattr, cpl)) {
                if (tachyum_has_higher_irqattr(tmp_irqattr, highest_irqattr)) {
                    irq_isr = ASSEMBLE_xISR_RWX(V_TIMER, I_TIMER, 0);
                    highest_irqattr = tmp_irqattr;
                    accepted_request = CPU_INTERRUPT_TIMER;
                }
            }
        }

        /* Requested 'highest_prio' is higher than running context */
        /* Destination CPL is also higher or equal */
        if (tachyum_has_higher_irqattr(highest_irqattr, current_irqattr)) {
            CPUState *cs = env_cpu(env);
            assert(0 != irq_isr);
            /* CSR.IE=1 applies only when destination is equal to current CPL */
            if (current_cpl != cpl || tachyum_ie(env)) {
                /* Raise an interrupt according to ISR setting */
                env->except_irqa = highest_irqattr;
                tachyum_raise_isr_interrupt(env, irq_isr, FIELD_EX64(highest_irqattr, IRQATTR, CPL));
                tachyum_cpu_do_interrupt(cs);
            } else {
                /* Discard offered interrupt */
                accepted_request = 0;
            }
        }

        tachyum_lic_ack_maskable_source(env, interrupt_request, accepted_request, cpl);
    }

    return !!accepted_request;
}

static inline bool tachyum_lic_accept_non_maskable(CPUTACHYUMState *env, uint64_t interrupt_request)
{
    uint64_t accepted_request = 0;
    uint64_t irq_isr = 0;
    tachyum_irqattr tmp_irqattr, highest_irqattr;
    TachyumCPL cpl = tachyum_higest_cpl(env);

    highest_irqattr = create_irqattr(cpl, 0xFF);

    if (!(interrupt_request & CPU_INTERRUPTS_NONMASKABLE))
        return false;

    if (interrupt_request & CPU_INTERRUPT_WDT_NMI) {
        if (tachyum_wdt_offers_irqattr(env, &tmp_irqattr, cpl)) {
            if (tachyum_has_higher_irqattr(tmp_irqattr, highest_irqattr)) {
                irq_isr = ASSEMBLE_xISR_RWX(V_EXTINT, I_NMI, 0);
                highest_irqattr = tmp_irqattr;
                accepted_request = CPU_INTERRUPT_WDT_NMI;
            }
        }
    }

    if (accepted_request) {
        env->except_irqa = highest_irqattr;
        tachyum_raise_isr_interrupt(env, irq_isr, FIELD_EX64(highest_irqattr, IRQATTR, CPL));
        tachyum_cpu_do_interrupt(env_cpu(env));
    }

    if (interrupt_request & CPU_INTERRUPT_WDT_NMI)
        tachyum_wdt_cpu_acked(env, !!(accepted_request & CPU_INTERRUPT_WDT_NMI), cpl);

    return !!accepted_request;

}

static inline bool tachyum_lic_irq_is_supported(CPUTACHYUMState *env, uint64_t interrupt_request)
{
    return !! (interrupt_request & (CPU_INTERRUPTS_MASKABLE | CPU_INTERRUPTS_NONMASKABLE));
}
#endif


bool tachyum_cpu_exec_interrupt(CPUState *cs, int interrupt_request)
{
#if !defined(CONFIG_USER_ONLY)
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;

    if (!tachyum_lic_irq_is_supported(env, interrupt_request))
        return false;

    if (tachyum_lic_accept_non_maskable(env, interrupt_request))
        return true;

    if (tachyum_lic_accept_maskable(env, interrupt_request))
        return true;

#endif
    return false;
}

#if !defined(CONFIG_USER_ONLY)

/* For now, PA field is always expressed in number of 4K pages */
#define TACHYUM_SUPERPG_32M_IDX_MASK (0x1FFUL)


static MMUFaultType tachyum_load_mem(CPUTACHYUMState *env, uint64_t pte_addr, uint64_t *pte, uint64_t *pte_pa, uint64_t stage, bool is_debug)
{
    CPUState *cs = env_cpu(env);
    uint32_t page_size, prot;
    uint64_t tmp_pa = pte_addr;

    if (stage == PWALK_STAGE_GUEST) {
        MMUFaultType status;

        status = get_physical_address_in_stage(env, &tmp_pa, &prot, &page_size, pte_addr, MMU_DATA_LOAD, PWALK_STAGE_HYP, is_debug);

        /* Hypervisor cannot translate physical to machine address */
        if (status != TRANSLATE_SUCCESS) {
            *pte = 0;
            *pte_pa = tmp_pa;
            return TRANSLATE_S2_PTE_FAULT;
        }

    }

    uint64_t tmp_pte = ldq_phys(cs->as, tmp_pa);
    *pte = tmp_pte;
    *pte_pa = tmp_pa;

    return TRANSLATE_SUCCESS;
}

#define mask_page_offs(value, width) (value & ((1UL << width) - 1))
#define mask_page_addr(value, width) (value & ~((1UL << width) - 1))

/* Architectural machine-address width.  The root page-table pointer in
 * xMMU/xUMMU is a 36-bit field based at bit 12 (FIELD(xMMU, PA, 12, 36)), so a
 * machine address is 48 bits wide and bits 63:48 are reserved -- both in those
 * registers and in a PTE, whose PFN is based at the same bit 12 (4K) or bit 16
 * (64K).  Reserved bits must never leak into the composed hwaddr (issue #348).
 */
#define TACHYUM_PA_BITS 48
#define TACHYUM_PA_MASK MAKE_64BIT_MASK(0, TACHYUM_PA_BITS)

static MMUFaultType get_physical_address_by_regno(CPUTACHYUMState *env, hwaddr *pa,
                                uint32_t *prot, uint32_t *page_size, target_ulong va,
                                uint32_t access_type, const int mmu_regno, const int has_rb, uint64_t stage,
                                bool is_debug)
{
    /* NOTE: the env->pc value visible here will not be
     * correct, but the value visible to the exception handler
     * (tachyum_cpu_do_interrupt) is correct */
    target_ulong ofs_width, max_levels, level_width, level_shift, current_level_width, level;
    target_ulong idx, pte_addr, pte = 0, base, pte_paddr = 0, leaf_support_level, sp, ps, bc, pwl;
    /* The PTE that carries the ACCESSED/MODIFIED bits for this translation, as
     * it reads in memory.  Normally the leaf PTE itself, but for a continuous
     * (C-bit) cluster it is the cluster head, which is a different PTE than the
     * reconstructed sub-page 'pte' the rights come from (issue #444). */
    target_ulong wb_pte = 0;
    MMUFaultType result;
    int gcr_regno;

    switch (mmu_regno) {
        case CSR_KMMU:
        case CSR_KUMMU:
            gcr_regno = CSR_KGCR;
            break;
        case CSR_HMMU:
        case CSR_HUMMU:
        case CSR_HKMMU:
            gcr_regno = CSR_HGCR;
            break;
        default:
            printf("MMU register (%d : 0x%lx) is not associated with GCR", mmu_regno, env->spr[mmu_regno]);
            exit(1);
    }

    (void)leaf_support_level;
    CPUState *cs = env_cpu(env);
    *prot = 0;

restart:

    ps = FIELD_EX64(env->spr[gcr_regno], xGCR, PS);
    bc = FIELD_EX64(env->spr[gcr_regno], xGCR, BC);
    pwl = FIELD_EX64(env->spr[mmu_regno], xMMU, PWL);

    if (ps == PS_4K) {
        ofs_width = 12;
        level_width = 9;
        leaf_support_level = 3;
        current_level_width = level_width;
        if (pwl > 2) {
            qemu_log_mask(LOG_GUEST_ERROR,
                "tachyum: unsupported PWL %ld for 4K pages (xMMU 0x%lx)\n",
                pwl, env->spr[mmu_regno]);
            return TRANSLATE_PAGE_TABLE_FAULT;
        }
        max_levels = 5 - pwl;
    } else if (ps == PS_64K) {
        ofs_width = 16;
        level_width = 13;
        leaf_support_level = 2;
        if (pwl > 1) {
            qemu_log_mask(LOG_GUEST_ERROR,
                "tachyum: unsupported PWL %ld for 64K pages (xMMU 0x%lx)\n",
                pwl, env->spr[mmu_regno]);
            return TRANSLATE_PAGE_TABLE_FAULT;
        }
        current_level_width = pwl ? level_width : 8;
        max_levels = 4 - pwl;
    } else {
        // XXX make this validation during spr write so we have less checks during each translation
        qemu_log_mask(LOG_GUEST_ERROR,
            "tachyum: unsupported PS field in xGCR (%d : 0x%lx)\n",
            gcr_regno, env->spr[gcr_regno]);
        return TRANSLATE_PAGE_TABLE_FAULT;
    }
    level_shift = level_width * (max_levels - 1) + ofs_width;

    /* root page pointer is aligned to base page size and low order bits carry
     * extra bits, so we need to mask them out.  Bits above the PA field are
     * reserved in the register and are ignored rather than faulted on. */
    base = mask_page_addr(env->spr[mmu_regno] & TACHYUM_PA_MASK, ofs_width);

    target_ulong ma_pfn = 0;
    /* Iterate over remaining layers until reach leaf */
    for (level = max_levels; level > 0; level--, level_shift -= current_level_width) {
        idx = mask_page_offs(va >> level_shift, current_level_width);

        /* The expected PTE */
        pte_addr = base + idx * 8; /* 8B for PTE record */
        result = tachyum_load_mem(env, pte_addr, &pte, &pte_paddr, stage, is_debug);
        if (result != TRANSLATE_SUCCESS) {
            *pa = pte_paddr;
            return result;
        }

        /* Invalid PTE */
        if (unlikely(!(pte & R_PTE_VALID_MASK))) {
            return TRANSLATE_PAGE_FAULT;
        }

        /* A PTE carrying bits above the architectural PA width is malformed:
         * without this check the frame number below would compose a wild
         * hwaddr that silently reads as zero instead of faulting.  Applies to
         * link and leaf PTEs alike, since both hold a machine address. */
        if (unlikely(pte & ~TACHYUM_PA_MASK)) {
            qemu_log_mask(LOG_GUEST_ERROR,
                "tachyum: PTE with reserved bits 63:%d set at level %ld, "
                "va 0x%lx pte 0x%lx\n",
                TACHYUM_PA_BITS, level, va, pte);
            return TRANSLATE_PAGE_TABLE_FAULT;
        }

        ma_pfn = pte >> ofs_width;
        sp = FIELD_EX64(pte, PTE, S);

        if (level <= leaf_support_level && sp)
        {
            /* A/M are written back to this PTE unless a C-bit cluster moves
             * the write-back to the cluster head below. */
            wb_pte = pte;
            // Is L1 leaf, 64K base page, with continous bit
            if ((level == 1) && (ps == PS_64K) && (pte & R_PTE_C_MASK)) {
                // trim result to 32M/2M
                ofs_width = bc ? 25 : 21;
                level_shift = ofs_width;
                // cluster base address
                ma_pfn = pte >> ofs_width;
                /* Address of the first PTE in the cluster, the one that can
                 * flip A/M bits.  Like every other PTE address in the walk it
                 * is expressed in the walk's own address space, so it has to
                 * be loaded through tachyum_load_mem(): under stage-2 that is
                 * a guest-physical address, and both the head PTE value and
                 * the machine address the write-back stores to come out of the
                 * nested walk.  Composing it directly would leave pte_paddr
                 * pointing at an unrelated machine page (issue #444). */
                pte_addr = base + (bc ? (idx >> 9) << 9 : (idx >> 5) << 5) * 8;
                result = tachyum_load_mem(env, pte_addr, &wb_pte, &pte_paddr, stage, is_debug);
                if (result != TRANSLATE_SUCCESS) {
                    *pa = pte_paddr;
                    return result;
                }
                // what first pte in cluster should look like - used for rights
                pte = mask_page_offs(pte, 13);
                pte |= ma_pfn << ofs_width;
            }
            // leaf
            break;
        } else if ( (level > 1 && level <= leaf_support_level && !sp) ||
                    (level >= leaf_support_level && !sp)) {
            // link to next page table
            current_level_width = level_width;
        } else if (level == 4 && sp) {
            // alignment requiremenst are double in comparison to base page
            if (mask_page_offs(ma_pfn, level_width) != 0)
                return TRANSLATE_PAGE_TABLE_FAULT;
            // link to next super-page table
            current_level_width = level_width * 2;
            level--;
        } else {
            // invalid
            return TRANSLATE_PAGE_TABLE_FAULT;
        }

        base = ma_pfn << ofs_width;
    }

    //TODO: what to do for leaf without any permission
    /* PTE without permissions */
    if (unlikely(!(pte & (R_PTE_READ_MASK | R_PTE_WRITE_MASK | R_PTE_EXEC_MASK)))) {
        qemu_log_mask(LOG_GUEST_ERROR,
            "tachyum: leaf PTE without RWX at level %ld, PC: 0x%lx va: 0x%lx pte: 0x%lx\n",
            level, env->pc, va, pte);
    }

    // TODO: should 'write' imply 'read' access ?
    if (access_type == MMU_INST_FETCH ? !(pte & R_PTE_EXEC_MASK) :
        access_type == MMU_DATA_LOAD ? !(pte & R_PTE_READ_MASK) :
        !(pte & R_PTE_WRITE_MASK)
    ) {
        return TRANSLATE_RIGHTS_FAULT;
    }

    /* Machine address must have trailing zeroes in count of 'level_shift',
     * otherwise the log-OR below won't compose the translation correctly.
     * A misaligned leaf frame is a malformed (guest-reachable) PTE, so raise a
     * page-table fault instead of aborting the emulator (issue #359).
     * This is the last check that can fault, and it depends only on state that
     * is settled once the walk loop exits, so it runs BEFORE the A/M
     * write-back: a translation that ends in a fault must leave the page
     * tables untouched (issue #444). */
    if (unlikely(mask_page_offs((ma_pfn << ofs_width), level_shift))) {
        qemu_log_mask(LOG_GUEST_ERROR,
            "tachyum: misaligned leaf frame at level %ld: pfn 0x%lx not aligned "
            "to page size (1<<%ld), va 0x%lx pte 0x%lx\n",
            level, ma_pfn, level_shift, va, pte);
        return TRANSLATE_PAGE_TABLE_FAULT;
    }

    /* if necessary, set accessed and dirty bits.
     * A debug page-walk (gdb/monitor memory inspection) must not mutate guest
     * page-table state, so skip the A/D write-back when is_debug is set.
     * The gate reads 'wb_pte', the PTE that actually lives at pte_paddr -- for
     * a C-bit cluster the local 'pte' is the reconstructed sub-page PTE, whose
     * A/M bits are independent of the cluster head's, so gating on it would
     * skip refreshing a head whose A the guest has cleared (issue #444). */
    target_ulong updated_pte = wb_pte | R_PTE_ACCESSED_MASK | (access_type == MMU_DATA_STORE ? R_PTE_MODIFIED_MASK : 0);
    if (updated_pte != wb_pte && !is_debug) {
        /* if accessed or dirty bits need updating, and the PTE is
        * in RAM, then we do so atomically with a compare and swap.
        * if the PTE is in IO space, then it can't be updated.
        * if the PTE changed, then we must re-walk the page table
        as the PTE is no longer valid */
        MemoryRegion *mr;
        hwaddr l = sizeof(target_ulong), addr1;

        /* pte_paddr came out of a stage-2 walk done with MMU_DATA_LOAD, but
         * the write-back is a store: re-translate the PTE address for a store
         * so a page-table page the hypervisor mapped read-only faults instead
         * of being written behind its back, and so the stage-2 M bit of that
         * page-table page gets set (issue #444). */
        if (stage == PWALK_STAGE_GUEST) {
            hwaddr wb_pa = pte_addr;
            uint32_t wb_prot, wb_psize;

            result = get_physical_address_in_stage(env, &wb_pa, &wb_prot, &wb_psize,
                                                   pte_addr, MMU_DATA_STORE, PWALK_STAGE_HYP, is_debug);
            if (result != TRANSLATE_SUCCESS) {
                *pa = wb_pa;
                return result == TRANSLATE_RIGHTS_FAULT ? TRANSLATE_S2_RIGHTS_FAULT
                                                        : TRANSLATE_S2_PTE_FAULT;
            }
            pte_paddr = wb_pa;
        }

        mr = address_space_translate(cs->as, pte_paddr, &addr1, &l, false, MEMTXATTRS_UNSPECIFIED);
        if (memory_access_is_direct(mr, true, MEMTXATTRS_UNSPECIFIED)) {
            target_ulong *pte_pa = qemu_map_ram_ptr(mr->ram_block, addr1);
            /*
             * Base the A/M write-back on the PTE that actually lives at
             * pte_paddr.  For a continuous (C-bit) cluster that is the FIRST
             * cluster PTE, whose ACCESSED/MODIFIED bits are independent of the
             * accessed sub-page -- the local 'pte' was reconstructed from the
             * sub-page and its A/M state routinely differs from the first PTE.
             * Using it as the cmpxchg expectation could never match memory, so
             * the walk restarted on the very same access indefinitely, hanging
             * the guest on any continuous-page workload (issue #399).  Read the
             * live value and only cmpxchg when A/M genuinely need setting.
             */
            target_ulong cur_pte = qatomic_read(pte_pa);
            target_ulong new_pte = cur_pte | R_PTE_ACCESSED_MASK |
                (access_type == MMU_DATA_STORE ? R_PTE_MODIFIED_MASK : 0);
            if (new_pte != cur_pte) {
                target_ulong old_pte = qatomic_cmpxchg(pte_pa, cur_pte, new_pte);
                if (old_pte != cur_pte) {
                    /* genuine concurrent PTE change -> re-walk */
                    goto restart;
                }
            }
        } else {
            /* misconfigured PTE in ROM (AD bits are not preset) or
            * PTE is in IO space and can't be updated atomically */
            return TRANSLATE_PAGE_FAULT;
        }
    }

    /* Write translated address */
    *pa = (ma_pfn << ofs_width) | mask_page_offs(va, level_shift);
    *page_size = (1U << level_shift);

    // Emulation on X86 cannot handle self-modifing code so returns 'rw' or 'rx'
    if ((pte & R_PTE_READ_MASK)) {
        *prot |= PAGE_READ;
    }
    if ((pte & R_PTE_EXEC_MASK) && (access_type == MMU_INST_FETCH)) {
        *prot |= PAGE_EXEC;
    }

    /* only add write permission on stores or if the page
    is already dirty, so that we don't miss further
    page table walks to update the dirty bit */
    //if ((pte & R_PTE_W_MASK) && (access_type == MMU_DATA_STORE || (pte & R_PTE_D_MASK))) {
    if ((pte & R_PTE_WRITE_MASK) && (access_type == MMU_DATA_STORE)) {
        *prot |= PAGE_WRITE;
    }

    return TRANSLATE_SUCCESS;
}

FIELD(MMU_ON_CASE, CPL, 0, 2)
FIELD(MMU_ON_CASE, KUM, 2, 1)
FIELD(MMU_ON_CASE, VA, 3, 1)

#define MMU_ON_CASE(cpl, kum, va)  (                                 \
    (((cpl) << R_MMU_ON_CASE_CPL_SHIFT) & R_MMU_ON_CASE_CPL_MASK) |   \
    (((kum) << R_MMU_ON_CASE_KUM_SHIFT) & R_MMU_ON_CASE_KUM_MASK) |   \
    (((va) << R_MMU_ON_CASE_VA_SHIFT) & R_MMU_ON_CASE_VA_MASK))

#define USERSPACE_PW_ENABLED     (1)
#define USERSPACE_PW_DISABLED    (0)

#define KERN_ADDR_BIT   (1)
#define USER_ADDR_BIT   (0)

static inline MMUFaultType get_physical_address_mmu_off(CPUTACHYUMState *env, hwaddr *pa,
                                uint32_t *prot, uint32_t *page_size, target_ulong va, uint32_t access_type)
{
    *pa = va;
    *prot = PAGE_READ | PAGE_WRITE | PAGE_EXEC;
    *page_size = 4096;
    return TRANSLATE_SUCCESS;
}

MMUFaultType get_physical_address_in_stage(CPUTACHYUMState *env, hwaddr *pa,
                                uint32_t *prot, uint32_t *page_size, target_ulong va, uint32_t access_type, uint64_t stage,
                                bool is_debug)
{
    /* Assemble translation case */
    unsigned int trnsl_case;
    bool userspace_pw_enabled;
    uint64_t csr = env->spr[CSR_CSR];
    TachyumCPL current_cpl = tachyum_cpl(env);

    /* 2.nd page walk stage for virtualisation, HKMMU cannot be disabled */
    if (stage == PWALK_STAGE_HYP) {
        return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_HKMMU, false, stage, is_debug);
    }

    /* System management mode - no MMU for now */
    if (FIELD_EX64(csr, xCSR, CPL) == SYSM_LVL)
        return get_physical_address_mmu_off(env, pa, prot, page_size, va, access_type);

    /* MMU is disabled */
    uint64_t gcr = tachyum_is_in_native_hypervisor(env, current_cpl) ? env->spr[CSR_HGCR] : env->spr[CSR_KGCR];
    if (!(gcr & R_xGCR_ME_MASK)) {
        if (FIELD_EX64(csr, xCSR, CPL) == USER_LVL)
            return TRANSLATE_GENERAL_FAULT;
        else
            return get_physical_address_mmu_off(env, pa, prot, page_size, va, access_type);
    }

#if 0
    /* More restrictive CPL check, enable once KUM is removed */
    userspace_pw_enabled = (env->unpriv_cpl == USER_LVL);
    trnsl_case = MMU_ON_CASE(FIELD_EX64(csr, xCSR, CPL), userspace_pw_enabled, FIELD_EX64(va, VA, MMU));

    /* Handle translation cases */
    switch (trnsl_case) {
        case MMU_ON_CASE(KERN_LVL, USERSPACE_PW_DISABLED, KERN_ADDR_BIT):
            return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_KMMU, true, stage, is_debug);
        case MMU_ON_CASE(KERN_LVL, USERSPACE_PW_ENABLED, USER_ADDR_BIT):
            return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_KUMMU, false, stage, is_debug);
        case MMU_ON_CASE(HYPV_LVL, USERSPACE_PW_DISABLED, KERN_ADDR_BIT):
            assert(!tachyum_is_in_guest(env, current_cpl));
            return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_HMMU, true, stage, is_debug);
        case MMU_ON_CASE(HYPV_LVL, USERSPACE_PW_ENABLED, USER_ADDR_BIT):
            assert(!tachyum_is_in_guest(env, current_cpl));
            return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_HUMMU, false, stage, is_debug);
        case MMU_ON_CASE(USER_LVL, USERSPACE_PW_ENABLED, USER_ADDR_BIT):
        case MMU_ON_CASE(USER_LVL, USERSPACE_PW_DISABLED, USER_ADDR_BIT):
                if (tachyum_is_in_native_hypervisor(env))
                    return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_HUMMU, false, stage, is_debug);
                else
                    return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_KUMMU, false, stage, is_debug);
        case MMU_ON_CASE(USER_LVL, USERSPACE_PW_ENABLED, KERN_ADDR_BIT):
        case MMU_ON_CASE(USER_LVL, USERSPACE_PW_DISABLED, KERN_ADDR_BIT):
            return TRANSLATE_PAGE_FAULT;
        default:
            /* Not supported */
            return TRANSLATE_GENERAL_FAULT;
    }
#else
    userspace_pw_enabled = (env->unpriv_cpl == USER_LVL) || FIELD_EX64(csr, xCSR, KUM);
    trnsl_case = MMU_ON_CASE(FIELD_EX64(csr, xCSR, CPL), userspace_pw_enabled, FIELD_EX64(va, VA, MMU));

    /* Handle translation cases */
    switch (trnsl_case) {
        case MMU_ON_CASE(KERN_LVL, USERSPACE_PW_ENABLED, KERN_ADDR_BIT):
        case MMU_ON_CASE(KERN_LVL, USERSPACE_PW_DISABLED, KERN_ADDR_BIT):
            return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_KMMU, true, stage, is_debug);
        case MMU_ON_CASE(KERN_LVL, USERSPACE_PW_ENABLED, USER_ADDR_BIT):
            return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_KUMMU, false, stage, is_debug);
        case MMU_ON_CASE(HYPV_LVL, USERSPACE_PW_DISABLED, KERN_ADDR_BIT):
        case MMU_ON_CASE(HYPV_LVL, USERSPACE_PW_ENABLED, KERN_ADDR_BIT):
            assert(!tachyum_is_in_guest(env, current_cpl));
            return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_HMMU, true, stage, is_debug);
        case MMU_ON_CASE(HYPV_LVL, USERSPACE_PW_ENABLED, USER_ADDR_BIT):
            assert(!tachyum_is_in_guest(env, current_cpl));
            return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_HUMMU, false, stage, is_debug);
        case MMU_ON_CASE(USER_LVL, USERSPACE_PW_ENABLED, USER_ADDR_BIT):
        case MMU_ON_CASE(USER_LVL, USERSPACE_PW_DISABLED, USER_ADDR_BIT):
                if (tachyum_is_in_native_hypervisor(env, current_cpl))
                    return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_HUMMU, false, stage, is_debug);
                else
                    return get_physical_address_by_regno(env, pa, prot, page_size, va, access_type, CSR_KUMMU, false, stage, is_debug);
        case MMU_ON_CASE(USER_LVL, USERSPACE_PW_ENABLED, KERN_ADDR_BIT):
        case MMU_ON_CASE(USER_LVL, USERSPACE_PW_DISABLED, KERN_ADDR_BIT):
            return TRANSLATE_PAGE_FAULT;
        default:
            /* Not supported */
            return TRANSLATE_GENERAL_FAULT;
    }
#endif
}

static MMUFaultType get_physical_address(CPUTACHYUMState *env, hwaddr *pa,
                                uint32_t *prot, uint32_t *page_size, target_ulong va,
                                int access_type, int mmu_idx, bool is_debug)
{
    MMUFaultType error;
    TachyumCPL current_cpl = tachyum_cpl(env);

    if (tachyum_is_in_guest(env, current_cpl)) {
        uint64_t stage1_pa = 0;
        uint32_t stage1_psize = 0, stage2_psize = 0;
        uint32_t stage1_prot = 0, stage2_prot = 0;

        /* Guest stage */
        error = get_physical_address_in_stage(env, &stage1_pa, &stage1_prot, &stage1_psize, va, access_type, PWALK_STAGE_GUEST, is_debug);

        if (error != TRANSLATE_SUCCESS) {
            /* TRANSLATE_STAGE2_PAGE_FAULT should be only from acessing MMU pagetable.
             * TRANSLATE_S2_RIGHTS_FAULT out of the guest stage means the same
             * thing: stage 2 refused a store to the page-table page holding the
             * PTE whose A/M bits the walk had to update (issue #444).  Either
             * way the address to report is the one the guest stage left in
             * stage1_pa, not the original VA. */
            if (error == TRANSLATE_S2_PTE_FAULT || error == TRANSLATE_S2_RIGHTS_FAULT) {
                *pa = stage1_pa;
            } else {
                *pa = va;
            }
            return error;
        }

        /* Temporary increase to hypervisor level */
        error = get_physical_address_in_stage(env, pa, &stage2_prot, &stage2_psize, stage1_pa, access_type, PWALK_STAGE_HYP, is_debug);

        /* We are getting error from stage2 translation */
        if (error != TRANSLATE_SUCCESS) {
            *pa = stage1_pa;
            *prot = stage1_prot;
            if (error == TRANSLATE_PAGE_FAULT) {
                error = TRANSLATE_S2_PAGE_FAULT;
            } else if (error == TRANSLATE_RIGHTS_FAULT) {
                error = TRANSLATE_S2_RIGHTS_FAULT;
            } else {
                assert(0);
                error = TRANSLATE_GENERAL_FAULT;
            }
            return error;
        }

        *page_size = stage1_psize < stage2_psize ? stage1_psize : stage2_psize;
        *prot = stage1_prot & stage2_prot;

        return error;
    } else {
        error = get_physical_address_in_stage(env, pa, prot, page_size, va, access_type, PWALK_STAGE_NORMAL, is_debug);
        if (error != TRANSLATE_SUCCESS) {
            *pa = va;
        }
        return error;
    }
}

static void tachyum_raise_mmu_exception(CPUTACHYUMState *env, target_ulong address, MMUAccessType access_type, target_ulong host_pc, MMUFaultType fault)
{
    target_ulong rwx = 0, order;
    target_ulong isr = ASSEMBLE_xISR_RWX(V_GENERAL, 0, 0);

    switch (access_type) {
        case MMU_DATA_LOAD:     rwx = R_xISR_READ_MASK; break;
        case MMU_DATA_STORE:    rwx = R_xISR_WRITE_MASK; break;
        case MMU_INST_FETCH:    rwx = R_xISR_EXEC_MASK; break;
    }

    switch (fault) {
        case TRANSLATE_PAGE_TABLE_FAULT:
                isr = ASSEMBLE_xISR_RWX(V_GENERAL, F_PAGE_TABLE, rwx);
            break;
        case TRANSLATE_GENERAL_FAULT:
                order = access_type == MMU_INST_FETCH ? F_UADDR_I : F_UADDR_D;
                isr = ASSEMBLE_xISR_RWX(V_GENERAL, order, rwx);
            break;
        case TRANSLATE_PAGE_FAULT:
                order = access_type == MMU_INST_FETCH ? F_PAGE_I : F_PAGE_D;
                isr = ASSEMBLE_xISR_RWX(V_PAGE, order, rwx);
            break;
        case TRANSLATE_RIGHTS_FAULT:
                order = access_type == MMU_INST_FETCH ? F_RIGHTS_I : F_RIGHTS_D;
                isr = ASSEMBLE_xISR_RWX(V_RIGHTS, order, rwx);
            break;
        case TRANSLATE_S2_PTE_FAULT:
                order = access_type == MMU_INST_FETCH ? F_PAGE_I : F_PAGE_D;
                isr = ASSEMBLE_xISR_RWX(V_PAGE, order, R_xISR_READ_MASK);
                tachyum_set_except_lvl(env, HYPV_LVL);
            break;
        case TRANSLATE_S2_PAGE_FAULT:
                order = access_type == MMU_INST_FETCH ? F_PAGE_I : F_PAGE_D;
                isr = ASSEMBLE_xISR_RWX(V_PAGE, order, rwx);
                tachyum_set_except_lvl(env, HYPV_LVL);
            break;
        case TRANSLATE_S2_RIGHTS_FAULT:
                order = access_type == MMU_INST_FETCH ? F_RIGHTS_I : F_RIGHTS_D;
                isr = ASSEMBLE_xISR_RWX(V_RIGHTS, order, rwx);
                tachyum_set_except_lvl(env, HYPV_LVL);
            break;
        default: g_assert_not_reached();
    }

    /* Sync data */
    tachyum_raise_full_exception(env, isr, host_pc, address);
}

hwaddr tachyum_cpu_get_phys_page_debug(CPUState *cs, vaddr address)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    hwaddr phys_addr;
    int mmu_idx = tachyum_env_mmu_index(cpu_env(cs), false);
    uint32_t page_size, prot;

    if (get_physical_address(&cpu->env, &phys_addr, &prot, &page_size, address, 0, mmu_idx, true)
        != TRANSLATE_SUCCESS) {
        return -1;
    }
    return phys_addr;
}

void tachyum_cpu_do_unaligned_access(CPUState *cs, vaddr address,
                                   MMUAccessType access_type, int mmu_idx,
                                   uintptr_t retaddr)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    target_ulong isr;

    switch (access_type) {
        case MMU_DATA_LOAD:
            isr = ASSEMBLE_xISR_RWX(V_UNALGN, F_UNALGN_D, R_xISR_READ_MASK); break;
        case MMU_DATA_STORE:
            isr = ASSEMBLE_xISR_RWX(V_UNALGN, F_UNALGN_D, R_xISR_WRITE_MASK); break;
        case MMU_INST_FETCH:
            isr = ASSEMBLE_xISR_RWX(V_UNALGN, F_UNALGN_I, R_xISR_EXEC_MASK); break;
        default: g_assert_not_reached();
    }

    tachyum_raise_full_exception(env, isr, retaddr, address);
}

void tachyum_cpu_do_transaction_failed(CPUState *cs, hwaddr physaddr,
                                     vaddr addr, unsigned size,
                                     MMUAccessType access_type,
                                     int mmu_idx, MemTxAttrs attrs,
                                     MemTxResult response, uintptr_t retaddr)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    target_ulong isr;

    /*
     * A failed transaction means the physical address hit a range not backed
     * by any DRAM/memory region (or an MMIO device signalled an error): a bus
     * error, not a permission fault. Report it under the general-fault vector
     * with F_NORAM (the ISA's dedicated "no RAM at this physaddr" order),
     * carrying the access type via the R/W/X mask -- mirroring
     * do_unaligned_access above. F_NORAM has no I/D split, so only the mask
     * differs per access type.
     */
    switch (access_type) {
        case MMU_DATA_STORE:
            isr = ASSEMBLE_xISR_RWX(V_GENERAL, F_NORAM, R_xISR_WRITE_MASK); break;
        case MMU_INST_FETCH:
            isr = ASSEMBLE_xISR_RWX(V_GENERAL, F_NORAM, R_xISR_EXEC_MASK); break;
        case MMU_DATA_LOAD:
        default:
            isr = ASSEMBLE_xISR_RWX(V_GENERAL, F_NORAM, R_xISR_READ_MASK); break;
    }

    tachyum_raise_full_exception(env, isr, retaddr, addr);
}

/*
 * Called by softmmu to fill the QEMU TLB.  Softmmu-only:
 * TCGCPUOps::tlb_fill_align is itself under !CONFIG_USER_ONLY, and on
 * linux-user the generic code delivers memory faults directly
 * (cpu_loop_exit_sigsegv() -> force_sig_fault() with the faulting address),
 * never routing them through the target.
 *
 * This is the _align form of the hook, so the access's alignment requirement --
 * @memop's MO_ALIGN_* bits, which is where every scalar and vector memory op in
 * translate.c already states it -- is checked here rather than by generic code
 * before we are called.  The point of owning it is that the *order* of the two
 * checks below is the architectural fault priority for a misaligned access to a
 * page that would also fault, and that is a target decision.
 *
 * Alignment first, page walk second, i.e. a misaligned access to an unmapped
 * page reports V_UNALGN and never V_PAGE.  Two things say so.  The ISA's
 * per-instruction exception lists (isa-gen input/yaml/isa_inst_master.yml) name
 * the memory faults in one invariant order across every memory opcode --
 * F_UNALGN_D, F_UADDR_D, F_PRIV_D, F_PAGE_D, F_RIGHTS_D, ... -- which is the
 * pipeline's own order: the checks on the formed address come before anything
 * the translation produces.  And the instruction side already resolved the same
 * question the same way, in #450: an indirect branch to a misaligned target
 * raises F_UNALGN_I at the branch, before the fetch that would fault.  Keeping
 * data consistent with that is also what generic code did for us before this
 * hook existed, so adopting it changes no behaviour -- it only moves the
 * decision somewhere it can be read and argued with.
 *
 * @memop is zero for a probe (probe_access() and friends), which asks for no
 * alignment check at all; memop_alignment_bits() answers 0 for it and the check
 * folds away.  That is why the vector helpers' base-address rule cannot ride
 * along here and still lives in check_base_align(): they probe, and the rule is
 * about the base rather than about any one element's access.
 */
bool tachyum_cpu_tlb_fill_align(CPUState *cs, CPUTLBEntryFull *out,
                                vaddr address, MMUAccessType access_type,
                                int mmu_idx, MemOp memop, int size,
                                bool probe, uintptr_t retaddr)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    hwaddr pa = 0;
    uint32_t prot = 0, page_size;
    MMUFaultType ret;

    qemu_log_mask(CPU_LOG_MMU, "%s ad %" VADDR_PRIx " rw %d mmu_idx %d\n",
                  __func__, address, access_type, mmu_idx);

    if (unlikely(address & ((1u << memop_alignment_bits(memop)) - 1))) {
        if (probe) {
            return false;
        }
        tachyum_cpu_do_unaligned_access(cs, address, access_type, mmu_idx,
                                        retaddr);
    }

    ret = get_physical_address(env, &pa, &prot, &page_size, address, access_type, mmu_idx, false);

    qemu_log_mask(CPU_LOG_MMU,
            "%s address=%" VADDR_PRIx " ret %d physical " HWADDR_FMT_plx
             " prot %d\n", __func__, address, ret, pa, prot);
    /*@igor if (!pmp_hart_has_privs(env, pa, TARGET_PAGE_SIZE, 1 << rw)) {
        ret = TRANSLATE_FAIL;
    }*/
    if (ret == TRANSLATE_SUCCESS) {
        /*
         * tlb_set_page() used to build this for us; filling it directly is the
         * price of the _align hook.  lg_page_size is the walker's page size,
         * which it only ever reports as one of the architectural sizes.
         */
        assert(is_power_of_2(page_size));
        *out = (CPUTLBEntryFull) {
            .phys_addr = pa,
            .attrs = MEMTXATTRS_UNSPECIFIED,
            .prot = prot,
            .lg_page_size = ctz32(page_size),
        };
        return true;
    } else if (probe) {
        return false;
    } else {
        tachyum_raise_mmu_exception(env, pa, access_type, retaddr, ret);
        return false;
    }
}

static void tachyum_reevaluate_regset_on_entry(CPUTACHYUMState *env, TachyumRegSet *regset)
{
    enum TachyumExcBId excbid;
    enum TachyumCtrId ctrid;

    TachyumCPL cpl = tachyum_cpl(env);
    TachyumCPL dst_lvl = FIELD_EX64(env->except_lvl, xCSR, CPL);

    if (tachyum_is_in_guest(env, cpl)) {
        if (dst_lvl == HYPV_LVL) {
            excbid = tachyum_is_xi(env, HYPV_LVL) ? EXCBSET_HYPVTX : EXCBSET_HYPVT;
            ctrid = CTRSET_HYPV;
        } else if (dst_lvl == KERN_LVL || dst_lvl == EXCLVL_DEFAULT) {
            excbid = tachyum_is_xi(env, KERN_LVL) ? EXCBSET_KERNX : EXCBSET_KERN;
            ctrid = CTRSET_KERN;
        } else {
            assert(0);
        }
    } else {
        if (dst_lvl == SYSM_LVL || (dst_lvl == EXCLVL_DEFAULT && tachyum_is_in_native_sysm(env, cpl))) {
            excbid = tachyum_is_xi(env, SYSM_LVL) ? EXCBSET_SYSMX : EXCBSET_SYSM;
            ctrid = CTRSET_SYSM;
        } else if (dst_lvl == HYPV_LVL || (dst_lvl == EXCLVL_DEFAULT && tachyum_is_in_native_hypervisor(env, cpl))) {
            excbid = tachyum_is_xi(env, HYPV_LVL) ? EXCBSET_HYPVX : EXCBSET_HYPV;
            ctrid = CTRSET_HYPV;
        } else if (dst_lvl == KERN_LVL || (dst_lvl == EXCLVL_DEFAULT && tachyum_is_in_native_kernel(env, cpl))) {
            excbid = tachyum_is_xi(env, KERN_LVL) ? EXCBSET_KERNX : EXCBSET_KERN;
            ctrid = CTRSET_KERN;
        } else {
            assert(0);
        }
    }

    assert(ctrid <= LAST_CTRSET);
    regset->ctr = ctrset[ctrid];

    assert(excbid <= LAST_EXCBSET);
    regset->excb = excbset[excbid];
    regset->excbid = excbid;

    /* 'ExceptionReturn' regset is evaluated & used on RFI */
}

static void tachyum_reevaluate_regset_on_exit(CPUTACHYUMState *env, TachyumRegSet *regset)
{
    enum TachyumExcRId excrid;
    enum TachyumCtrId ctrid;

    TachyumCPL dst_cpl, cpl = tachyum_cpl(env);

    /* Evaluate 'exception return ID' set */
    switch (cpl) {
        case SYSM_LVL:
            excrid = tachyum_is_xo(env, SYSM_LVL) ? EXCRSET_SYSMX : EXCRSET_SYSM;
            break;
        case HYPV_LVL:
            excrid = tachyum_is_xo(env, HYPV_LVL) ? EXCRSET_HYPVX : EXCRSET_HYPV;
            break;
        case KERN_LVL:
            excrid = tachyum_is_xo(env, KERN_LVL) ? EXCRSET_KERNX : EXCRSET_KERN;
            break;
        default: g_assert_not_reached();
    }

    assert(excrid <= LAST_EXCRSET);
    regset->excr = excrset[excrid];
    regset->excrid = excrid;

    /* Level we are returning to, per the backup CSR */
    dst_cpl = FIELD_EX64(env->spr[excrset[excrid].bcsr], xCSR, CPL);

    /* Evaluate 'control ID' set */
    if (tachyum_is_in_guest(env, dst_cpl)) {
        ctrid = CTRSET_KERN;
    } else if (tachyum_is_in_native_sysm(env, dst_cpl)) {
        ctrid = CTRSET_SYSM;
    } else if (tachyum_is_in_native_hypervisor(env, dst_cpl)) {
        ctrid = CTRSET_HYPV;
    } else if (tachyum_is_in_native_kernel(env, dst_cpl)) {
        ctrid = CTRSET_KERN;
    } else {
        assert(0);
    }

    assert(ctrid <= LAST_CTRSET);
    regset->ctr = ctrset[ctrid];

    /* 'ExceptionBackup' regset is evaluated & used on interruption entry */
}

static void tachyum_interrupt_on_entry(CPUTACHYUMState *env, target_ulong f_isr, TachyumRegSet *regset)
{
    /* Raise IRQL priority for interrupts */
    switch (FIELD_EX64(f_isr, xISR, VECTOR)) {
        case V_EXTINT:
        case V_TIMER:
        case V_IPI0:
        case V_IPI1:
        case V_IPI2:
        case V_IPI3:
        case V_EPIN0:
        case V_EPIN1:
            assert(env->except_irqa != 0);
            tachyum_lic_raise_cpuirql(env, FIELD_EX64(env->except_irqa, IRQATTR, IRQL), &regset->ctr);
            env->except_irqa = 0;
            break;
    }
}

/* HW switch SPR on exception entry */
void tachyum_cpu_exception_entry(CPUTACHYUMState *env, target_ulong f_addr, target_ulong f_pc, target_ulong f_isr)
{
    enum TachyumPrivLvl src_lvl, dst_lvl;
    TachyumRegSet regset;

    tachyum_reevaluate_regset_on_entry(env, &regset);
    env->except_lvl = EXCLVL_DEFAULT;

    tachyum_interrupt_on_entry(env, f_isr, &regset);

    src_lvl = tachyum_cpl(env);
    dst_lvl = FIELD_EX64(env->spr[regset.excb.dcsr], xCSR, CPL);

    /*
     * Nested exception with no backup depth left.  XI means "back up to the X
     * registers on the next exception", XO means "restore from them on RFI",
     * so a context running with both set is already the X-nested one: its only
     * saved copy lives in the X backup registers, and taking a further
     * exception would overwrite it with no way to recover.
     *
     * The condition is a property of the *interrupted* context, so it has to be
     * tested on the live CSR, before the backup/load below -- testing the
     * destination CSR instead would fire on the first nesting, which is normal
     * and recoverable: the kernel programs a fixed KDCSR = CPL|XI and
     * KXDCSR = CPL|XI|XO, so the destination trivially has XI|XO set every time
     * an X backup set is selected.  Checking it before the backup also keeps
     * this path from clobbering the CSRs the diagnostic is about to dump.
     *
     * This is guest-reachable (e.g. a buggy kernel that faults inside a fault
     * handler), so a plain assert(0)/abort() would let a guest kill the
     * emulator.  Stop the machine with a diagnostic instead -- like
     * cpu_abort() but leaving the VM debuggable, since it is usually a guest
     * bug.
     */
    if ((env->spr[CSR_CSR] & (R_xCSR_XI_MASK | R_xCSR_XO_MASK)) == (R_xCSR_XI_MASK | R_xCSR_XO_MASK)) {
        CPUState *cs = env_cpu(env);
        FILE *f = qemu_log_trylock();
        if (f) {
            fprintf(f, "tachyum: nested exception with exhausted backup depth "
                       "(interrupted CSR 0x" TARGET_FMT_lx " has XI|XO both "
                       "set): vector=%d pc=0x" TARGET_FMT_lx
                       " ifa=0x" TARGET_FMT_lx "\n",
                    env->spr[CSR_CSR], (int)FIELD_EX64(f_isr, xISR, VECTOR),
                    f_pc, f_addr);
            cpu_dump_state(cs, f, 0);
            qemu_log_unlock(f);
        }
        qemu_system_guest_panicked(NULL);
        cpu_loop_exit_noexc(cs);
    }

    /* Backup old CSR */
    env->spr[regset.excb.bcsr] = env->spr[CSR_CSR];

    /* Load new CSR */
    env->spr[CSR_CSR] = env->spr[regset.excb.dcsr];

    /* Exception info */
    env->spr[regset.excb.isr] = f_isr;
    env->spr[regset.excb.ifa] = f_addr;
    env->spr[regset.excb.ip] = f_pc;

    /*
     * xESR records which FP flags the faulting instruction produced, so only
     * an FP fault has anything to put there.  Writing it on every exception
     * would replace that record with a stale one from an earlier fault, so
     * every other vector leaves it alone.
     */
    if (FIELD_EX64(f_isr, xISR, VECTOR) == V_FP_FAULT) {
        env->spr[regset.excb.esr] = tachyum_get_except_esr(env);
    }

    /* Notify CPU that CSR.DE has changed */
    if ((env->spr[regset.excb.bcsr] ^ env->spr[CSR_CSR]) & R_xCSR_DE_MASK)
        tachyum_cpu_sync_de_update(env);

    /* Notify CPU that IE has changed */
    if (src_lvl != dst_lvl || ((env->spr[regset.excb.bcsr] ^ env->spr[CSR_CSR]) & R_xCSR_IE_MASK))
        tachyum_change_state_complete(env, src_lvl, dst_lvl, true);

    tachyum_clear_atomic(env);

    /* Get IVT table */
    uint64_t ivt_offset = env->spr[regset.excb.ivt];
    uint64_t gcr = env->spr[regset.ctr.gcr];
    uint64_t ivt_mask = likely(gcr & R_xGCR_IVT_MASK) ? MASK_U64(17) : MASK_U64(12); /* 128K vs 4K */

    if (unlikely(ivt_offset & ivt_mask)) {
        printf("IVT (0x%lx) does not match required alignment (0x%lx) for GCR (0x%lx) at CPL (%d) \n",
                ivt_offset, ivt_mask, gcr, tachyum_cpl(env));
        exit(1);
    }

    /* Set PC to IVT entry */
    int64_t cause = FIELD_EX64(f_isr, xISR, VECTOR);
    env->pc = likely(gcr & R_xGCR_IVT_MASK) ? ivt_offset + cause * IVT_ENTRY_SIZE : ivt_offset;
}

static void tachyum_check_retpc(CPUTACHYUMState *env, target_ulong retpc)
{
    const target_ulong isr = ASSEMBLE_xISR_RWX(V_UNALGN, F_UNALGN_I, R_xISR_EXEC_MASK);
    if (retpc & 0x3) {
        /* The bad return address is the fault address (issue #448). */
        tachyum_raise_full_exception(env, isr, GETPC(), retpc);
    }
}

/* On exception exit swap registers, return former PC address */
target_ulong tachyum_cpu_exception_exit(CPUTACHYUMState *env)
{
    TachyumCPL src_lvl, dst_lvl;
    bool prev_ie;
    (void)prev_ie;
    target_ulong ret_pc;
    TachyumRegSet regset;

    tachyum_reevaluate_regset_on_exit(env, &regset);
    
    src_lvl = tachyum_cpl(env);
    dst_lvl = FIELD_EX64(env->spr[regset.excr.bcsr], xCSR, CPL);

    if (dst_lvl < src_lvl) {
        qemu_log_mask(CPU_LOG_EXCP, "Unsupported ex. exit %d to %d\n", src_lvl, dst_lvl);
        tachyum_raise_isr_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL, F_PRIV_OP, R_xISR_EXEC_MASK), 0);
        return 0;
    }

    target_ulong prev_csr = env->spr[CSR_CSR];

    if (tachyum_has_fpga_mode(env)) {
        if ((FIELD_EX64(env->spr[regset.excr.bcsr], xCSR, CPL) == USER_LVL) &&
            !(env->spr[regset.excr.bcsr] & R_xCSR_IE_MASK)) {
            printf("FPGA-MODE: Returning to userspace with disabled interrupts: 0x%lx \n", env->pc);
            exit(-1);
        }
    }

    /* Return former PC.  Validate it BEFORE committing any state: a faulting
     * RFI must be delivered from the interrupted level with CSR untouched,
     * not from a half-completed return (issue #448). */
    ret_pc = env->spr[regset.excr.ip];
    if (ret_pc == 0) {
        printf("Exception exit with PC=0\n");
    }
    tachyum_check_retpc(env, ret_pc);

    /* Restore old CSR */
    env->spr[CSR_CSR] = env->spr[regset.excr.bcsr];

    /* Notify CPU that DE has changed */
    if ((env->spr[CSR_CSR] ^ prev_csr) & R_xCSR_DE_MASK)
        tachyum_cpu_sync_de_update(env);

    /* Notify CPU that IE has changed */
    if (src_lvl != dst_lvl || ((prev_csr ^ env->spr[CSR_CSR]) & R_xCSR_IE_MASK)) {
        tachyum_change_state_complete(env, src_lvl, dst_lvl, false);
    }

    tachyum_clear_atomic(env);

    return ret_pc;
}
#endif

/*
 * Raise the ISA's unaligned-access fault from inside a helper, for a helper
 * that checks alignment itself instead of letting a MO_ALIGN_* memop do it.
 * The softmmu and user-mode arms mirror what QEMU's own MO_ALIGN_* check does
 * in each build, so an explicit check here is indistinguishable from letting
 * the access itself trip on alignment.
 *
 * Built in both modes: callers exist on the vector memory-op side
 * (check_base_align()) and on the failed store-conditional path
 * (helper_stc_probe_write()).
 */
void tachyum_raise_unaligned(CPUTACHYUMState *env, uint64_t addr,
                             MMUAccessType access_type, uintptr_t ra)
{
    CPUState *cs = env_cpu(env);

#ifdef CONFIG_USER_ONLY
    cpu_loop_exit_sigbus(cs, addr, access_type, ra);
#else
    tachyum_cpu_do_unaligned_access(cs, addr, access_type,
                                    tachyum_env_mmu_index(env, false), ra);
#endif
}

/*
 * Handle Traps
 *
 * Adapted from Spike's processor_t::take_trap.
 *
 */
void tachyum_cpu_do_interrupt(CPUState *cs)
{
#if !defined(CONFIG_USER_ONLY)
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    target_ulong cause = cs->exception_index;

    uint64_t isr = tachyum_get_except_isr(env);
    uint64_t ifa = tachyum_get_except_ifa(env);
    uint64_t ip = env->pc;

    assert(isr != 0);
    assert(cause == FIELD_EX64(isr, xISR, VECTOR));

    tachyum_cpu_exception_entry(env, ifa, ip, isr);

    trace_tachyum_trap(cause, ip, tachyum_excp_names[cause]);

    /* Partial log entry */
    qemu_log_mask(CPU_LOG_EXCP, "%s: epc: 0x" TARGET_FMT_lx "\n", tachyum_excp_names[cause], ip);
#endif

    /* TODO: this is out of spec */
    /* Native kernel when starting at hypervisor */
    /* Simplification, no -x registers */
    cs->exception_index = EXCP_NONE; /* mark handled to qemu */
}
