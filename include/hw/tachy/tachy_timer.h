/*
 * Copyright (c) 2019 Tachyum, Inc
 * based on the RISCV CLINT device
 * and the PXA2 timer
 *
 * This code is licensed under the GPL.
 */
/*
 * SiFive CLINT (Core Local Interruptor) interface
 *
 * Copyright (c) 2016-2017 Sagar Karandikar, sagark@eecs.berkeley.edu
 * Copyright (c) 2017 SiFive, Inc.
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

#ifndef HW_TACHYUM_TIMER_H
#define HW_TACHYUM_TIMER_H

#include "qemu/main-loop.h"
#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"
#include "target/tachyum/tachyum-time.h"
#include "qemu/typedefs.h"

/* Timer cpu map */
#define TACHYUM_TMR_CPUCELL_NR            (16)

typedef uint32_t tachyum_tmrcell;
typedef struct {
    tachyum_tmrcell cells[TACHYUM_TMR_CPUCELL_NR];
} tachyum_tmrmap;

#include "hw/tachy/tachy_devutils.h"

/* Generate 'tmrcpu' functions */
TACHYUM_UTILS_CELL_FNS(tachyum_tmrcell, tachyum_tmrmap, tmrcpu)

#define TYPE_TACHYUM_TIMER "tachy.timer"
#define TACHYUM_TIMER(obj) OBJECT_CHECK(TachyumTimerState, (obj), TYPE_TACHYUM_TIMER)

enum {
    TACHYUM_TIMER_FREQ = TACHYUM_TIME_FREQ
};

typedef enum TachyumTimerCPLI {
    TIMER_SYSM_CPLI,
    TIMER_HYPV_CPLI,
    TIMER_KERN_CPLI,
    TIMER_CPLI_SIZE = TIMER_KERN_CPLI + 1,
} TachyumTimerCPLI;

static inline TachyumTimerCPLI tachyum_timer_cpl(TachyumCPL cpl)
{
    switch (cpl) {
        case KERN_LVL: return TIMER_KERN_CPLI;
        case HYPV_LVL: return TIMER_HYPV_CPLI;
        case SYSM_LVL: return TIMER_SYSM_CPLI;
        default:
            assert(0);
            return TIMER_KERN_CPLI;
    }
}

typedef uint64_t TimerTIMEC[TIMER_CPLI_SIZE];
typedef QEMUTimer *TimerQTimer[TIMER_CPLI_SIZE];

typedef struct TachyumTimerState {
    SysBusDevice parent_obj;
    uint64_t cpu_nr;
    uint32_t freq;
    TimerQTimer *timers;
    CPUState **cpus;
    TimerTIMEC *timec;
    tachyum_tmrmap enabled[TIMER_CPLI_SIZE];
    tachyum_tmrmap pending[TIMER_CPLI_SIZE];
    tachyum_tmrmap cpu_ie[TIMER_CPLI_SIZE];
} TachyumTimerState;

static inline uint64_t tachyum_timer_read_time(void)
{
    return tachyum_time_ticks();
}

DeviceState *tachyum_timer_create(uint32_t num_harts);
uint64_t tachyum_timer_update_timer(void *opaque, uint64_t value, TachyumCPL cpu_cpl);

static inline TachyumTimerState *env_to_timer(CPUTACHYUMState *env)
{
    return env->dev_timer;
}

static inline void tachyum_timer_raise_irq_on_cpu(TachyumTimerState *timer, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_interrupt(cpu, CPU_INTERRUPT_TIMER);

    if (!is_locked) bql_unlock();
}

static inline void tachyum_timer_reset_irq_on_cpu(TachyumTimerState *timer, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_reset_interrupt(cpu, CPU_INTERRUPT_TIMER);

    if (!is_locked) bql_unlock();
}

static inline tachyum_tmrcell tachyum_timer_has_pending(TachyumTimerState *timer, uint64_t cpu_id, TachyumTimerCPLI timer_cpl)
{
    uint64_t cellid = tachyum_tmrcpu_to_cellid(cpu_id);
    tachyum_tmrcell cpumask = tachyum_tmrcpu_to_cellmask(cpu_id);
    cpumask &= tachyum_tmrcpu_get_cell(&timer->enabled[timer_cpl], cellid);
    cpumask &= tachyum_tmrcpu_get_cell(&timer->pending[timer_cpl], cellid);
    return cpumask;
}

static inline void tachyum_timer_sync_interrupt(CPUTACHYUMState *env, uint64_t cpu_id, TachyumTimerCPLI timer_cpl)
{
    TachyumTimerState *timer = env_to_timer(env);
    uint64_t cellid = tachyum_tmrcpu_to_cellid(cpu_id);
    tachyum_tmrcell cpumask = tachyum_tmrcpu_to_cellmask(cpu_id);

    cpumask &= tachyum_tmrcpu_get_cell(&timer->enabled[timer_cpl], cellid);
    cpumask &= tachyum_tmrcpu_get_cell(&timer->pending[timer_cpl], cellid);
    cpumask &= tachyum_tmrcpu_get_cell(&timer->cpu_ie[timer_cpl], cellid);

    if (cpumask) {
        tachyum_timer_raise_irq_on_cpu(timer, timer->cpus[cpu_id]);
    }
}

/* cpu context fn. */
static inline void tachyum_timer_update_timec(CPUTACHYUMState *env, uint64_t val, TachyumCPL cpu_cpl)
{
    TachyumTimerState *timer = env_to_timer(env);
    uint64_t cpu_id = env_to_cpuid(env);
    TachyumTimerCPLI timer_cpl = tachyum_timer_cpl(cpu_cpl);

    timer->timec[cpu_id][timer_cpl] = val;
    if (timer->timec[cpu_id][timer_cpl] & R_xTIMEC_EN_MASK)
        tachyum_tmrcpu_set_atomic(&timer->enabled[timer_cpl], cpu_id);
    else
        tachyum_tmrcpu_clr_atomic(&timer->enabled[timer_cpl], cpu_id);

    tachyum_timer_sync_interrupt(env, cpu_id, timer_cpl);
}

/* cpu context fn. */
static inline void tachyum_timer_update_prio_thld(CPUTACHYUMState *env, uint64_t val, TachyumCPL cpu_cpl)
{
    uint64_t cpu_id = env_to_cpuid(env);
    TachyumTimerCPLI timer_cpl = tachyum_timer_cpl(cpu_cpl);

    tachyum_timer_sync_interrupt(env, cpu_id, timer_cpl);
}

/* cpu context fn. */
static inline void tachyum_timer_update_cpu_ie(CPUTACHYUMState *env, uint64_t ie, TachyumCPL cpu_cpl)
{
    TachyumTimerState *timer = env_to_timer(env);
    uint64_t cpu_id = env_to_cpuid(env);
    TachyumTimerCPLI timer_cpl = tachyum_timer_cpl(cpu_cpl);

    if (ie) {
        tachyum_tmrcpu_set_atomic(&timer->cpu_ie[timer_cpl], cpu_id);
    } else {
        tachyum_tmrcpu_clr_atomic(&timer->cpu_ie[timer_cpl], cpu_id);
    }

    tachyum_timer_sync_interrupt(env, cpu_id, timer_cpl);
}

/* For sake of debugger */
static inline bool tachyum_timer_en(CPUTACHYUMState *env, uint16_t regno)
{
    return env->spr[regno] & R_xTIMEC_EN_MASK;
}

/* cpu context fn. */
static inline bool tachyum_timer_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, TachyumCPL cpu_cpl)
{
    TachyumTimerState *timer = env_to_timer(env);
    uint64_t cpu_id = env_to_cpuid(env);

    if (cpu_cpl == SYSM_LVL) {
        /* Has pending interrupt at system management level */
        if (tachyum_timer_en(env, CSR_STIMEC) && tachyum_timer_has_pending(timer, cpu_id, TIMER_SYSM_CPLI)) {
            *irqattr = create_irqattr(SYSM_LVL, FIELD_EX64(timer->timec[cpu_id][TIMER_SYSM_CPLI], xTIMEC, IRQL));
            return true;
        }
    } else if (cpu_cpl == HYPV_LVL) {
        /* Has pending interrupt at hypervisor level */
        if (tachyum_timer_en(env, CSR_HTIMEC) && tachyum_timer_has_pending(timer, cpu_id, TIMER_HYPV_CPLI)) {
            *irqattr = create_irqattr(HYPV_LVL, FIELD_EX64(timer->timec[cpu_id][TIMER_HYPV_CPLI], xTIMEC, IRQL));
            return true;
        }
    } else if (cpu_cpl == KERN_LVL) {
        /* Has pending interrupt at kernel level */
        if (tachyum_timer_en(env, CSR_KTIMEC) && tachyum_timer_has_pending(timer, cpu_id, TIMER_KERN_CPLI)) {
            *irqattr = create_irqattr(KERN_LVL, FIELD_EX64(timer->timec[cpu_id][TIMER_KERN_CPLI], xTIMEC, IRQL));
            return true;
        }
    } else {
        assert(0);
    }

    /* No pending interrupt */
    return false;
}

/* cpu context fn. */
static inline void tachyum_timer_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpu_cpl)
{
    TachyumTimerState *timer = env_to_timer(env);
    uint64_t cpu_id = env_to_cpuid(env);

    tachyum_timer_reset_irq_on_cpu(timer, timer->cpus[cpu_id]);
    /* NOTE: pending will be cleared on ktimer write */
}

/* cpu context fn. */
static inline bool tachyum_timer_can_release_wfi(CPUTACHYUMState *env, TachyumCPL cpu_cpl)
{
    TachyumTimerState *timer = env_to_timer(env);
    uint64_t cpu_id = env_to_cpuid(env);

    // TODO: guest user vs hyp user
    TachyumTimerCPLI timer_cpl = tachyum_timer_cpl(cpu_cpl);
    return !! tachyum_timer_has_pending(timer, cpu_id, timer_cpl);
}

static inline void tachyum_timer_change_state_complete(CPUTACHYUMState *env, TachyumCPL src_lvl, TachyumCPL dst_lvl, bool in_exc)
{
    // NOTE: evaluate only on RFI, on exception entry we might loose / overwrite current exception
    if (!in_exc) {
        tachyum_timer_update_cpu_ie(env, tachyum_cpl_is_supported(env, SYSM_LVL) && tachyum_interruptable_at_cpl(env, SYSM_LVL), SYSM_LVL);
        tachyum_timer_update_cpu_ie(env, tachyum_cpl_is_supported(env, HYPV_LVL) && tachyum_interruptable_at_cpl(env, HYPV_LVL), HYPV_LVL);
        tachyum_timer_update_cpu_ie(env, tachyum_cpl_is_supported(env, KERN_LVL) && tachyum_interruptable_at_cpl(env, KERN_LVL), KERN_LVL);
    }
}

#endif
