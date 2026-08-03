#pragma once
#include "qemu/main-loop.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "target/tachyum/cpu.h"
#include "target/tachyum/pmu/pmu_emulator.h"
#include "hw/sysbus.h"

enum {
    TACHYUM_PMU_UPDATE_INTERVAL = 20 * SCALE_MS
};

#define TYPE_TACHYUM_PMU "tachy.pmu"
#define TACHYUM_PMU(obj) OBJECT_CHECK(TachyumPmuState, (obj), TYPE_TACHYUM_PMU)

typedef struct TachyumPmuCpuState {
    /* PMU has at least one timer enabled and counting */
    bool active;
    /* shadows KPERFC.EN flag */
    uint64_t kperfc;
    CPUState *cpu;
    bool enabled;
    bool pending;
    bool cpu_ie;
} TachyumPmuCpuState;

typedef struct TachyumPmuState {
    SysBusDevice parent_obj;
    uint64_t cpu_nr;

    TachyumPmuCpuState *state;
    QEMUTimer *timer;
    bool timer_running;
    int timer_countdown;
    int active_units;
} TachyumPmuState;

void tachyum_pmu_stop_timer(TachyumPmuState *pmu);
uint64_t tachyum_pmu_update_timer(TachyumPmuState *pmu);
void tachyum_pmu_eoi(CPUTACHYUMState *env);
void tachyum_pmu_cpu_acked(CPUTACHYUMState *env, bool accepted);
void tachyum_pmu_check_interrupt(TachyumPmuState* pmu, uint64_t cpu_id);
void tachyum_pmu_realize(DeviceState *dev, Error **errp);
DeviceState *tachyum_pmu_create(uint32_t cpu_nr);

static inline TachyumPmuState *env_to_pmu(CPUTACHYUMState *env)
{
    return env->dev_pmu;
}

static inline void tachyum_pmu_raise_irq_on_cpu(CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();
    cpu_interrupt(cpu, CPU_INTERRUPT_PMU);
    if (!is_locked) bql_unlock();
}

static inline void tachyum_pmu_reset_irq_on_cpu(CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();
    cpu_reset_interrupt(cpu, CPU_INTERRUPT_PMU);
    if (!is_locked) bql_unlock();
}

static inline bool tachyum_pmu_has_pending(TachyumPmuState *pmu, uint64_t cpu_id)
{
    return pmu->state[cpu_id].enabled && pmu->state[cpu_id].pending;
}

/* cpu context fn. */
static inline void tachyum_pmu_update_kperfc(CPUTACHYUMState *env, uint64_t val)
{
    TachyumPmuState *pmu = env_to_pmu(env);
    uint64_t cpu_id = env_to_cpuid(env);

    pmu->state[cpu_id].kperfc = !!val;
    if (val & R_xPERFC_PMU_EN_MASK)
        qatomic_set(&pmu->state[cpu_id].enabled, !!val);

    if (qatomic_read(&pmu->state[cpu_id].cpu_ie)) {
        tachyum_pmu_raise_irq_on_cpu(pmu->state[cpu_id].cpu);
    }
}

/* cpu context fn. */
static inline void tachyum_pmu_update_cpu_ie(CPUTACHYUMState *env, uint64_t ie, TachyumCPL at_cpl)
{
    TachyumPmuState *pmu = env_to_pmu(env);
    uint64_t cpu_id = env_to_cpuid(env);

    if (ie) {
        qatomic_set(&pmu->state[cpu_id].cpu_ie, true);
    } else {
        qatomic_set(&pmu->state[cpu_id].cpu_ie, false);
        tachyum_pmu_reset_irq_on_cpu(pmu->state[cpu_id].cpu);
    }
}

static inline void tachyum_pmu_change_state_complete(CPUTACHYUMState *env, TachyumCPL src_lvl, TachyumCPL dst_lvl, bool in_exc)
{
    // NOTE: evaluate only on RFI, on exception entry we might loose / overwrite current exception
    if (!in_exc) {
        // TODO: VM support
        if (!tachyum_is_in_guest(env, tachyum_cpl(env))) {
            bool is_interruptible = (tachyum_cpl_is_supported(env, KERN_LVL) && tachyum_interruptable_at_cpl(env, KERN_LVL)) || 
                (tachyum_cpl_is_supported(env, HYPV_LVL) && tachyum_interruptable_at_cpl(env, HYPV_LVL));
            tachyum_pmu_update_cpu_ie(env, is_interruptible, KERN_LVL);
        }
    }
}

/* cpu context fn. */
static inline bool tachyum_pmu_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, TachyumCPL cpu_cpl)
{
    TachyumPmuState *pmu = env_to_pmu(env);
    uint64_t cpu_id = env_to_cpuid(env);

    if (cpu_cpl == SYSM_LVL)
        return false;

    /* This condition is only for debugger purpose since
     * debugger SPR write does not trigger action */
    if (!(env->spr[CSR_KPERFC] & R_xPERFC_PMU_EN_MASK))
        return false;

    if (!tachyum_pmu_has_pending(pmu, cpu_id))
        return false;

    *irqattr = create_irqattr(KERN_LVL, FIELD_EX64(pmu->state[cpu_id].kperfc, xPERFC, PMU_IRQL));
    return true;
}

static inline void tachyum_pmu_update_active(CPUTACHYUMState *env, int cpu_id, bool val)
{
    TachyumPmuState *pmu = env_to_pmu(env);
    if (pmu->state[cpu_id].active != val)
    {
        if (val)
            pmu->active_units++;
        else
            pmu->active_units--;
    }
    pmu->state[cpu_id].active = val;

    /* reset countdown timer to 10 periods when writing to PMU CSRs */
    pmu->timer_countdown = 20;

    /* start the timer when not running */
    if (!pmu->timer_running)
        tachyum_pmu_update_timer(pmu);
}
