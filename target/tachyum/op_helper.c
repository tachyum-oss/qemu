/*
 * Tachyum Emulation Helpers for QEMU.
 *
 * Copyright (c) 2016-2017 Sagar Karandikar, sagark@eecs.berkeley.edu
 * Copyright (c) 2017-2018 SiFive, Inc.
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

/* Enables static 'spr_info_bits' array */
#define DEFINE_SPR_INFO_BITS

#include <fenv.h>
#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/qemu-print.h"
#include "cpu.h"
#include "qemu/main-loop.h"
#include "accel/tcg/cpu-ldst.h"
#include "exec/cputlb.h"
#include "exec/cputlb.h"
#include "exec/helper-proto.h"
#include "target/tachyum/tachyum-opc.h"
#include "qemu/atomic128.h"
#include "tcg/tcg.h"
#include "cpu_bits.h"
#include "qemu/main-loop.h"
#include "tachyum-time.h"

#if !defined(CONFIG_USER_ONLY)
#include "system/runstate.h"
#include "hw/tachy/tachy_timer.h"
#include "hw/tachy/tachy_tic.h"
#include "hw/tachy/tachy_ipi.h"
#include "hw/tachy/tachy_tile_uart.h"
#include "hw/tachy/tachy_mcrgen.h"
#include "hw/tachy/tachy_pmu.h"
#include "hw/tachy/tachy_wdt.h"
#endif

#define SPR_FN_READ_ARGS env, domain, regno
#define SPR_FN_READ_BASEARGS env, domain
#define SPR_FN_READ(name) \
        target_ulong name(CPUTACHYUMState *env, TachyumCPL domain, target_ulong regno)


#define SPR_FN_WRITE_ARGS env, domain, regno, value
#define SPR_FN_WRITE_BASEARGS env, domain
#define SPR_FN_WRITE(name) \
        void name(CPUTACHYUMState *env, TachyumCPL domain, target_ulong regno, target_ulong value)



#if !defined(CONFIG_USER_ONLY)

// Bitmasks for managing HW breakpoints by KBPCTR reg
static const unsigned long HW_BPT_IS_ENABLED[TACHYUM_HW_BREAKPOINT_NUMBER] = { 1UL << 7, 1UL << 15, 1UL << 23 , 1UL << 31 };

// Instruction address in HW breakpoint is aligned at 4 bytes
static const unsigned long HW_BPT_ADDR_MASK = ~0x3ULL;

// Bitmasks for managing HW watchpoints by KWPCTR reg
static const unsigned long HW_WPT_READ_MASK[TACHYUM_HW_WATCHPOINT_NUMBER]  = { (1ULL << 6),  (1ULL << 14), (1ULL << 22), (1ULL << 30) };
static const unsigned long HW_WPT_WRITE_MASK[TACHYUM_HW_WATCHPOINT_NUMBER] = { (1ULL << 7),  (1ULL << 15), (1ULL << 23), (1ULL << 31) };
static const unsigned long HW_WPT_SIZE_MASK[TACHYUM_HW_WATCHPOINT_NUMBER] = { (0x7ULL), (0x7ULL << 8), (0x7ULL << 16), (0x7ULL << 24) };
static const unsigned HW_WPT_SIZE_SHIFT[TACHYUM_HW_WATCHPOINT_NUMBER] = { 0, 8, 16, 24 };
static const unsigned HW_WPT_WATCHED_BYTES[8] = {1, 2, 4, 8, 16, 32, 64, 128};

#endif

const char *lookup_symbol(target_ulong orig_addr);

static void set_sig_return(CPUTACHYUMState *env, uintptr_t retaddr)
{
    if (!env->need_update_ra)
        return;

    const target_ulong ra_offset = (REG_WINDOW_SZ-TACHYUM_RA_WINDOW_OFFSET)
        * sizeof(target_ulong);
    target_ulong addr = env->spr[CSR_RSP] - ra_offset;
    cpu_stq_data_ra(env, addr, env->sig_ra_value, retaddr);
    env->need_update_ra = false;
}

void helper_save_regs_push(CPUTACHYUMState *env)
{
#if defined(CONFIG_USER_ONLY)
    target_ulong new_rsp = env->spr[CSR_RSP] + sizeof(target_ulong) * REG_WINDOW_SZ;
    if (new_rsp >= env->gpr[TACHYUM_SP_REG]) {
        /* raise segmentation fault to avoid stack smashing */
        env->spr[CSR_RSP] = -1;
    }
#endif
    set_sig_return(env, GETPC());
    for (uint32_t i = 0; i < TACHYUM_NUM_REGISTERS; i++) {
        env->tb_rwin[i] = env->gpr[i];
    }
    env->tb_old_rsp = env->spr[CSR_RSP];
    env->tb_contains_rwin_push = true;
}

void helper_save_regs_pop(CPUTACHYUMState *env)
{
    set_sig_return(env, GETPC());
    for (uint32_t i = 0; i < TACHYUM_NUM_REGISTERS; i++) {
        env->tb_rwin[i] = env->gpr[i];
    }
    env->tb_old_rsp = env->spr[CSR_RSP];
    env->tb_contains_rwin_pop = true;
}

static void helper_restore_regs(CPUTACHYUMState *env)
{
    for (uint32_t i = 0; i < TACHYUM_NUM_REGISTERS; i++) {
        env->gpr[i] = env->tb_rwin[i];
    }
    env->spr[CSR_RSP] = env->tb_old_rsp;
}

/* Exceptions processing helpers */
void G_NORETURN do_raise_exception_err(CPUTACHYUMState *env,
                                       uint32_t exception, uintptr_t host_pc)
{
    CPUState *cs = env_cpu(env);
    qemu_log_mask(CPU_LOG_EXCP, "%s: %u: pc: 0x" TARGET_FMT_lx " pc: 0x" TARGET_FMT_lx"\n",
                  __func__, (exception & 0xff), env->pc, host_pc);

    if (env->spr[CSR_CSR] & R_xCSR_WE_MASK) {
        if (env->tb_contains_rwin_push) {
            helper_restore_regs(env);
            env->tb_contains_rwin_push = false;
        }
        if (env->tb_contains_rwin_pop) {
            helper_restore_regs(env);
            env->tb_contains_rwin_pop = false;
        }
    }

    cs->exception_index = exception;

#if !defined(CONFIG_USER_ONLY)
    /* Drops unprivilege_CPL on exception, it will be re-enabled
     * after RFI during executing TCG of ldt/stt translate */
    env->unpriv_cpl = 0;
#endif

    /*
     * Do not request CPU_INTERRUPT_EXITTB here.  Its only effect is to make
     * cpu_handle_interrupt() drop the cached last_tb so no direct jump is
     * patched across the control-flow change, and the cpu_loop_exit_restore()
     * below already guarantees that: it longjmps back into cpu_exec_loop(),
     * which re-enters with a fresh last_tb == NULL.  The request would merely
     * stay latched and break an unrelated TB chain later on.
     *
     * It is also actively harmful under -icount: this path runs from inside a
     * translated access (e.g. tachyum_cpu_tlb_fill()), where cpu->neg.can_do_io
     * is false, and icount_handle_interrupt() aborts with "Raised interrupt
     * while not in I/O function" on exactly that combination -- so every guest
     * MMU exception killed the VM.
     */
    cpu_loop_exit_restore(cs, host_pc);
}

void helper_raise_exception(CPUTACHYUMState *env, uint32_t exception)
{
    // XXX - This is probably wrong
    if (exception >= T_TRAP0 && exception <= T_TRAP31)
        tachyum_raise_isr_exception(env, ASSEMBLE_xISR_VECTOR_ORDER(V_GENERAL, exception), GETPC());
    else if (exception <= EXCP_LAST)
        tachyum_raise_isr_exception(env, exception, 0);
    else
        do_raise_exception_err(env, exception, 0);
}

/*
 * Illegal-operation fault for an instruction the translator rejected on a
 * decoded-operand / machine-state ground rather than on the opcode itself
 * (e.g. a matrix op at a vector width it is not defined for).  The caller has
 * already stored the faulting PC to cpu_pc, so no host-PC restore is needed.
 */
void helper_raise_ill_op(CPUTACHYUMState *env)
{
    tachyum_raise_isr_exception(env,
        ASSEMBLE_xISR_RWX(V_GENERAL, F_ILL_OP, R_xISR_EXEC_MASK), 0);
}

/*
 * Instruction-fetch alignment fault for an indirect branch whose target is not
 * 4-byte aligned (issue #450).  Same shape as the RFI check in
 * tachyum_check_retpc(): the bad target is the fault address, and the recorded
 * IP is the branch itself -- the translator has already stored it to cpu_pc, so
 * there is no host PC to restore.
 */
void helper_raise_unalgn_i(CPUTACHYUMState *env, target_ulong target)
{
    tachyum_raise_full_exception(env,
        ASSEMBLE_xISR_RWX(V_UNALGN, F_UNALGN_I, R_xISR_EXEC_MASK), 0, target);
}

#if !defined(CONFIG_USER_ONLY)
void helper_raise_guest_exception(CPUTACHYUMState *env, uint32_t exception)
{
    tachyum_set_except_lvl(env, HYPV_LVL);
    // vector only
    tachyum_raise_isr_exception(env, exception, 0);
}

void helper_raise_smm_exception(CPUTACHYUMState *env, uint32_t exception)
{
    tachyum_set_except_lvl(env, SYSM_LVL);
    // vector only
    tachyum_raise_isr_exception(env, exception, 0);
}
#endif

#if 0
/* Validates Tachyum floating point status */
static void validate_cstatus_fs(CPUTACHYUMState *env, uintptr_t ra)
{
#if !defined(CONFIG_USER_ONLY)
    if (!(env->spr[CSR_CSR] & CSTATUS_FS)) {
        do_raise_exception_err(env, GEN_EXCP_FAULT, ra);
    }
#endif
}
#endif

tachyum_wp_t get_wp_type(target_ulong ctrl, unsigned mask_read, unsigned mask_write)
{
    if ((ctrl & mask_read) && (ctrl & mask_write))
        return TACHYUM_WP_READ_WRITE;
    if (ctrl & mask_read)
        return TACHYUM_WP_READ;
    if (ctrl & mask_write)
        return TACHYUM_WP_WRITE;
    return TACHYUM_WP_DISABLED;
}

/* Write correctly masked value, each masked SPR write should ends here */
static SPR_FN_WRITE(generic_write)
{
    env->spr[regno] = (env->spr[regno] & spr_info_bits[regno].rd_only_mask) |
                        (value & spr_info_bits[regno].valid_mask & (~spr_info_bits[regno].rd_only_mask));
}

/* Return correctly masked value, each masked SPR read should ends here */
static SPR_FN_READ(generic_read)
{
    return env->spr[regno] & spr_info_bits[regno].valid_mask & ~spr_info_bits[regno].wr_only_mask;
}

#if !defined(CONFIG_USER_ONLY)


/* Write correctly masked value, each masked SPR write should ends here */
static SPR_FN_WRITE(generic_write_nocheck)
{
    env->spr[regno] = value;
}


static SPR_FN_WRITE(kasid_write)
{
    env->spr[regno] = value;
}

static SPR_FN_WRITE(hgid_write)
{
    env->spr[regno] = value;
}

static SPR_FN_WRITE(hsvr_write)
{
    env->spr[regno] = (env->spr[regno] & spr_info_bits[regno].rd_only_mask) |
                        (value & spr_info_bits[regno].valid_mask & (~spr_info_bits[regno].rd_only_mask));

    /* Writing HSVR.HPR = 0 allow to disable hypervisor */
    if (env->spr[regno] & R_xSVR_HPR_MASK)
        env->supported_cpls |= (1 << HYPV_LVL);
    else
        env->supported_cpls &= ~(1 << HYPV_LVL);
}

static SPR_FN_WRITE(generic_privilege_write)
{
    /* Dedicated for hypervisor to write into kernel-RO register */
    env->spr[regno] = value;
}

static inline SPR_FN_WRITE(generic_nocheck_write)
{
    env->spr[regno] = value;
}

static inline SPR_FN_WRITE(generic_virt_write)
{
    if (tachyum_cpl(env) == HYPV_LVL && (domain == KERN_LVL)) {
        env->spr[regno] = value;
    } else {
        generic_write(SPR_FN_WRITE_ARGS);
    }
}

static inline SPR_FN_READ(generic_virt_read)
{
    if (tachyum_cpl(env) == HYPV_LVL && (domain == KERN_LVL)) {
        return env->spr[regno];
    } else {
        return generic_read(SPR_FN_READ_ARGS);
    }
}

static void update_breakpoint(CPUTACHYUMState *env, uint64_t ctrl, int idx, target_ulong addr)
{
    tachyum_breakpoint_remove(env, idx);
    if (ctrl & HW_BPT_IS_ENABLED[idx]) {
        tachyum_breakpoint_insert(env, idx, addr);
    }
}

static void update_watchpoint(CPUTACHYUMState *env, uint64_t ctrl, int idx, target_ulong addr)
{
    tachyum_watchpoint_remove(env, idx);
    if (ctrl & (HW_WPT_READ_MASK[idx] | HW_WPT_WRITE_MASK[idx])) {
        unsigned watched_bytes = HW_WPT_WATCHED_BYTES[(ctrl & HW_WPT_SIZE_MASK[idx]) >> HW_WPT_SIZE_SHIFT[idx]];
        // watched length means also alignment, so we have to align the given address to the size value
        // to get semantically same watchpoint as HW provides
        // Example: if the address is "3" and length 4, you will not watch region <3-6>, but <0-3>
        target_ulong aligned_addr = QEMU_ALIGN_DOWN(addr, watched_bytes);
        tachyum_watchpoint_insert(env, idx, aligned_addr, watched_bytes,
            get_wp_type(ctrl, HW_WPT_READ_MASK[idx], HW_WPT_WRITE_MASK[idx]));
    }
}

/**
 * One entry point for debug regs write.
 * We have to handle update of control reg and other value regs
 */
static SPR_FN_WRITE(csr_write_debug_reg_helper)
{
    generic_write(SPR_FN_WRITE_ARGS);

    if (!(env->spr[CSR_CSR] & R_xCSR_DE_MASK)) {
        // HW debugging is turn off
        return;
    }

    // HW breakpoint
    if (regno == CSR_KBPT0 || regno == CSR_KBPT1 || regno == CSR_KBPT2 || regno == CSR_KBPT3) {
        update_breakpoint(env, env->spr[CSR_KBPCTR], regno - CSR_KBPT0, value & HW_BPT_ADDR_MASK);
    }
    else if (regno == CSR_KBPCTR) {
        uint64_t ctrl = value;
        for (int idx = 0; idx < TACHYUM_HW_BREAKPOINT_NUMBER; idx++) {
            update_breakpoint(env, ctrl, idx, env->spr[CSR_KWPT0 + idx] & HW_BPT_ADDR_MASK);
        }
    }
    // HW watchpoint
    else if (regno == CSR_KWPCTR) {
        uint64_t ctrl = value;
        for (int idx = 0; idx < TACHYUM_HW_WATCHPOINT_NUMBER; idx++) {
            update_watchpoint(env, ctrl, idx, env->spr[CSR_KWPT0 + idx]);
        }
    }
    else if (regno == CSR_KWPT0 || regno == CSR_KWPT1
            || regno == CSR_KWPT2 || regno == CSR_KWPT3) {
        update_watchpoint(env, env->spr[CSR_KWPCTR], regno - CSR_KWPT0, value);
    }
}

#endif

static inline SPR_FN_READ(pmu_read)
{
#if !defined(CONFIG_USER_ONLY)
    CPUState *cs = (CPUState*)env_archcpu(env);
    uint64_t cpu_id = cs->cpu_index;

    assert(tachyum_cpu_has_pmu(env));
    if (regno == CSR_KPERFC)
        return generic_read(SPR_FN_READ_ARGS);

    return tachyum_pmu_emulator.csr_read(cpu_id, regno);
#else
    return generic_read(SPR_FN_READ_ARGS);
#endif
}

static inline SPR_FN_WRITE(pmu_write)
{
#if !defined(CONFIG_USER_ONLY)
    CPUState *cs = (CPUState*)env_archcpu(env);
    uint64_t cpu_id = cs->cpu_index;

    generic_write(SPR_FN_WRITE_ARGS);

    assert(tachyum_cpu_has_pmu(env));
    if (regno == CSR_KPERFC) {
        tachyum_pmu_update_kperfc(env, env->spr[regno]);
        return;
    }

    tachyum_pmu_emulator.csr_write(cpu_id, regno, value);
    tachyum_pmu_update_active(env, cpu_id, tachyum_pmu_emulator.active(cpu_id));
#else
    generic_write(SPR_FN_WRITE_ARGS);
#endif
}

#if defined(CONFIG_USER_ONLY)

/*
 * Return time for Qemu-user build. Qemu-system build takes time from
 * "tachyum_timer", which counts the same TACHYUM_TIME_FREQ ticks, so a guest
 * reading UTIME sees the same timebase either way.
 */
static inline SPR_FN_READ(xTIME_read)
{
    return tachyum_time_ticks();
}

static inline SPR_FN_WRITE(csr_write)
{
    generic_write(SPR_FN_WRITE_ARGS);
}

#else

static void turn_off_hw_debugging(CPUTACHYUMState *env)
{
    for (int idx = 0; idx < TACHYUM_HW_BREAKPOINT_NUMBER; idx++) {
        tachyum_breakpoint_remove(env, idx);
    }
    for (int idx = 0; idx < TACHYUM_HW_WATCHPOINT_NUMBER; idx++) {
        tachyum_watchpoint_remove(env, idx);
    }
}

static void turn_on_hw_debugging(CPUTACHYUMState *env)
{
    uint64_t ctrl = env->spr[CSR_KBPCTR];
    for (int idx = 0; idx < TACHYUM_HW_BREAKPOINT_NUMBER; idx++) {
        update_breakpoint(env, ctrl, idx, env->spr[CSR_KBPT0 + idx] & HW_BPT_ADDR_MASK);
    }

    ctrl = env->spr[CSR_KWPCTR];
    for (int idx = 0; idx < TACHYUM_HW_WATCHPOINT_NUMBER; idx++) {
        update_watchpoint(env, ctrl, idx, env->spr[CSR_KWPT0 + idx]);
    }
}

extern const struct TachyumCtrSet ctrset[];
static inline SPR_FN_WRITE(xIRQLM_write)
{
    generic_write(SPR_FN_WRITE_ARGS);
    tachyum_irql_t irql = FIELD_EX64(env->spr[regno], xIRQLM, IRQLM);
    TachyumCtrId ctrid = regno == CSR_KIRQLM ? CTRSET_KERN : CTRSET_HYPV;

    /* TODO: update timer and IPI ? */
    if (tachyum_cpu_has_tic(env))
        tachyum_tic_update_prio_thld(env, irql, env->spr[CSR_HGID]);
    if (tachyum_cpu_has_ipi(env))
        tachyum_ipi_update_prio_thld(env, irql, env->spr[CSR_HGID]);
    if (tachyum_cpu_has_timer(env))
        tachyum_timer_update_prio_thld(env, irql, ctrset[ctrid].cpl);
}

static inline SPR_FN_WRITE(xIEND_write)
{
    if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
        uint64_t isr = ASSEMBLE_xISR_RWX(V_VIRT, F_PRIV_REG, ISR_MTS_RWX);
        tachyum_raise_full_exception_to_lvl(env, isr, GETPC(), GETPC(), HYPV_LVL);
    } else {
        TachyumCtrId ctrid = regno == CSR_KIEND ? CTRSET_KERN : CTRSET_HYPV;

        switch (regno) {
            case CSR_KIEND:
                ctrid = CTRSET_KERN;
                break;
            case CSR_HIEND:
                ctrid = CTRSET_HYPV;
                break;
            case CSR_SIEND:
                ctrid = CTRSET_SYSM;
                break;
            default:
                printf("Unsupported regno %ld for IEND\n", regno);
                exit(1);
        }

        /* Keep value for debugger */
        generic_write(SPR_FN_WRITE_ARGS);

        /* TODO: how to decide source for nested interrupts */
        switch (FIELD_EX64(value, xISR, VECTOR)) {
            case V_EXTINT:
                if (FIELD_EX64(value, xISR, ORDER) != I_NMI)
                    tachyum_tic_eoi(env, value, env->spr[CSR_HGID]);
                break;
            case V_IPI0:
            case V_IPI1:
            case V_IPI2:
            case V_IPI3:
            case V_TIMER:
            case V_MCR:
            case V_CMC:
            case V_ERR:
            case V_TILE_UART0:
            case V_TILE_UART1:
                break;
            case V_PERF:
                tachyum_pmu_eoi(env);
                break;
            default:
                printf("Qemu: Unsupported IRQ vector 0x%lx \n", value);
                exit(1);
        }

        /* Restore previous priority on EOI */
        tachyum_lic_restore_cpuirql(env, &ctrset[ctrid]);
    }
}

static inline SPR_FN_READ(xIRQ_read)
{
    if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
        uint64_t isr = ASSEMBLE_xISR_RWX(V_VIRT, F_PRIV_REG, ISR_MFS_RWX);
        tachyum_raise_full_exception_to_lvl(env, isr, GETPC(), GETPC(), HYPV_LVL);
        return ~(0UL);
    } else {
        TachyumCtrId ctrid = regno == CSR_KIRQ ? CTRSET_KERN : CTRSET_HYPV;
        uint64_t result;

        target_ulong irq_prio = PRIO_IDLE;
        target_ulong irq_num = IRQ_NONE;

        /* In case of valid interrupt number raise IRQL */
        if (tachyum_tic_claim(env, &irq_num, &irq_prio, env->spr[CSR_HGID])) {
            /* Set IQRL according to external irq */
            tachyum_lic_raise_cpuirql(env, irq_prio, &ctrset[ctrid]);
        }

        /* Set valid KIRQL to valid IRQ number or 'spurious' or 'none' - that is returned by peripheral */
        result = FIELD_DP64(env->spr[regno], xIRQ, IRQ, irq_num);
        env->spr[regno] = result;

        return result;
    }
}

static inline SPR_FN_READ(xTIME_read)
{
    /* Sync times */
    // TODO STIME_OFS
    env->spr[CSR_HTIME] = tachyum_timer_read_time();
    env->spr[CSR_STIME] = env->spr[CSR_HTIME];
    env->spr[CSR_KTIME] = env->spr[CSR_HTIME] + env->spr[CSR_HTIMEOFS];
    env->spr[CSR_UTIME] = env->spr[CSR_KTIME] + env->spr[CSR_KTIMEOFS];
    return generic_read(SPR_FN_READ_ARGS);
}

/* Notify tic, ipi, timer that CPU changes IE flag */
static inline void tachyum_cpu_notify_ie_update(CPUTACHYUMState *env, bool irq_enabled)
{
    enum TachyumPrivLvl cpl = tachyum_cpl(env);
    // TODO: move 'tachyum_is_in_guest(env, cpl)' to HGID
    if (tachyum_cpu_has_tic(env))
        tachyum_tic_update_cpu_ie(env, irq_enabled, env->spr[CSR_HGID]);
    if (tachyum_cpu_has_ipi(env) && !tachyum_is_in_guest(env, cpl))
        tachyum_ipi_update_cpu_ie(env, irq_enabled, cpl);
    if (tachyum_cpu_has_timer(env))
        tachyum_timer_update_cpu_ie(env, irq_enabled, cpl);
    if (tachyum_cpu_has_mcrgen(env)  && !tachyum_is_in_guest(env, cpl))
        tachyum_mcrgen_update_cpu_ie(env, irq_enabled, cpl);
    if (tachyum_cpu_has_pmu(env))
        tachyum_pmu_update_cpu_ie(env, irq_enabled, cpl);
}

void tachyum_change_state_complete(CPUTACHYUMState *env, TachyumCPL src_lvl, TachyumCPL dst_lvl, bool in_exc)
{
    if (tachyum_cpu_has_tic(env))
        tachyum_tic_change_state_complete(env, src_lvl, dst_lvl, in_exc);
    if (tachyum_cpu_has_ipi(env))
        tachyum_ipi_change_state_complete(env, src_lvl, dst_lvl, in_exc);
    if (tachyum_cpu_has_timer(env))
        tachyum_timer_change_state_complete(env, src_lvl, dst_lvl, in_exc);
    if (tachyum_cpu_has_mcrgen(env))
        tachyum_mcrgen_change_state_complete(env, src_lvl, dst_lvl, in_exc);
    if (tachyum_cpu_has_pmu(env))
        tachyum_pmu_change_state_complete(env, src_lvl, dst_lvl, in_exc);
}

/* Must be called after change on CSR.IE */
void tachyum_cpu_sync_ie_update(CPUTACHYUMState *env)
{
    tachyum_cpu_notify_ie_update(env, tachyum_interruptable_at_cpl(env, tachyum_cpl(env)));
}

/* Must be called after change on CSR.DE */
void tachyum_cpu_sync_de_update(CPUTACHYUMState *env)
{
    if (env->spr[CSR_CSR] & R_xCSR_DE_MASK)
        turn_on_hw_debugging(env);
    else
        turn_off_hw_debugging(env);
}

static inline SPR_FN_WRITE(csr_write)
{
    target_ulong diff = env->spr[regno] ^ value;
    generic_write(SPR_FN_WRITE_ARGS);

    /* Update Timer enable if IE bit changed */
    if (diff & R_xCSR_IE_MASK)
        tachyum_cpu_sync_ie_update(env);
    if (diff & R_xCSR_DE_MASK)
        tachyum_cpu_sync_de_update(env);
}

static inline target_ulong spr_has_access(CPUTACHYUMState *env, target_ulong level)
{
    return likely((env->spr[CSR_CSR] & R_xCSR_CPL_MASK) <= level);
}

static SPR_FN_WRITE(xTIMER_write)
{
    generic_write(SPR_FN_WRITE_ARGS);
    switch (regno) {
        case CSR_KTIMER:
            tachyum_timer_update_timer(env_archcpu(env), value - env->spr[CSR_HTIMEOFS], KERN_LVL);
        break;
        case CSR_HTIMER:
            tachyum_timer_update_timer(env_archcpu(env), value, HYPV_LVL);
        break;
        case CSR_STIMER:
            tachyum_timer_update_timer(env_archcpu(env), value, SYSM_LVL);
        break;
        default:
            g_assert_not_reached();
        break;
    }
}

static inline SPR_FN_READ(xMMU_read)
{
    if (!tachyum_feature(env, TACHYUM_FEATURE_MMU)) {
        printf("TP has no MMU!!!");
        tachyum_raise_isr_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL,
            F_PRIV_REG, R_xISR_WRITE_MASK), GETPC());
        return 0;
    }
    return generic_read(SPR_FN_READ_ARGS);
}

/*
 * Writing the page-table root pointer intentionally does not flush the
 * softTLB: software must PURGE before it repoints a live ASID. See the
 * invalidation-contract comment above tachyum_env_mmu_index() in cpu_helper.c.
 */
static inline SPR_FN_WRITE(xMMU_write)
{
    if (!tachyum_feature(env, TACHYUM_FEATURE_MMU)) {
        printf("TP has no MMU!!!");
        tachyum_raise_isr_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL,
            F_PRIV_REG, R_xISR_WRITE_MASK), GETPC());
        return;
    }
    generic_write(SPR_FN_WRITE_ARGS);
}

static inline SPR_FN_WRITE(xTIMEC_write)
{
    TachyumCPL at_cpl;

    generic_write(SPR_FN_WRITE_ARGS);
    if (!tachyum_cpu_has_timer(env))
        return;

    switch (regno) {
        case CSR_STIMEC:    at_cpl = SYSM_LVL; break;
        case CSR_HTIMEC:    at_cpl = HYPV_LVL; break;
        case CSR_KTIMEC:    at_cpl = KERN_LVL; break;
        default:            g_assert_not_reached();
    }

    tachyum_timer_update_timec(env, env->spr[regno], at_cpl);
}

static inline SPR_FN_WRITE(xIVT_write)
{
    if (value & 1) {
        printf("xIVT write is not aligned !!!");
        tachyum_raise_isr_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL,
            F_PRIV_REG, R_xISR_WRITE_MASK), GETPC());
        return;
    }
    generic_write(SPR_FN_WRITE_ARGS);
}

static inline SPR_FN_WRITE(xMCR_control_write)
{
    if (tachyum_cpu_has_mcrgen(env))
        tachyum_mcrgen_update_mcr_control(env, value);
}

static inline SPR_FN_WRITE(mcr_inj_write) {
    generic_write(SPR_FN_WRITE_ARGS); // for GDB
    tachyum_mcrgen_inj_write(env, regno, value);
}

static inline SPR_FN_READ(mcr_inj_read) {
    uint64_t value = tachyum_mcrgen_inj_read(env, regno);
    env->spr[regno] = value; // for GDB
    return value;
}

static inline SPR_FN_WRITE(xUART_write)
{
    if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
        uint64_t isr = ASSEMBLE_xISR_RWX(V_VIRT, F_PRIV_REG, ISR_MTS_RWX);
        tachyum_raise_full_exception_to_lvl(env, isr, GETPC(), GETPC(), HYPV_LVL);
    } else {
        switch (regno) {
            case CSR_KUART0: env->spr[regno] = tachyum_tile_uart_write(env, 0, value); break;
            case CSR_KUART1: env->spr[regno] = tachyum_tile_uart_write(env, 1, value); break;
            default: g_assert_not_reached();
        }
    }
}

static inline SPR_FN_WRITE(xRESET_write)
{
    /* Value will be used to determine P_VECTOR during warm reset */
    generic_write(SPR_FN_WRITE_ARGS);

    if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
        uint64_t isr = ASSEMBLE_xISR_RWX(V_VIRT, F_PRIV_REG, ISR_MTS_RWX);
        tachyum_raise_full_exception_to_lvl(env, isr, GETPC(), GETPC(), HYPV_LVL);
    } else {
        switch (FIELD_EX64(env->spr[regno], xRESET, ACTION)) {
            case POWER_OFF:
                qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
                break;
            case P_RESET:
            case P_MCR:
            case P_INIT:
            case P_PMI:
                qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
                break;
        }
    }
}

static inline SPR_FN_WRITE(kipicr_write)
{
    TachyumCPL current_cpl = tachyum_cpl(env);

    if (tachyum_is_in_guest(env, current_cpl)) {
        uint64_t isr = ASSEMBLE_xISR_RWX(V_VIRT, F_PRIV_REG, ISR_MTS_RWX);
        tachyum_raise_full_exception_to_lvl(env, isr, GETPC(), GETPC(), HYPV_LVL);
    } else {
        generic_write(SPR_FN_WRITE_ARGS);
        // do not set peripheral when writing from 'hypv' on behalf of 'guest'
        if (!tachyum_is_in_native_hypervisor(env, current_cpl) || regno != CSR_KICMCR)
            if (tachyum_cpu_has_ipi(env))
                tachyum_ipi_update_kipicr(env, value);
    }
}

static inline SPR_FN_WRITE(kicmcr_write)
{
    TachyumCPL current_cpl = tachyum_cpl(env);

    if (tachyum_is_in_guest(env, current_cpl)) {
        uint64_t isr = ASSEMBLE_xISR_RWX(V_VIRT, F_PRIV_REG, ISR_MTS_RWX);
        tachyum_raise_full_exception_to_lvl(env, isr, GETPC(), GETPC(), HYPV_LVL);
    } else {
        generic_write(SPR_FN_WRITE_ARGS);
        // do not set peripheral when writing from 'hypv' on behalf of 'guest'
        if (!tachyum_is_in_native_hypervisor(env, current_cpl) || regno != CSR_KICMCR)
            if (tachyum_cpu_has_mcrgen(env))
                tachyum_mcrgen_update_icmcr(env, value);
    }
}

static inline SPR_FN_READ(xUART_read)
{
    if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
        uint64_t isr = ASSEMBLE_xISR_RWX(V_VIRT, F_PRIV_REG, ISR_MFS_RWX);
        tachyum_raise_full_exception_to_lvl(env, isr, GETPC(), GETPC(), HYPV_LVL);
        return 0;
    } else {
        switch (regno) {
            case CSR_KUART0:  env->spr[regno] = tachyum_tile_uart_read(env, 0, true);  break;
            case CSR_KUARTP0: env->spr[regno] = tachyum_tile_uart_read(env, 0, false); break;
            case CSR_KUART1:  env->spr[regno] = tachyum_tile_uart_read(env, 1, true);  break;
            case CSR_KUARTP1: env->spr[regno] = tachyum_tile_uart_read(env, 1, false); break;
            default: g_assert_not_reached();
        }
        /* keep the last value in register for debug purpose */
        return generic_read(SPR_FN_READ_ARGS);
    }
}

static inline SPR_FN_WRITE(wdt_write)
{
    if (env->dev_wdt)
        tachyum_wdt_write_kwdt(env->dev_wdt, value);
}

static inline SPR_FN_WRITE(wdtc_write)
{
    if (env->dev_wdt)
        tachyum_wdt_write_kwdtc(env->dev_wdt, value);
}

static inline SPR_FN_READ(wdt_read)
{
    return env->dev_wdt ? tachyum_wdt_read_kwdt(env->dev_wdt) : 0;
}

static inline SPR_FN_READ(wdtc_read)
{
    return env->dev_wdt ? tachyum_wdt_read_kwdtc(env->dev_wdt) : 0;
}

#endif

static inline SPR_FN_WRITE(fcsr_write)
{
    tachyum_cpu_set_fcsr(env, value);
    generic_write(SPR_FN_WRITE_ARGS);
}

static inline SPR_FN_READ(fcsr_read)
{
    env->spr[regno] = tachyum_cpu_get_fcsr(env);
    return generic_read(SPR_FN_READ_ARGS);
}

static inline SPR_FN_WRITE(uvcr_write)
{
    /*
     * UVCR.VL vector width encoding:
     *   0=128b, 1=256b, 2=512b, 3=1024b, 4=2048b, 5=4096b
     * Current HW implements 256b..1024b only; 128b and 2048b and above are
     * reserved for future expansion, and a build narrower than 1024b caps the
     * range further (see UVCR_VL_MAX).  Writing a refused encoding faults and
     * leaves both UVCR and the current vector length untouched.
     */
    if (value < UVCR_VL_MIN || value > UVCR_VL_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR,
            "Reserved value %ld written to UVCR.VL PC: 0x%lx\n", value, GETPC());
        tachyum_raise_isr_exception(env,
            ASSEMBLE_xISR_RWX(V_GENERAL, F_ILL_OP, R_xISR_WRITE_MASK), GETPC());
    }
    tachyum_set_vec_size(env, value);
    generic_write(SPR_FN_WRITE_ARGS);
}

#if !defined(CONFIG_USER_ONLY)

#define SPR_HK_SEL(h, k, flags)                                 \
    (!((flags) & R_SPRFLAG_NON_REDIRECTABLE_MASK) &&            \
     (env->spr[CSR_HSVR] & R_xSVR_KHR_MASK) ? (h) : (k))

#define SPR_R(iregno, regno, read_fn, access)                   \
    case (iregno):                                              \
    if (spr_has_access(env, access))                            \
        return read_fn(env, access, regno);                     \
    goto access_err;                                            \
    break;
#define SPR_W(iregno, regno, write_fn, access, value)           \
    case (iregno):                                              \
    if (spr_has_access(env, access))                            \
        write_fn(env, access, regno, value);                    \
    else                                                        \
        goto access_err;                                        \
    break;
#define SPR_R_USER(regno, read_fn)                              \
    SPR_R(regno, regno, read_fn, USER_LVL)
#define SPR_W_USER(regno, write_fn, value)                      \
    SPR_W(regno, regno, write_fn, USER_LVL, value)
#define SPR_R_KERN(regno, read_fn, hyp_regno, flags)            \
    SPR_R(regno, SPR_HK_SEL(hyp_regno, regno, flags),           \
            read_fn, SPR_HK_SEL(HYPV_LVL, KERN_LVL, flags))
#define SPR_W_KERN(regno, write_fn, value, hyp_regno, flags)    \
    SPR_W(regno, SPR_HK_SEL(hyp_regno, regno, flags), write_fn, \
            SPR_HK_SEL(HYPV_LVL, KERN_LVL, flags), value)
#define SPR_R_HYPV(regno, read_fn)                              \
    SPR_R(regno, regno, read_fn, HYPV_LVL)
#define SPR_W_HYPV(regno, write_fn, value)                      \
    SPR_W(regno, regno, write_fn, HYPV_LVL, value)
#define SPR_R_SYSM(regno, read_fn)                              \
    SPR_R(regno, regno, read_fn, SYSM_LVL)
#define SPR_W_SYSM(regno, write_fn, value)                      \
    SPR_W(regno, regno, write_fn, SYSM_LVL, value)
#else
#define SPR_R(regno, read_fn, access)                           \
    case (regno):                                               \
        return read_fn(env, USER_LVL, regno);                   \
    break;
#define SPR_W(regno, write_fn, access, value)                   \
    case (regno):                                               \
        write_fn(env, USER_LVL, regno, value);                  \
    break;
#define SPR_R_USER(regno, read_fn)                              \
    SPR_R(regno, read_fn, USER_LVL)
#define SPR_W_USER(regno, write_fn, value)                      \
    SPR_W(regno, write_fn, USER_LVL, value)
#endif

#if !defined(CONFIG_USER_ONLY)
static inline bool has_access_by_sprflags(CPUTACHYUMState *env, target_ulong flags)
{
    /* Non-redirecable instructions can be executed only at HYPV level */
    return !(flags & R_SPRFLAG_NON_REDIRECTABLE_MASK) || spr_has_access(env, HYPV_LVL);
}
#endif

/*
 * Special register write insn
 */
// XXX - whence is unused
void csr_write_helper(CPUTACHYUMState *env, target_ulong val_to_write,
        target_ulong csrno, target_ulong whence, target_ulong flags)
{
#if !defined(CONFIG_USER_ONLY)
    if (!has_access_by_sprflags(env, flags)) {
        tachyum_raise_priv_insn_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL,
            F_PRIV_OP, R_xISR_WRITE_MASK), GETPC());
        return;
    }
#endif

    switch (csrno) {
    /* Common regs */
    SPR_W_USER(CSR_RSP,  generic_write, val_to_write);
    SPR_W_USER(CSR_FCSR, fcsr_write,    val_to_write);
    SPR_W_USER(CSR_CSR,  csr_write,     val_to_write);
    /* Userspace regs*/
    SPR_W_USER(CSR_UVCR, uvcr_write,    val_to_write);
#if !defined(CONFIG_USER_ONLY)
    /* Performance monitoring unit */
    SPR_W_KERN(CSR_KPMEC0, pmu_write, val_to_write, CSR_KPMEC0, flags);
    SPR_W_KERN(CSR_KPMEC1, pmu_write, val_to_write, CSR_KPMEC1, flags);
    SPR_W_KERN(CSR_KPMEC2, pmu_write, val_to_write, CSR_KPMEC2, flags);
    SPR_W_KERN(CSR_KPMEC3, pmu_write, val_to_write, CSR_KPMEC3, flags);
    SPR_W_KERN(CSR_KPMED0, pmu_write, val_to_write, CSR_KPMED0, flags);
    SPR_W_KERN(CSR_KPMED1, pmu_write, val_to_write, CSR_KPMED1, flags);
    SPR_W_KERN(CSR_KPMED2, pmu_write, val_to_write, CSR_KPMED2, flags);
    SPR_W_KERN(CSR_KPMED3, pmu_write, val_to_write, CSR_KPMED3, flags);
    SPR_W_KERN(CSR_KPMF_REF_CLOCK, pmu_write, val_to_write, CSR_KPMF_REF_CLOCK, flags);
    SPR_W_KERN(CSR_KPMF_CPU_CYCLES, pmu_write, val_to_write, CSR_KPMF_CPU_CYCLES, flags);
    SPR_W_KERN(CSR_KPMF_INSTRUCTIONS, pmu_write, val_to_write, CSR_KPMF_INSTRUCTIONS, flags);
    SPR_W_KERN(CSR_KPMGS, pmu_write, val_to_write, CSR_KPMGS, flags);
    SPR_W_KERN(CSR_KPMGC, pmu_write, val_to_write, CSR_KPMGC, flags);
    SPR_W_KERN(CSR_KPMFC, pmu_write, val_to_write, CSR_KPMFC, flags);
    SPR_W_KERN(CSR_KPERFC, pmu_write, val_to_write, CSR_KPERFC, flags);
    /* Kernel regs */
    SPR_W_KERN(CSR_KWDT, wdt_write, val_to_write, CSR_KWDT, flags);
    SPR_W_KERN(CSR_KWDTC, wdtc_write, val_to_write, CSR_KWDTC, flags);
    SPR_W_KERN(CSR_KXDCSR, generic_write, val_to_write, CSR_HXDCSR, flags);
    SPR_W_KERN(CSR_KXCSR, generic_write, val_to_write, CSR_HXCSR, flags);
    SPR_W_KERN(CSR_KXIP, generic_write, val_to_write, CSR_HXIP, flags);
    SPR_W_KERN(CSR_KASID, kasid_write, val_to_write, CSR_KASID, flags);
    SPR_W_KERN(CSR_KIPICR, kipicr_write, val_to_write, CSR_HIPICR, flags);
    SPR_W_KERN(CSR_KICMCR, kicmcr_write, val_to_write, CSR_HICMCR, flags);
    SPR_W_KERN(CSR_KRESET, xRESET_write, val_to_write, CSR_KRESET, flags);
    SPR_W_KERN(CSR_KUART0, xUART_write, val_to_write, CSR_KUART0, flags);
    SPR_W_KERN(CSR_KUART1, xUART_write, val_to_write, CSR_KUART1, flags);
    SPR_W_KERN(CSR_KIE0CR, generic_write, val_to_write, CSR_KIE0CR, flags);
    SPR_W_KERN(CSR_KIE1CR, generic_write, val_to_write, CSR_KIE1CR, flags);
    SPR_W_KERN(CSR_KCSR, generic_write, val_to_write, CSR_HCSR, flags);
    SPR_W_KERN(CSR_KDCSR, generic_write, val_to_write, CSR_HDCSR, flags);
    SPR_W_KERN(CSR_KGCR, generic_write, val_to_write, CSR_HGCR, flags);
    SPR_W_KERN(CSR_KTP, generic_write, val_to_write, CSR_HTP, flags);
    SPR_W_KERN(CSR_KMAR, generic_write, val_to_write, CSR_HMAR, flags);
    SPR_W_KERN(CSR_KTMP0, generic_write, val_to_write, CSR_HTMP0, flags);
    SPR_W_KERN(CSR_KISR, generic_virt_write, val_to_write, CSR_HISR, flags);
    SPR_W_KERN(CSR_KESR, generic_virt_write, val_to_write, CSR_HESR, flags);
    SPR_W_KERN(CSR_KIP, generic_write, val_to_write, CSR_HIP, flags);
    SPR_W_KERN(CSR_KIVT, xIVT_write, val_to_write, CSR_HIVT, flags);
    SPR_W_KERN(CSR_KIFA, generic_virt_write, val_to_write, CSR_HIFA, flags);
    SPR_W_KERN(CSR_KIEND, xIEND_write, val_to_write, CSR_HIEND, flags);
    SPR_W_KERN(CSR_KIPU_FCR, generic_write, val_to_write, CSR_KIPU_FCR, flags);
    SPR_W_KERN(CSR_KIPU_FSR, generic_write, val_to_write, CSR_KIPU_FSR, flags);
    SPR_W_KERN(CSR_KIPU_FVA, generic_write, val_to_write, CSR_KIPU_FVA, flags);
    SPR_W_KERN(CSR_KIPU_FPA, generic_write, val_to_write, CSR_KIPU_FPA, flags);
    SPR_W_KERN(CSR_KIPU_ECR, generic_write, val_to_write, CSR_KIPU_ECR, flags);
    SPR_W_KERN(CSR_KIPU_ESR, generic_write, val_to_write, CSR_KIPU_ESR, flags);
    SPR_W_KERN(CSR_KIPU_EMSR, generic_write, val_to_write, CSR_KIPU_EMSR, flags);
    SPR_W_KERN(CSR_KIPU_EVA, generic_write, val_to_write, CSR_KIPU_EVA, flags);
    SPR_W_KERN(CSR_KIPU_DVA, generic_write, val_to_write, CSR_KIPU_DVA, flags);
    SPR_W_KERN(CSR_KIPU_DPA, generic_write, val_to_write, CSR_KIPU_DPA, flags);
    SPR_W_KERN(CSR_KIPU_BRT, generic_write, val_to_write, CSR_KIPU_BRT, flags);
    SPR_W_KERN(CSR_KIRQLM, xIRQLM_write, val_to_write, CSR_HIRQLM, flags);
    SPR_W_KERN(CSR_KIRQL, generic_write, val_to_write, CSR_HIRQL, flags);
    SPR_W_KERN(CSR_KTIMER, xTIMER_write, val_to_write, CSR_HTIMER, flags);
    SPR_W_KERN(CSR_KINST, generic_write, val_to_write, CSR_KINST, flags);
    SPR_W_KERN(CSR_KMMU, xMMU_write, val_to_write, CSR_HMMU, flags);
    SPR_W_KERN(CSR_KUMMU, xMMU_write, val_to_write, CSR_HUMMU, flags);
    SPR_W_KERN(CSR_KTIMEOFS, generic_write, val_to_write, CSR_HTIMEOFS, flags); /* TODO: check < KTIME ? */
    SPR_W_KERN(CSR_KTIMEC, xTIMEC_write, val_to_write, CSR_HTIMEC, flags);
    SPR_W_KERN(CSR_KWPCTR, csr_write_debug_reg_helper, val_to_write, CSR_KWPCTR, flags);
    SPR_W_KERN(CSR_KBPCTR, csr_write_debug_reg_helper, val_to_write, CSR_KBPCTR, flags);
    SPR_W_KERN(CSR_KBPT0, csr_write_debug_reg_helper, val_to_write, CSR_KBPT0, flags);
    SPR_W_KERN(CSR_KBPT1, csr_write_debug_reg_helper, val_to_write, CSR_KBPT1, flags);
    SPR_W_KERN(CSR_KBPT2, csr_write_debug_reg_helper, val_to_write, CSR_KBPT2, flags);
    SPR_W_KERN(CSR_KBPT3, csr_write_debug_reg_helper, val_to_write, CSR_KBPT3, flags);
    SPR_W_KERN(CSR_KWPT0, csr_write_debug_reg_helper, val_to_write, CSR_KWPT0, flags);
    SPR_W_KERN(CSR_KWPT1, csr_write_debug_reg_helper, val_to_write, CSR_KWPT1, flags);
    SPR_W_KERN(CSR_KWPT2, csr_write_debug_reg_helper, val_to_write, CSR_KWPT2, flags);
    SPR_W_KERN(CSR_KWPT3, csr_write_debug_reg_helper, val_to_write, CSR_KWPT3, flags);
    SPR_W_KERN(CSR_KDBGST, generic_write, val_to_write, CSR_KDBGST, flags);
    SPR_W_KERN(CSR_KIRQP0, generic_write, val_to_write, CSR_HIRQP0, flags);
    SPR_W_KERN(CSR_KIRQP1, generic_write, val_to_write, CSR_HIRQP1, flags);
    SPR_W_KERN(CSR_KIRQP2, generic_write, val_to_write, CSR_HIRQP2, flags);
    SPR_W_KERN(CSR_KIRQP3, generic_write, val_to_write, CSR_HIRQP3, flags);
    SPR_W_KERN(CSR_MCR_CONTROL, xMCR_control_write, val_to_write, CSR_MCR_CONTROL, flags);
    SPR_W_KERN(CSR_MCR0_CONTROL, generic_write, val_to_write, CSR_MCR0_CONTROL, flags);
    SPR_W_KERN(CSR_MCR0_STATUS, generic_write, val_to_write, CSR_MCR0_STATUS, flags);
    SPR_W_KERN(CSR_MCR0_ADDRESS, generic_write, val_to_write, CSR_MCR0_ADDRESS, flags);
    SPR_W_KERN(CSR_MCR0_ADDR_INFO, generic_write, val_to_write, CSR_MCR0_ADDR_INFO, flags);
    SPR_W_KERN(CSR_MCR0_CORRECTED, generic_write, val_to_write, CSR_MCR0_CORRECTED, flags);
    SPR_W_KERN(CSR_MCR1_CONTROL, generic_write, val_to_write, CSR_MCR1_CONTROL, flags);
    SPR_W_KERN(CSR_MCR1_STATUS, generic_write, val_to_write, CSR_MCR1_STATUS, flags);
    SPR_W_KERN(CSR_MCR1_ADDRESS, generic_write, val_to_write, CSR_MCR1_ADDRESS, flags);
    SPR_W_KERN(CSR_MCR1_ADDR_INFO, generic_write, val_to_write, CSR_MCR1_ADDR_INFO, flags);
    SPR_W_KERN(CSR_MCR1_CORRECTED, generic_write, val_to_write, CSR_MCR1_CORRECTED, flags);
    SPR_W_KERN(CSR_MCR2_CONTROL, generic_write, val_to_write, CSR_MCR2_CONTROL, flags);
    SPR_W_KERN(CSR_MCR2_STATUS, generic_write, val_to_write, CSR_MCR2_STATUS, flags);
    SPR_W_KERN(CSR_MCR2_ADDRESS, generic_write, val_to_write, CSR_MCR2_ADDRESS, flags);
    SPR_W_KERN(CSR_MCR2_ADDR_INFO, generic_write, val_to_write, CSR_MCR2_ADDR_INFO, flags);
    SPR_W_KERN(CSR_MCR2_CORRECTED, generic_write, val_to_write, CSR_MCR2_CORRECTED, flags);
    SPR_W_KERN(CSR_MCR2_INJC0, mcr_inj_write, val_to_write, CSR_MCR2_INJC0, flags);
    SPR_W_KERN(CSR_MCR2_INJC1, mcr_inj_write, val_to_write, CSR_MCR2_INJC1, flags);
    SPR_W_KERN(CSR_MCR2_INJS, mcr_inj_write, val_to_write, CSR_MCR2_INJS, flags);
    SPR_W_KERN(CSR_MCR3_CONTROL, generic_write, val_to_write, CSR_MCR3_CONTROL, flags);
    SPR_W_KERN(CSR_MCR3_STATUS, generic_write, val_to_write, CSR_MCR3_STATUS, flags);
    SPR_W_KERN(CSR_MCR3_ADDRESS, generic_write, val_to_write, CSR_MCR3_ADDRESS, flags);
    SPR_W_KERN(CSR_MCR3_ADDR_INFO, generic_write, val_to_write, CSR_MCR3_ADDR_INFO, flags);
    SPR_W_KERN(CSR_MCR3_CORRECTED, generic_write, val_to_write, CSR_MCR3_CORRECTED, flags);
    SPR_W_KERN(CSR_MCR4_CONTROL, generic_write, val_to_write, CSR_MCR4_CONTROL, flags);
    SPR_W_KERN(CSR_MCR4_STATUS, generic_write, val_to_write, CSR_MCR4_STATUS, flags);
    SPR_W_KERN(CSR_MCR4_ADDRESS, generic_write, val_to_write, CSR_MCR4_ADDRESS, flags);
    SPR_W_KERN(CSR_MCR4_ADDR_INFO, generic_write, val_to_write, CSR_MCR4_ADDR_INFO, flags);
    SPR_W_KERN(CSR_MCR4_CORRECTED, generic_write, val_to_write, CSR_MCR4_CORRECTED, flags);
    SPR_W_KERN(CSR_MCR5_CONTROL, generic_write, val_to_write, CSR_MCR5_CONTROL, flags);
    SPR_W_KERN(CSR_MCR5_STATUS, generic_write, val_to_write, CSR_MCR5_STATUS, flags);
    SPR_W_KERN(CSR_MCR5_ADDRESS, generic_write, val_to_write, CSR_MCR5_ADDRESS, flags);
    SPR_W_KERN(CSR_MCR5_ADDR_INFO, generic_write, val_to_write, CSR_MCR5_ADDR_INFO, flags);
    SPR_W_KERN(CSR_MCR5_CORRECTED, generic_write, val_to_write, CSR_MCR5_CORRECTED, flags);
    /* Kernel RO registers writable by hypervisor */
    SPR_W_HYPV(CSR_KCORE, generic_privilege_write, val_to_write);
    /* Hypervisor regs */
    SPR_W_HYPV(CSR_HXDCSR, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HXCSR, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HXIP, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HTIMEOFS, generic_write, val_to_write);  /* TODO: check < HTIME ? */
    SPR_W_HYPV(CSR_HIPICR, kipicr_write, val_to_write);
    SPR_W_HYPV(CSR_HICMCR, kicmcr_write, val_to_write);
    SPR_W_HYPV(CSR_HTP, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HTMP0, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HIP, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HISR, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HESR, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HIFA, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HCSR, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HDCSR, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HIVT, xIVT_write, val_to_write);
    SPR_W_HYPV(CSR_HKIVT, xIVT_write, val_to_write);
    SPR_W_HYPV(CSR_HGCR, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HMMU, xMMU_write, val_to_write);
    SPR_W_HYPV(CSR_HUMMU, xMMU_write, val_to_write);
    SPR_W_HYPV(CSR_HSVR, hsvr_write, val_to_write);
    SPR_W_HYPV(CSR_HTIMER, xTIMER_write, val_to_write);
    SPR_W_HYPV(CSR_HTIMEC, xTIMEC_write, val_to_write);
    SPR_W_HYPV(CSR_HIRQLM, xIRQLM_write, val_to_write);
    SPR_W_HYPV(CSR_HIRQL, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HIEND, xIEND_write, val_to_write);
    SPR_W_USER(CSR_HSMMU, generic_write_nocheck, val_to_write);
    SPR_W_HYPV(CSR_HPERFC, generic_write_nocheck, val_to_write);
    SPR_W_HYPV(CSR_HGID, hgid_write, val_to_write);
    SPR_W_HYPV(CSR_HKMMU, xMMU_write, val_to_write);
    SPR_W_HYPV(CSR_HIRQP0, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HIRQP1, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HIRQP2, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HIRQP3, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HMAR, generic_write, val_to_write);
    /* System Management Mode */
    SPR_W_SYSM(CSR_SCSR, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SDCSR, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SGCR, generic_write, val_to_write);
    SPR_W_SYSM(CSR_STIMER, xTIMER_write, val_to_write);
    SPR_W_SYSM(CSR_STP, generic_write, val_to_write);
    SPR_W_SYSM(CSR_STMP0, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIP, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIFA, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIVT, xIVT_write, val_to_write);
    SPR_W_SYSM(CSR_SISR, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SESR, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIRQL, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIRQP0, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIRQP1, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIRQP2, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIRQP3, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIRQLM, xIRQLM_write, val_to_write);
    SPR_W_SYSM(CSR_STIMEC, xTIMEC_write, val_to_write);
    SPR_W_SYSM(CSR_SXIP, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SXIFA, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SXISR, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SXCSR, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SXDCSR, generic_write, val_to_write);
    SPR_W_SYSM(CSR_SIEND, xIEND_write, val_to_write);
	SPR_W_SYSM(CSR_SRESET, xRESET_write, val_to_write);

    /* Test registers */
    SPR_W_USER(CSR_UMCR_TST0, generic_write, val_to_write);
    SPR_W_USER(CSR_UMCR_TST1, generic_write, val_to_write);
    SPR_W_KERN(CSR_KMCR_TST0, generic_write, val_to_write, CSR_HMCR_TST0, flags);
    SPR_W_KERN(CSR_KMCR_TST1, generic_write, val_to_write, CSR_HMCR_TST1, flags);
    SPR_W_HYPV(CSR_HMCR_TST0, generic_write, val_to_write);
    SPR_W_HYPV(CSR_HMCR_TST1, generic_write, val_to_write);

    access_err:
        qemu_log_mask(LOG_GUEST_ERROR, "Write access denied. SPR: %ld PC: 0x%lx CSR: 0x%lx value: 0x%lx",
            csrno, GETPC(), env->spr[CSR_CSR], val_to_write);
        tachyum_raise_priv_insn_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL, F_PRIV_REG, R_xISR_WRITE_MASK), GETPC());
        break;
#endif
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "Unimplemented write of SPR %ld", csrno);
        tachyum_raise_isr_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL, F_PRIV_REG, R_xISR_WRITE_MASK), GETPC());
    }
}

/*
 * Special register read insn
 */
target_ulong csr_read_helper(CPUTACHYUMState *env, target_ulong csrno, target_ulong flags)
{
#if !defined(CONFIG_USER_ONLY)
    if (!has_access_by_sprflags(env, flags)) {
        tachyum_raise_priv_insn_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL,
            F_PRIV_OP, R_xISR_READ_MASK), GETPC());
        return 0;
    }
#endif

    switch (csrno) {
    /* Common regs */
    SPR_R_USER(CSR_RSP, generic_read);
    SPR_R_USER(CSR_FCSR, fcsr_read);
    SPR_R_USER(CSR_CSR, generic_read);
    /* Userspace regs*/
    SPR_R_USER(CSR_UTIME, xTIME_read);
    SPR_R_USER(CSR_UVCR, generic_read);

#if !defined(CONFIG_USER_ONLY)
    SPR_R_KERN(CSR_KCORE, generic_read, CSR_HCORE, flags);
    /* Performance monitoring unit */
    SPR_R_KERN(CSR_KPMEC0, pmu_read, CSR_KPMEC0, flags);
    SPR_R_KERN(CSR_KPMEC1, pmu_read, CSR_KPMEC1, flags);
    SPR_R_KERN(CSR_KPMEC2, pmu_read, CSR_KPMEC2, flags);
    SPR_R_KERN(CSR_KPMEC3, pmu_read, CSR_KPMEC3, flags);
    SPR_R_KERN(CSR_KPMED0, pmu_read, CSR_KPMED0, flags);
    SPR_R_KERN(CSR_KPMED1, pmu_read, CSR_KPMED1, flags);
    SPR_R_KERN(CSR_KPMED2, pmu_read, CSR_KPMED2, flags);
    SPR_R_KERN(CSR_KPMED3, pmu_read, CSR_KPMED3, flags);
    SPR_R_KERN(CSR_KPMF_REF_CLOCK, pmu_read, CSR_KPMF_REF_CLOCK, flags);
    SPR_R_KERN(CSR_KPMF_CPU_CYCLES, pmu_read, CSR_KPMF_CPU_CYCLES, flags);
    SPR_R_KERN(CSR_KPMF_INSTRUCTIONS, pmu_read, CSR_KPMF_INSTRUCTIONS, flags);
    SPR_R_KERN(CSR_KPMGS, pmu_read, CSR_KPMGS, flags);
    SPR_R_KERN(CSR_KPMGC, pmu_read, CSR_KPMGC, flags);
    SPR_R_KERN(CSR_KPMFC, pmu_read, CSR_KPMFC, flags);
    SPR_R_KERN(CSR_KPERFC, pmu_read, CSR_KPERFC, flags);
    /* Kernel regs */
    SPR_R_KERN(CSR_KWDT,    wdt_read, CSR_KWDT,  flags);
    SPR_R_KERN(CSR_KWDTC,   wdtc_read, CSR_KWDTC,  flags);
    SPR_R_KERN(CSR_KXDCSR,  generic_read, CSR_HXDCSR,  flags);
    SPR_R_KERN(CSR_KXCSR,   generic_read, CSR_HXCSR,   flags);
    SPR_R_KERN(CSR_KXIP,    generic_read, CSR_HXIP,    flags);
    SPR_R_KERN(CSR_KXIFA,   generic_read, CSR_HXIFA,   flags);
    SPR_R_KERN(CSR_KXISR,   generic_read, CSR_HXISR,   flags);
    SPR_R_KERN(CSR_KASID,   generic_read, CSR_KASID,   flags);
    SPR_R_KERN(CSR_KIPICR,  generic_read, CSR_HIPICR,  flags);
    SPR_R_KERN(CSR_KICMCR,  generic_read, CSR_HICMCR,  flags);
    SPR_R_KERN(CSR_KINST,   generic_read, CSR_KINST,   flags);
    SPR_R_KERN(CSR_KUART0,  xUART_read,   CSR_KUART0,  flags);
    SPR_R_KERN(CSR_KUARTP0, xUART_read,   CSR_KUARTP0, flags);
    SPR_R_KERN(CSR_KUART1,  xUART_read,   CSR_KUART1,  flags);
    SPR_R_KERN(CSR_KUARTP1, xUART_read,   CSR_KUARTP1, flags);
    SPR_R_KERN(CSR_KIE0CR, generic_read, CSR_KIE0CR, flags);
    SPR_R_KERN(CSR_KIE1CR, generic_read, CSR_KIE1CR, flags);
    SPR_R_KERN(CSR_KCSR, generic_read, CSR_HCSR, flags);
    SPR_R_KERN(CSR_KDCSR, generic_read, CSR_HDCSR, flags);
    SPR_R_KERN(CSR_KGCR, generic_read, CSR_HGCR, flags);
    SPR_R_KERN(CSR_KTP, generic_read, CSR_HTP, flags);
    SPR_R_KERN(CSR_KMAR, generic_read, CSR_HMAR, flags);
    SPR_R_KERN(CSR_KTMP0, generic_read, CSR_HTMP0, flags);
    SPR_R_KERN(CSR_KISR, generic_read, CSR_HISR, flags);
    SPR_R_KERN(CSR_KESR, generic_read, CSR_HESR, flags);
    SPR_R_KERN(CSR_KIP, generic_read, CSR_HIP, flags);
    SPR_R_KERN(CSR_KIRQP0, generic_read, CSR_HIRQP0, flags);
    SPR_R_KERN(CSR_KIRQP1, generic_read, CSR_HIRQP1, flags);
    SPR_R_KERN(CSR_KIRQP2, generic_read, CSR_HIRQP2, flags);
    SPR_R_KERN(CSR_KIRQP3, generic_read, CSR_HIRQP3, flags);
    SPR_R_KERN(CSR_KTIMER, generic_read, CSR_HTIMER, flags);
    SPR_R_KERN(CSR_KIVT, generic_read, CSR_HIVT, flags);
    SPR_R_KERN(CSR_KIFA, generic_read, CSR_HIFA, flags);
    SPR_R_KERN(CSR_KIPU_FCR, generic_read, CSR_KIPU_FCR, flags);
    SPR_R_KERN(CSR_KIPU_FSR, generic_read, CSR_KIPU_FSR, flags);
    SPR_R_KERN(CSR_KIPU_FVA, generic_read, CSR_KIPU_FVA, flags);
    SPR_R_KERN(CSR_KIPU_FPA, generic_read, CSR_KIPU_FPA, flags);
    SPR_R_KERN(CSR_KIPU_ECR, generic_read, CSR_KIPU_ECR, flags);
    SPR_R_KERN(CSR_KIPU_ESR, generic_read, CSR_KIPU_ESR, flags);
    SPR_R_KERN(CSR_KIPU_EMSR, generic_read, CSR_KIPU_EMSR, flags);
    SPR_R_KERN(CSR_KIPU_EVA, generic_read, CSR_KIPU_EVA, flags);
    SPR_R_KERN(CSR_KIPU_DVA, generic_read, CSR_KIPU_DVA, flags);
    SPR_R_KERN(CSR_KIPU_DPA, generic_read, CSR_KIPU_DPA, flags);
    SPR_R_KERN(CSR_KIPU_BRT, generic_read, CSR_KIPU_BRT, flags);
    SPR_R_KERN(CSR_KIRQ, xIRQ_read, CSR_HIRQ, flags);
    SPR_R_KERN(CSR_KIRQL, generic_read, CSR_HIRQL, flags);
    SPR_R_KERN(CSR_KIRQLM, generic_read, CSR_HIRQLM, flags);
    SPR_R_KERN(CSR_KMMU, xMMU_read, CSR_HMMU, flags);
    SPR_R_KERN(CSR_KUMMU, xMMU_read, CSR_HUMMU, flags);
    SPR_R_KERN(CSR_KTIME, xTIME_read, CSR_HTIME, flags);
    SPR_R_KERN(CSR_KTIMEOFS, generic_read, CSR_HTIMEOFS, flags);
    SPR_R_KERN(CSR_KTIMEC, generic_read, CSR_HTIMEC, flags);
    SPR_R_KERN(CSR_KWPCTR, generic_read, CSR_KWPCTR, flags);
    SPR_R_KERN(CSR_KBPCTR, generic_read, CSR_KBPCTR, flags);
    SPR_R_KERN(CSR_KBPT0,  generic_read, CSR_KBPT0, flags);
    SPR_R_KERN(CSR_KBPT1,  generic_read, CSR_KBPT1, flags);
    SPR_R_KERN(CSR_KBPT2,  generic_read, CSR_KBPT2, flags);
    SPR_R_KERN(CSR_KBPT3,  generic_read, CSR_KBPT3, flags);
    SPR_R_KERN(CSR_KWPT0,  generic_read, CSR_KWPT0, flags);
    SPR_R_KERN(CSR_KWPT1,  generic_read, CSR_KWPT1, flags);
    SPR_R_KERN(CSR_KWPT2,  generic_read, CSR_KWPT2, flags);
    SPR_R_KERN(CSR_KWPT3,  generic_read, CSR_KWPT3, flags);
    SPR_R_KERN(CSR_KDBGST, generic_read, CSR_KDBGST, flags);
    SPR_R_KERN(CSR_MCR_CONTROL,  generic_read, CSR_MCR_CONTROL, flags);
    SPR_R_KERN(CSR_MCR0_CONTROL, generic_read, CSR_MCR0_CONTROL, flags);
    SPR_R_KERN(CSR_MCR0_STATUS, generic_read, CSR_MCR0_STATUS, flags);
    SPR_R_KERN(CSR_MCR0_ADDRESS, generic_read, CSR_MCR0_ADDRESS, flags);
    SPR_R_KERN(CSR_MCR0_ADDR_INFO, generic_read, CSR_MCR0_ADDR_INFO, flags);
    SPR_R_KERN(CSR_MCR0_CORRECTED, generic_read, CSR_MCR0_CORRECTED, flags);
    SPR_R_KERN(CSR_MCR1_CONTROL, generic_read, CSR_MCR1_CONTROL, flags);
    SPR_R_KERN(CSR_MCR1_STATUS, generic_read, CSR_MCR1_STATUS, flags);
    SPR_R_KERN(CSR_MCR1_ADDRESS, generic_read, CSR_MCR1_ADDRESS, flags);
    SPR_R_KERN(CSR_MCR1_ADDR_INFO, generic_read, CSR_MCR1_ADDR_INFO, flags);
    SPR_R_KERN(CSR_MCR1_CORRECTED, generic_read, CSR_MCR1_CORRECTED, flags);
    SPR_R_KERN(CSR_MCR2_CONTROL, generic_read, CSR_MCR2_CONTROL, flags);
    SPR_R_KERN(CSR_MCR2_STATUS, generic_read, CSR_MCR2_STATUS, flags);
    SPR_R_KERN(CSR_MCR2_ADDRESS, generic_read, CSR_MCR2_ADDRESS, flags);
    SPR_R_KERN(CSR_MCR2_ADDR_INFO, generic_read, CSR_MCR2_ADDR_INFO, flags);
    SPR_R_KERN(CSR_MCR2_CORRECTED, generic_read, CSR_MCR2_CORRECTED, flags);
    SPR_R_KERN(CSR_MCR2_INJC0, mcr_inj_read, CSR_MCR2_INJC0, flags);
    SPR_R_KERN(CSR_MCR2_INJC1, mcr_inj_read, CSR_MCR2_INJC1, flags);
    SPR_R_KERN(CSR_MCR2_INJS, mcr_inj_read, CSR_MCR2_INJS, flags);
    SPR_R_KERN(CSR_MCR3_CONTROL, generic_read, CSR_MCR3_CONTROL, flags);
    SPR_R_KERN(CSR_MCR3_STATUS, generic_read, CSR_MCR3_STATUS, flags);
    SPR_R_KERN(CSR_MCR3_ADDRESS, generic_read, CSR_MCR3_ADDRESS, flags);
    SPR_R_KERN(CSR_MCR3_ADDR_INFO, generic_read, CSR_MCR3_ADDR_INFO, flags);
    SPR_R_KERN(CSR_MCR3_CORRECTED, generic_read, CSR_MCR3_CORRECTED, flags);
    SPR_R_KERN(CSR_MCR4_CONTROL, generic_read, CSR_MCR4_CONTROL, flags);
    SPR_R_KERN(CSR_MCR4_STATUS, generic_read, CSR_MCR4_STATUS, flags);
    SPR_R_KERN(CSR_MCR4_ADDRESS, generic_read, CSR_MCR4_ADDRESS, flags);
    SPR_R_KERN(CSR_MCR4_ADDR_INFO, generic_read, CSR_MCR4_ADDR_INFO, flags);
    SPR_R_KERN(CSR_MCR4_CORRECTED, generic_read, CSR_MCR4_CORRECTED, flags);
    SPR_R_KERN(CSR_MCR5_CONTROL, generic_read, CSR_MCR5_CONTROL, flags);
    SPR_R_KERN(CSR_MCR5_STATUS, generic_read, CSR_MCR5_STATUS, flags);
    SPR_R_KERN(CSR_MCR5_ADDRESS, generic_read, CSR_MCR5_ADDRESS, flags);
    SPR_R_KERN(CSR_MCR5_ADDR_INFO, generic_read, CSR_MCR5_ADDR_INFO, flags);
    SPR_R_KERN(CSR_MCR5_CORRECTED, generic_read, CSR_MCR5_CORRECTED, flags);
    /* Hypervisor regs */
    SPR_R_HYPV(CSR_HCORE, generic_read);
    SPR_R_HYPV(CSR_HXDCSR, generic_read);
    SPR_R_HYPV(CSR_HXCSR, generic_read);
    SPR_R_HYPV(CSR_HIPICR, generic_read);
    SPR_R_HYPV(CSR_HICMCR, generic_read);
    SPR_R_HYPV(CSR_HXIP, generic_read);
    SPR_R_HYPV(CSR_HXIFA, generic_read);
    SPR_R_HYPV(CSR_HXISR, generic_read);
    SPR_R_HYPV(CSR_HTIMEOFS, generic_read);
    SPR_R_HYPV(CSR_HTIME, xTIME_read);
    SPR_R_HYPV(CSR_HTP, generic_read);
    SPR_R_HYPV(CSR_HTMP0, generic_read);
    SPR_R_HYPV(CSR_HIP, generic_read);
    SPR_R_HYPV(CSR_HCSR, generic_read);
    SPR_R_HYPV(CSR_HDCSR, generic_read);
    SPR_R_HYPV(CSR_HIVT, generic_read);
    SPR_R_HYPV(CSR_HKIVT, generic_read);
    SPR_R_HYPV(CSR_HGCR, generic_read);
    SPR_R_HYPV(CSR_HMMU, xMMU_read);
    SPR_R_HYPV(CSR_HUMMU, xMMU_read);
    SPR_R_HYPV(CSR_HIFA, generic_read);
    SPR_R_HYPV(CSR_HISR, generic_read);
    SPR_R_HYPV(CSR_HESR, generic_read);
    SPR_R_HYPV(CSR_HSVR, generic_read);
    SPR_R_HYPV(CSR_HTIMER, generic_read);
    SPR_R_HYPV(CSR_HTIMEC, generic_read);
    SPR_R_HYPV(CSR_HIRQ, xIRQ_read);
    SPR_R_HYPV(CSR_HIRQL, generic_read);
    SPR_R_HYPV(CSR_HIRQLM, generic_read);
    SPR_R_HYPV(CSR_HSMMU, generic_read);
    SPR_R_HYPV(CSR_HPERFC, generic_read);
    SPR_R_HYPV(CSR_HKMMU, generic_virt_read);
    SPR_R_HYPV(CSR_HIRQP0, generic_read);
    SPR_R_HYPV(CSR_HIRQP1, generic_read);
    SPR_R_HYPV(CSR_HIRQP2, generic_read);
    SPR_R_HYPV(CSR_HIRQP3, generic_read);
    SPR_R_HYPV(CSR_HMAR, generic_read);
    /* System Management Mode */
    SPR_R_SYSM(CSR_SCSR, generic_read);
    SPR_R_SYSM(CSR_SDCSR, generic_read);
    SPR_R_SYSM(CSR_SGCR, generic_read);
    SPR_R_SYSM(CSR_STP, generic_read);
    SPR_R_SYSM(CSR_STMP0, generic_read);
    SPR_R_SYSM(CSR_SIP, generic_read);
    SPR_R_SYSM(CSR_SIFA, generic_read);
    SPR_R_SYSM(CSR_SIVT, generic_read);
    SPR_R_SYSM(CSR_SISR, generic_read);
    SPR_R_SYSM(CSR_SESR, generic_read);
    SPR_R_SYSM(CSR_SIRQ, xIRQ_read);
    SPR_R_SYSM(CSR_SIRQL, generic_read);
    SPR_R_SYSM(CSR_SIRQP0, generic_read);
    SPR_R_SYSM(CSR_SIRQP1, generic_read);
    SPR_R_SYSM(CSR_SIRQP2, generic_read);
    SPR_R_SYSM(CSR_SIRQP3, generic_read);
    SPR_R_SYSM(CSR_SIRQLM, generic_read);
    SPR_R_SYSM(CSR_STIME, xTIME_read);
    SPR_R_SYSM(CSR_STIMER, generic_read);
    SPR_R_SYSM(CSR_STIMEC, generic_read);
    SPR_R_SYSM(CSR_SXIP, generic_read);
    SPR_R_SYSM(CSR_SXIFA, generic_read);
    SPR_R_SYSM(CSR_SXISR, generic_read);
    SPR_R_SYSM(CSR_SXCSR, generic_read);
    SPR_R_SYSM(CSR_SXDCSR, generic_read);

    /* Test registers */
    SPR_R_USER(CSR_UMCR_TST0, generic_read);
    SPR_R_USER(CSR_UMCR_TST1, generic_read);
    SPR_R_KERN(CSR_KMCR_TST0, generic_read, CSR_HMCR_TST0, flags);
    SPR_R_KERN(CSR_KMCR_TST1, generic_read, CSR_HMCR_TST1, flags);
    SPR_R_HYPV(CSR_HMCR_TST0, generic_read);
    SPR_R_HYPV(CSR_HMCR_TST1, generic_read);

    access_err:
        qemu_log_mask(LOG_GUEST_ERROR, "Read access denied. SPR: %ld PC: 0x%lx CSR: 0x%lx",
            csrno, GETPC(), env->spr[CSR_CSR]);
        tachyum_raise_priv_insn_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL, F_PRIV_REG, R_xISR_READ_MASK), GETPC());
        return 0;
        break;
#endif
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "Unimplemented read of SPR %ld", csrno);
        tachyum_raise_isr_exception(env, ASSEMBLE_xISR_RWX(V_GENERAL, F_PRIV_REG, R_xISR_READ_MASK), GETPC());
        return 0;
    }
}

/* read Tachyum CSR */
target_ulong helper_csr_mfs(CPUTACHYUMState *env,
        target_ulong src, target_ulong csr, target_ulong flags)
{
    /* validate_csr(env, csr, 1, GETPC()); */
    uint64_t csr_backup = csr_read_helper(env, csr, flags);
    return csr_backup;
}

/* write Tachyum CSR */
target_ulong helper_csr_mts(CPUTACHYUMState *env,
        target_ulong src, target_ulong csr, target_ulong flags)
{
    /* validate_csr(env, csr, 1, GETPC()); */
    csr_write_helper(env, src, csr, 11, flags);
    return 0;
}

#if !defined(CONFIG_USER_ONLY)

target_ulong helper_di(CPUTACHYUMState *env)
{
    target_ulong old_value = csr_read_helper(env, CSR_CSR, 0);
    csr_write_helper(env, old_value & ~R_xCSR_IE_MASK, CSR_CSR, 20, 0);
    return old_value & R_xCSR_IE_MASK;
}

void helper_ei(CPUTACHYUMState *env, target_ulong ie_val)
{
    target_ulong old_value = csr_read_helper(env, CSR_CSR, 0);
    csr_write_helper(env, old_value | (ie_val & R_xCSR_IE_MASK), CSR_CSR, 30, 0);
}

target_ulong helper_rfi(CPUTACHYUMState *env, target_ulong cpu_pc_deb)
{
    return tachyum_cpu_exception_exit(env);
}

void helper_wfi(CPUTACHYUMState *env)
{
    CPUState *cs = env_cpu(env);

    /*
     * WFI idles the core until an interrupt becomes pending, independent of
     * whether interrupts are currently enabled (CSR.IE) -- the usual ARM/
     * RISC-V "wait for interrupt" semantics.  The wake condition is
     * cpu_has_work() -> tachyum_cpu_has_pending_irq() -> the per-source
     * *_can_release_wfi() checks, all of which test "enabled & pending" and
     * are deliberately independent of CSR.IE: an interrupt masked by IE==0
     * still releases WFI, it just isn't taken until IE is re-enabled.
     *
     * Do not gate the halt on tachyum_ie(env): that used to spin whenever
     * CSR.IE==1, turning WFI into a busy no-op in the common
     * interrupts-enabled case and forgoing the idle optimisation (#352).
     */
    if (cpu_has_work(cs)) {
        /* An interrupt is already pending -- WFI completes immediately. */
        return;
    }

    /*
     * Arm the wake path: have the interrupt sources release WFI even when
     * CSR.IE==0, so a later pending interrupt un-halts the core.
     */
    tachyum_cpu_notify_ie_update(env, true);
    cs->halted = 1;
    cs->exception_index = EXCP_HLT;
    cpu_loop_exit(cs);
}

void helper_ipi(CPUTACHYUMState *env, target_ulong ra, target_ulong rb)
{
    tachyum_ipi_send_to_cpu(env, ra, rb);
}

void helper_ipilp(CPUTACHYUMState *env, target_ulong ra, target_ulong rb)
{
    tachyum_ipi_send_to_cpu(env, ra, rb);
}

void helper_ipirr(CPUTACHYUMState *env, target_ulong ra, target_ulong rb)
{
    tachyum_ipi_send_to_cpu(env, ra, rb);
}

static inline void purge_begin(CPUTACHYUMState *env)
{ qatomic_add(&env->purge_active, 1); }

static inline void purge_end(CPUTACHYUMState *env)
{ qatomic_sub(&env->purge_active, 1); }

#define purge0_not_impl(name)                                    \
void name(CPUTACHYUMState *env) {                                 \
    qemu_log_mask(LOG_UNIMP, #name " is not implemented\n");      \
    exit(1);                                                      \
}

#define purge1_not_impl(name)                                    \
void name(CPUTACHYUMState *env, target_ulong arg0) {             \
    qemu_log_mask(LOG_UNIMP, #name " is not implemented\n");      \
    exit(1);                                                      \
}

#define purge2_not_impl(name)                                    \
void name(CPUTACHYUMState *env, target_ulong arg0,               \
    target_ulong arg1) {                                         \
    qemu_log_mask(LOG_UNIMP, #name " is not implemented\n");      \
    exit(1);                                                      \
}

#define PURGE_PAGE_SIZE (4096)

#define ENV_CPL(env)            (FIELD_EX64((env)->spr[CSR_CSR], xCSR, CPL))

#define MMUIDX_MAP(shift)       (1UL << (shift))
//#define MMUIDX_MAPI(shift, i)   (1UL << ((shift) + (i)))

#define NEW_MMUIDX_PRIVILEGE \
    (MMUIDX_MAP(MMUIDX_NATIVE_PRIV) | MMUIDX_MAP(MMUIDX_NATIVE_PRIV_NONPRIV) | MMUIDX_MAP(MMUIDX_GUEST_PRIV) | MMUIDX_MAP(MMUIDX_GUEST_PRIV_NONPRIV))

#define NEW_MMUIDX_USER \
    (MMUIDX_MAP(MMUIDX_NATIVE_NONPRIV) | MMUIDX_MAP(MMUIDX_NATIVE_PRIV_NONPRIV) | MMUIDX_MAP(MMUIDX_GUEST_NONPRIV) | MMUIDX_MAP(MMUIDX_GUEST_PRIV_NONPRIV))

#define NEW_MMUIDX_GUEST \
    (MMUIDX_MAP(MMUIDX_GUEST_PRIV) | MMUIDX_MAP(MMUIDX_GUEST_NONPRIV) | MMUIDX_MAP(MMUIDX_GUEST_PRIV_NONPRIV))

#define NEW_MMUIDX_NATIVE \
    (MMUIDX_MAP(MMUIDX_NATIVE_PRIV) | MMUIDX_MAP(MMUIDX_NATIVE_NONPRIV) | MMUIDX_MAP(MMUIDX_NATIVE_PRIV_NONPRIV))

#define NEW_MMUIDX_NATIVE_USER \
    (MMUIDX_MAP(MMUIDX_NATIVE_NONPRIV) | MMUIDX_MAP(MMUIDX_NATIVE_PRIV_NONPRIV))

#define NEW_MMUIDX_NATIVE_PRIVILEGE \
    (MMUIDX_MAP(MMUIDX_NATIVE_PRIV) | MMUIDX_MAP(MMUIDX_NATIVE_PRIV_NONPRIV))

#define NEW_MMUIDX_GUEST_USER \
    (MMUIDX_MAP(MMUIDX_GUEST_NONPRIV) | MMUIDX_MAP(MMUIDX_GUEST_PRIV_NONPRIV))

#define NEW_MMUIDX_GUEST_PRIVILEGE \
    (MMUIDX_MAP(MMUIDX_GUEST_PRIV) | MMUIDX_MAP(MMUIDX_GUEST_PRIV_NONPRIV))

#define PURGEARG_ADDR(arg)          ((arg) & R_PURGE_PFN_MASK)
//#define PURGEARG_CNT_RANGE(hi, lo)  (((hi) >> R_PURGE_RA_PAGE_SHIFT) - ((lo) >> R_PURGE_RA_PAGE_SHIFT))
#define PURGEARG_P2N(arg)           (FIELD_EX64(arg, PURGE, P2N))
#define PURGEARG_P2N_COUNT(arg)     (1UL << FIELD_EX64(arg, PURGE, P2N))
#define PURGEARG_STRIDE(arg)        (FIELD_EX64(arg, PURGE, STRIDE))
/*
 * Max number of PURGE_PAGE_SIZE (TARGET_PAGE) invalidations a non-precise range
 * purge issues individually before falling back to a whole-map flush.  Must
 * exceed one base page worth on the largest supported base page (64 KiB = 16
 * TARGET pages) so that single base-page kernel purges (e.g. __set_fixmap's
 * purgelk, stride STRIDE_64K) stay scoped instead of nuking the whole kernel
 * softTLB and triggering a refill storm (issue #398).
 */
#define PURGE_PERFORMANCE_THLD      (64)

const uint64_t purge_sizes[] = {
    [STRIDE_4K] = (1UL << 12),
    [STRIDE_64K] = (1UL << 16),
    [STRIDE_2M] = (1UL << 21),
    [STRIDE_32M] = (1UL << 25),
    [STRIDE_512M] = (1UL << 29),
    [STRIDE_1G] = (1UL << 30),
    [STRIDE_RES1] = 0,
    [STRIDE_RES2] = 0,
};

/* Validate the operand of a precise-purge range and return the stride's page
 * size.  The precise path walks the range in stride-sized steps, so a reserved
 * stride (purge_sizes[] == 0) or an address not aligned to the stride is a
 * malformed, guest-programmable operand.  Contain it as a guest
 * illegal-operation fault (V_GENERAL/F_ILL_OP, matching the reserved UVCR.VL
 * write) instead of aborting the emulator with printf+exit / a compiled-out
 * assert (issue #310).  'ra' is the helper's host return address for guest PC
 * restoration. */
static inline uint64_t
purge_precise_size(CPUTACHYUMState *env, target_ulong addr, target_ulong stride,
    uintptr_t ra)
{
    uint64_t psize = purge_sizes[stride];
    if (unlikely(psize < PURGE_PAGE_SIZE || (addr & (psize - 1)))) {
        qemu_log_mask(LOG_GUEST_ERROR,
            "tachyum: precise PURGE with %s: addr 0x%lx stride %ld PC 0x%lx\n",
            psize < PURGE_PAGE_SIZE ? "reserved stride" : "misaligned address",
            addr, stride, env->pc);
        tachyum_raise_isr_exception(env,
            ASSEMBLE_xISR_RWX(V_GENERAL, F_ILL_OP, R_xISR_EXEC_MASK), ra);
    }
    return psize;
}

static inline void
purge_all_idxmap(CPUTACHYUMState *env,  uint16_t idxmap)
{
    CPUState *cs = env_cpu(env);
    purge_begin(env);
#if 1
    tlb_flush_by_mmuidx_all_cpus_synced(cs, idxmap);
#else
    tlb_flush_all_cpus_synced(cs);
#endif
    purge_end(env);
}

static inline void
purge_local_idxmap(CPUTACHYUMState *env,  uint16_t idxmap)
{
    CPUState *cs = env_cpu(env);
    purge_begin(env);
#if 1
    tlb_flush_by_mmuidx(cs, idxmap);
#else
    tlb_flush(cs);
#endif
    purge_end(env);
}

static inline void
purge_all_idxmap_range(CPUTACHYUMState *env, target_ulong addr,
    target_ulong count, target_ulong stride, uint16_t idxmap, uintptr_t ra)
{
    CPUState *cs = env_cpu(env);

    purge_begin(env);
#if 1
    if (likely(!tachyum_has_precise_purge(env))) {
        /*
         * Scope the flush to the operand's actual range: 'count' units of
         * 'purge_sizes[stride]' bytes, walked at PURGE_PAGE_SIZE granularity.
         * Keying the fast path on stride == 4 KiB alone turned a single
         * base-page purge on a 64 KiB-page guest (stride STRIDE_64K) into a
         * whole-map flush (issue #398).  Fall back to a whole-map flush only
         * for a reserved stride or a range too large to walk page-by-page.
         */
        uint64_t psize = purge_sizes[stride];
        uint64_t npages = psize ? count * (psize / PURGE_PAGE_SIZE) : 0;
        if (psize == 0 || npages > PURGE_PERFORMANCE_THLD)
            purge_all_idxmap(env, idxmap);
        else
            for (uint64_t i = 0; i < npages; i++) {
                tlb_flush_page_by_mmuidx_all_cpus_synced(cs, addr, idxmap);
                addr += PURGE_PAGE_SIZE;
            }
    } else {
        uint64_t psize = purge_precise_size(env, addr, stride, ra);
        /* Precise slow purge, clear by 'PURGE_PAGE_SIZE' / 'TARGET_PAGE' chunks */
        for (uint64_t i = 0; i < count; i++) {
            for (uint64_t j = 0; j < psize / PURGE_PAGE_SIZE; j++) {
                tlb_flush_page_by_mmuidx_all_cpus_synced(cs, addr, idxmap);
                addr += PURGE_PAGE_SIZE;
            }
        }
    }
#else
    tlb_flush_all_cpus_synced(cs);
#endif
    purge_end(env);
}

static inline void
purge_local_idxmap_range(CPUTACHYUMState *env, target_ulong addr,
    target_ulong count, target_ulong stride, uint16_t idxmap, uintptr_t ra)
{
    CPUState *cs = env_cpu(env);

    purge_begin(env);
#if 1
    if (likely(!tachyum_has_precise_purge(env))) {
        /*
         * Scope the flush to the operand's actual range: 'count' units of
         * 'purge_sizes[stride]' bytes, walked at PURGE_PAGE_SIZE granularity.
         * Keying the fast path on stride == 4 KiB alone turned a single
         * base-page purge on a 64 KiB-page guest (stride STRIDE_64K) into a
         * whole-map flush (issue #398).  Fall back to a whole-map flush only
         * for a reserved stride or a range too large to walk page-by-page.
         */
        uint64_t psize = purge_sizes[stride];
        uint64_t npages = psize ? count * (psize / PURGE_PAGE_SIZE) : 0;
        if (psize == 0 || npages > PURGE_PERFORMANCE_THLD)
            purge_local_idxmap(env, idxmap);
        else
            for (uint64_t i = 0; i < npages; i++) {
                tlb_flush_page_by_mmuidx(cs, addr, idxmap);
                addr += PURGE_PAGE_SIZE;
            }
    } else {
        uint64_t psize = purge_precise_size(env, addr, stride, ra);
        /* Precise slow purge, clear by 'PURGE_PAGE_SIZE' / 'TARGET_PAGE' chunks */
        for (uint64_t i = 0; i < count; i++) {
            for (uint64_t j = 0; j < psize / PURGE_PAGE_SIZE; j++) {
                tlb_flush_page_by_mmuidx(cs, addr, idxmap);
                addr += PURGE_PAGE_SIZE;
            }
        }
    }
#else
    tlb_flush(cs);
#endif
    purge_end(env);
}

static inline void
hypv_purge_idxmap(CPUTACHYUMState *env, const bool all, uint8_t mmuidx)
{
    if (tachyum_cpl(env) == HYPV_LVL) {
        if (all)
            purge_all_idxmap(env, mmuidx);
        else
            purge_local_idxmap(env, mmuidx);
    } else {
        assert(0);
        exit(1);
    }
}

static inline void
hypv_purge_idxmap_range(CPUTACHYUMState *env, const bool all, target_ulong addr,
    target_ulong count, target_ulong stride, uint8_t mmuidx, uintptr_t ra)
{
    if (tachyum_cpl(env) == HYPV_LVL) {
        if (all)
            purge_all_idxmap_range(env, addr, count, stride, mmuidx, ra);
        else
            purge_local_idxmap_range(env, addr, count, stride, mmuidx, ra);
    } else {
        assert(0);
        exit(1);
    }
}

static inline void
selective_purge_idxmap(CPUTACHYUMState *env, const bool all, uint8_t guest_mmuidx, uint8_t native_mmuidx)
{
    if (all) {
        if (tachyum_is_in_guest(env, tachyum_cpl(env)))
            purge_all_idxmap(env, guest_mmuidx);
        else
            purge_all_idxmap(env, native_mmuidx);
    } else {
        if (tachyum_is_in_guest(env, tachyum_cpl(env)))
            purge_local_idxmap(env, guest_mmuidx);
        else
            purge_local_idxmap(env, native_mmuidx);
    }
}

static inline void
selective_purge_idxmap_range(CPUTACHYUMState *env, const bool all, target_ulong addr,
    target_ulong count, target_ulong stride, uint8_t guest_mmuidx, uint8_t native_mmuidx,
    uintptr_t ra)
{
    if (all) {
        if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
            purge_all_idxmap_range(env, addr, count, stride, guest_mmuidx, ra);
        } else {
            purge_all_idxmap_range(env, addr, count, stride, native_mmuidx, ra);
        }
    } else {
        if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
            purge_local_idxmap_range(env, addr, count, stride, guest_mmuidx, ra);
        } else {
            purge_local_idxmap_range(env, addr, count, stride, native_mmuidx, ra);
        }
    }
}

// all_guest_kernel
void helper_purge0_all_guest_kernel(CPUTACHYUMState *env)
{
    hypv_purge_idxmap(env, true, NEW_MMUIDX_GUEST_PRIVILEGE);
}

void helper_purge1_all_guest_kernel(CPUTACHYUMState *env, target_ulong arg0)
{
    hypv_purge_idxmap(env, true, NEW_MMUIDX_GUEST_PRIVILEGE);
}

void helper_purge2_all_guest_kernel(CPUTACHYUMState *env, target_ulong arg0, target_ulong arg1)
{
    hypv_purge_idxmap_range(env, true, PURGEARG_ADDR(arg1), PURGEARG_P2N_COUNT(arg1),
        PURGEARG_STRIDE(arg1), NEW_MMUIDX_GUEST_PRIVILEGE, GETPC());
}

// local_guest_kernel
void helper_purge0_local_guest_kernel(CPUTACHYUMState *env)
{
    hypv_purge_idxmap(env, false, NEW_MMUIDX_GUEST_PRIVILEGE);
}

void helper_purge1_local_guest_kernel(CPUTACHYUMState *env, target_ulong arg0)
{
    hypv_purge_idxmap(env, false, NEW_MMUIDX_GUEST_PRIVILEGE);
}

void helper_purge2_local_guest_kernel(CPUTACHYUMState *env, target_ulong arg0, target_ulong arg1)
{
    hypv_purge_idxmap_range(env, false, PURGEARG_ADDR(arg1), PURGEARG_P2N_COUNT(arg1),
        PURGEARG_STRIDE(arg1), NEW_MMUIDX_GUEST_PRIVILEGE, GETPC());
}

// all_guest_user
void helper_purge0_all_guest_user(CPUTACHYUMState *env)
{
    hypv_purge_idxmap(env, true, NEW_MMUIDX_GUEST_USER);
}

void helper_purge2_all_guest_user(CPUTACHYUMState *env, target_ulong arg0, target_ulong arg1)
{
    hypv_purge_idxmap(env, true, NEW_MMUIDX_GUEST_USER);
}

// local_guest_user
void helper_purge0_local_guest_user(CPUTACHYUMState *env)
{
    hypv_purge_idxmap(env, false, NEW_MMUIDX_GUEST_USER);
}

void helper_purge2_local_guest_user(CPUTACHYUMState *env, target_ulong arg0, target_ulong arg1)
{
    hypv_purge_idxmap(env, false, NEW_MMUIDX_GUEST_USER);
}

// all_user
void helper_purge0_all_user(CPUTACHYUMState *env)
{
    selective_purge_idxmap(env, true, NEW_MMUIDX_GUEST_USER, NEW_MMUIDX_NATIVE_USER);
}

void helper_purge1_all_user(CPUTACHYUMState *env, target_ulong arg0)
{
    selective_purge_idxmap(env, true, NEW_MMUIDX_GUEST_USER, NEW_MMUIDX_NATIVE_USER);
}

void helper_purge2_all_user(CPUTACHYUMState *env, target_ulong arg0, target_ulong arg1)
{
    selective_purge_idxmap_range(env, true, PURGEARG_ADDR(arg1), PURGEARG_P2N_COUNT(arg1),
        PURGEARG_STRIDE(arg1), NEW_MMUIDX_GUEST_USER, NEW_MMUIDX_NATIVE_USER, GETPC());
}

// local_user
void helper_purge0_local_user(CPUTACHYUMState *env)
{
    selective_purge_idxmap(env, false, NEW_MMUIDX_GUEST_USER, NEW_MMUIDX_NATIVE_USER);
}

void helper_purge1_local_user(CPUTACHYUMState *env, target_ulong arg0)
{
    selective_purge_idxmap(env, false, NEW_MMUIDX_GUEST_USER, NEW_MMUIDX_NATIVE_USER);
}

void helper_purge2_local_user(CPUTACHYUMState *env, target_ulong arg0, target_ulong arg1)
{
    selective_purge_idxmap_range(env, false, PURGEARG_ADDR(arg1), PURGEARG_P2N_COUNT(arg1),
        PURGEARG_STRIDE(arg1), NEW_MMUIDX_GUEST_USER, NEW_MMUIDX_NATIVE_USER, GETPC());
}

// local_guest
void helper_purge0_local_guest(CPUTACHYUMState *env)
{
    hypv_purge_idxmap(env, false, NEW_MMUIDX_GUEST);
}

void helper_purge1_local_guest(CPUTACHYUMState *env, target_ulong arg0)
{
    hypv_purge_idxmap(env, false, NEW_MMUIDX_GUEST);
}

void helper_purge2_local_guest(CPUTACHYUMState *env, target_ulong arg0, target_ulong arg1)
{
    hypv_purge_idxmap_range(env, false, PURGEARG_ADDR(arg1), PURGEARG_P2N_COUNT(arg1),
        PURGEARG_STRIDE(arg1), NEW_MMUIDX_GUEST, GETPC());
}

// local_kernel
void helper_purge0_local_kernel(CPUTACHYUMState *env)
{
    selective_purge_idxmap(env, false, NEW_MMUIDX_GUEST_PRIVILEGE, NEW_MMUIDX_NATIVE_PRIVILEGE);
}

void helper_purge1_local_kernel(CPUTACHYUMState *env, target_ulong arg0)
{
    selective_purge_idxmap_range(env, false, PURGEARG_ADDR(arg0), PURGEARG_P2N_COUNT(arg0),
        PURGEARG_STRIDE(arg0), NEW_MMUIDX_GUEST_PRIVILEGE, NEW_MMUIDX_NATIVE_PRIVILEGE, GETPC());
}

// all_guest
void helper_purge0_all_guest(CPUTACHYUMState *env)
{
    hypv_purge_idxmap(env, true, NEW_MMUIDX_GUEST);
}

void helper_purge1_all_guest(CPUTACHYUMState *env, target_ulong arg0)
{
    hypv_purge_idxmap(env, true, NEW_MMUIDX_GUEST);
}

void helper_purge2_all_guest(CPUTACHYUMState *env, target_ulong arg0, target_ulong arg1)
{
    hypv_purge_idxmap_range(env, true, PURGEARG_ADDR(arg1), PURGEARG_P2N_COUNT(arg1),
        PURGEARG_STRIDE(arg1), NEW_MMUIDX_GUEST, GETPC());
}

// all_kernel
void helper_purge0_all_kernel(CPUTACHYUMState *env)
{
    selective_purge_idxmap(env, true, NEW_MMUIDX_GUEST_PRIVILEGE, NEW_MMUIDX_NATIVE_PRIVILEGE);
}

void helper_purge1_all_kernel(CPUTACHYUMState *env, target_ulong arg0)
{
    selective_purge_idxmap_range(env, true, PURGEARG_ADDR(arg0), PURGEARG_P2N_COUNT(arg0),
        PURGEARG_STRIDE(arg0), NEW_MMUIDX_GUEST_PRIVILEGE, NEW_MMUIDX_NATIVE_PRIVILEGE, GETPC());
}

// all_remap_user
purge0_not_impl(helper_purge0_all_remap_user);
purge1_not_impl(helper_purge1_all_remap_user);
purge2_not_impl(helper_purge2_all_remap_user);

// all_remap_kernel
purge0_not_impl(helper_purge0_all_remap_kernel);
purge1_not_impl(helper_purge1_all_remap_kernel);
purge2_not_impl(helper_purge2_all_remap_kernel);

// all_remap_guest
purge0_not_impl(helper_purge0_all_remap_guest);
purge1_not_impl(helper_purge1_all_remap_guest);
purge2_not_impl(helper_purge2_all_remap_guest);

// all_hypv
void helper_purge0_all_hypv(CPUTACHYUMState *env)
{
    hypv_purge_idxmap(env, true, NEW_MMUIDX_NATIVE_PRIVILEGE);
}

void helper_purge1_all_hypv(CPUTACHYUMState *env, target_ulong arg0)
{
    hypv_purge_idxmap_range(env, true, PURGEARG_ADDR(arg0), PURGEARG_P2N_COUNT(arg0),
        PURGEARG_STRIDE(arg0), NEW_MMUIDX_NATIVE_PRIVILEGE, GETPC());
}

// local_hypv
void helper_purge0_local_hypv(CPUTACHYUMState *env)
{
    hypv_purge_idxmap(env, false, NEW_MMUIDX_NATIVE_PRIVILEGE);
}

void helper_purge1_local_hypv(CPUTACHYUMState *env, target_ulong arg0)
{
    hypv_purge_idxmap_range(env, false, PURGEARG_ADDR(arg0), PURGEARG_P2N_COUNT(arg0),
        PURGEARG_STRIDE(arg0), NEW_MMUIDX_NATIVE_PRIVILEGE, GETPC());
}

// all_remap_guest_kernel
purge0_not_impl(helper_purge0_all_remap_guest_kernel);
purge1_not_impl(helper_purge1_all_remap_guest_kernel);
purge2_not_impl(helper_purge2_all_remap_guest_kernel);

// all_remap_guest_user
purge0_not_impl(helper_purge0_all_remap_guest_user);
purge2_not_impl(helper_purge2_all_remap_guest_user);

// all_remap_hypv
purge0_not_impl(helper_purge0_all_remap_hypv);
purge1_not_impl(helper_purge1_all_remap_hypv);
purge2_not_impl(helper_purge2_all_remap_hypv);

void helper_purge0_all_whole(CPUTACHYUMState *env)
{
    selective_purge_idxmap(env, true, NEW_MMUIDX_GUEST, NEW_MMUIDX_NATIVE);
}

void helper_purge0_local_whole(CPUTACHYUMState *env)
{
    selective_purge_idxmap(env, false, NEW_MMUIDX_GUEST, NEW_MMUIDX_NATIVE);
}

purge0_not_impl(helper_purge0_all_remap_whole);

#define LDT(sfx, op, cpl)                                                   \
target_ulong helper_##sfx(CPUTACHYUMState *env, target_ulong addr)          \
{                                                                           \
    target_ulong ret;                                                       \
    uint64_t ra = GETPC();                                                  \
    uint32_t mmu_idx;                                                       \
    env->unpriv_cpl = cpl;                                                  \
    mmu_idx = tachyum_env_mmu_index(env, false);                            \
    ret = cpu_ld##op##_mmuidx_ra(env, (abi_ptr)addr, mmu_idx, ra);          \
    env->unpriv_cpl = 0;                                                    \
    return ret;                                                             \
}

#define STT(sfx, op, cpl)                                                   \
void helper_##sfx(CPUTACHYUMState *env, target_ulong addr, target_ulong v)  \
{                                                                           \
    uint64_t ra = GETPC();                                                  \
    uint32_t mmu_idx;                                                       \
    env->unpriv_cpl = cpl;                                                  \
    mmu_idx = tachyum_env_mmu_index(env, false);                            \
    cpu_st##op##_mmuidx_ra(env, (abi_ptr)addr, v, mmu_idx, ra);             \
    env->unpriv_cpl = 0;                                                    \
}

#define LDT_STT(ldsfx, stsfx, cpl)      \
LDT(ldsfx##8,  ub,    cpl)              \
LDT(ldsfx##16, uw_le, cpl)              \
LDT(ldsfx##32, l_le,  cpl)              \
LDT(ldsfx##64, q_le,  cpl)              \
STT(stsfx##8,  b,     cpl)              \
STT(stsfx##16, w_le,  cpl)              \
STT(stsfx##32, l_le,  cpl)              \
STT(stsfx##64, q_le,  cpl)

LDT_STT(ldt,  stt,  USER_LVL)
LDT_STT(ldtk, sttk, KERN_LVL)

#endif /* !CONFIG_USER_ONLY */
