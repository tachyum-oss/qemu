#ifndef HW_TACHYUM_IPI_H
#define HW_TACHYUM_IPI_H

#include "qemu/main-loop.h"
#include "hw/irq.h"
#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"

#define TYPE_TACHYUM_IPI "tachy.ipi"

#define TACHYUM_IPI(obj) \
    OBJECT_CHECK(TachyumIPIState, (obj), TYPE_TACHYUM_IPI)

/* Must be power of 2 */
#define TACHYUM_IPI_QUEUE_DEPTH (TACHYUM_CPU_MAX_NR * 2)

/* Development version, using single 64bit number for cpu mask */
#define TACHYUM_IPI_CPU_MAX_NR (64)

/* Mask idx to acces message */
#define TACHYUM_IPI_MSG_IDX(x) ((x) & (TACHYUM_IPI_QUEUE_DEPTH - 1))

typedef struct tachyum_ipi_queue_t {
    uint64_t write_idx;
    uint64_t read_idx;
    uint64_t msgs[TACHYUM_IPI_QUEUE_DEPTH];
} tachyum_ipi_queue_t;

/* TODO: max cpu NR */

#define TACHYUM_IPI_CPUCELL_NR            (16)

typedef uint32_t tachyum_ipicell;
typedef struct {
    tachyum_ipicell cells[TACHYUM_IPI_CPUCELL_NR];
} tachyum_ipimap;

#include "hw/tachy/tachy_devutils.h"

/* Generate 'ipicpu' functions */
TACHYUM_UTILS_CELL_FNS(tachyum_ipicell, tachyum_ipimap, ipicpu)

/* TODO: use global def */
#define TACHYUM_IPI_IRQL_NR               (256)

#define TIC_IPI_TYPE_NR (4)
#define IPI_TYPE_IDX(type) ((type) & (TIC_IPI_TYPE_NR - 1))

typedef struct TachyumIPIState {
    SysBusDevice parent_obj;
    uint64_t ipi_id;
    uint64_t numa_nr;
    uint64_t cpu_nr;
    uint64_t cpu_ofs;
    tachyum_ipimap pending_ipi[TIC_IPI_TYPE_NR];
    tachyum_ipimap cpu_ie;
    tachyum_ipimap type_en[TIC_IPI_TYPE_NR];
    /*
     * Per-CPU architectural state, indexed by the IPI-local CPU id
     * (global cpu_index - cpu_ofs), i.e. 0 .. cpu_nr - 1. Dimensioned by the
     * architectural maximum rather than cpu_nr so it can be migrated as a
     * plain array; tachyum_ipi_realize() enforces the bound.
     */
    uint64_t kipicr[TACHYUM_IPI_CPU_MAX_NR];
    uint8_t offered[TACHYUM_IPI_CPU_MAX_NR];
    /* IRQL threshold last programmed by each CPU. */
    tachyum_irql_t irqlm[TACHYUM_IPI_CPU_MAX_NR];
    /* Host-side back-references, not guest state and not migrated. */
    CPUState **cpus;
} TachyumIPIState;

static inline TachyumIPIState *env_to_ipi(CPUTACHYUMState *env)
{
    return env->dev_ipi;
}

static inline uint64_t env_to_ipi_cpuid(CPUTACHYUMState *env)
{
    uint64_t cpu_id = env_to_cpuid(env);
    uint64_t cpu_ofs = env_to_ipi(env)->cpu_ofs;
    assert(cpu_ofs <= cpu_id);
    return cpu_id - cpu_ofs;
}

static inline void tachyum_ipi_raise_irq_on_cpu(TachyumIPIState *ipi, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_interrupt(cpu, CPU_INTERRUPT_IPI);

    if (!is_locked) bql_unlock();
}

static inline void tachyum_ipi_reset_irq_on_cpu(TachyumIPIState *ipi, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_reset_interrupt(cpu, CPU_INTERRUPT_IPI);

    if (!is_locked) bql_unlock();
}

static inline uint8_t tachyum_ipi_kipicr_irql(uint64_t kipicr, uint8_t type)
{
    static uint64_t irql_type[][2] = {
        { R_xIPICR_IRQL0_MASK, R_xIPICR_IRQL0_SHIFT },
        { R_xIPICR_IRQL1_MASK, R_xIPICR_IRQL1_SHIFT },
        { R_xIPICR_IRQL2_MASK, R_xIPICR_IRQL2_SHIFT },
        { R_xIPICR_IRQL3_MASK, R_xIPICR_IRQL3_SHIFT },
    };
    return (kipicr & irql_type[IPI_TYPE_IDX(type)][0]) >> irql_type[IPI_TYPE_IDX(type)][1];
}

static inline bool tachyum_ipi_kipicr_en(uint64_t kipicr, uint8_t type)
{
    static uint64_t en_type[] = {
        R_xIPICR_EN0_MASK,
        R_xIPICR_EN1_MASK,
        R_xIPICR_EN2_MASK,
        R_xIPICR_EN3_MASK,
    };
    return !!(kipicr & en_type[IPI_TYPE_IDX(type)]);
}

static inline tachyum_ipicell tachyum_ipi_is_enabled_and_pending(TachyumIPIState *ipi, uint8_t type, uint64_t cellid)
{
    return (
        tachyum_ipicpu_get_cell(&ipi->type_en[type], cellid) &
        tachyum_ipicpu_get_cell(&ipi->pending_ipi[type], cellid)
    );
}

/* receiver-cpu context fn.
 * Check if there is some pending message for enabled type/channel.
 * CPU enable/disable and IRQL between CPU/IPI is not important.
 * WFI should be called when in idle task - mean it CPU_IRQL has the lowest priority */
static inline bool tachyum_ipi_can_release_wfi(CPUTACHYUMState *env, TachyumCPL at_cpl)
{
    uint64_t cpu_id = env_to_ipi_cpuid(env);
    TachyumIPIState *ipi = env_to_ipi(env);
    tachyum_ipicell cpumask = 0;

    uint64_t cellid = tachyum_ipicpu_to_cellid(cpu_id);
    for (uint32_t type = 0; type < TIC_IPI_TYPE_NR; type++) {
        cpumask |= tachyum_ipi_is_enabled_and_pending(ipi, type, cellid);
    }
    cpumask &= tachyum_ipicpu_to_cellmask(cpu_id);

    return !! cpumask;
}

/* receiver-cpu context fn.
 * Processor accepts/rejects interrupt request from IPI */
static inline void tachyum_ipi_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpu_cpl)
{
    uint64_t cpu_id = env_to_ipi_cpuid(env);
    TachyumIPIState *ipi = env_to_ipi(env);

    tachyum_ipi_reset_irq_on_cpu(ipi, ipi->cpus[cpu_id]);
    if (accepted) {
        tachyum_ipicpu_clr_atomic(&ipi->pending_ipi[IPI_TYPE_IDX(ipi->offered[cpu_id])], cpu_id);
    }
}

DeviceState *tachyum_ipi_create(uint8_t ipi_id, uint32_t numa_nr,
                               uint32_t cpu_nr, uint32_t cpu_ofs);

void tachyum_ipi_update_cpu_ie(CPUTACHYUMState *env, bool ie, TachyumCPL at_cpl);
void tachyum_ipi_update_prio_thld(CPUTACHYUMState *env, uint8_t irql, TachyumGID gid);
void tachyum_ipi_send_to_cpu(CPUTACHYUMState *env, uint64_t ra, uint64_t rb);
void tachyum_ipi_update_kipicr(CPUTACHYUMState *env, uint64_t val);
bool tachyum_ipi_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, uint64_t *isr, TachyumCPL cpu_cpl);

static inline void tachyum_ipi_change_state_complete(CPUTACHYUMState *env, TachyumCPL src_lvl, TachyumCPL dst_lvl, bool in_exc)
{
    // Right now IPI does not support delivery inside Guest/VM. Any IPI in VM is trapped at hypervisor level
    // and emulated by interrupt injection. Ergo IPI has use one bit (native privileged level) per cpu to
    // know if IE is on or off. Ergo, switching to Guest/VM means IPI peripheral can always deliver IPI interrupts.

    // NOTE: evaluate only on RFI, on exception entry we might loose / overwrite current exception
    if (!in_exc) {
        if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
            tachyum_ipi_update_cpu_ie(env, true, dst_lvl);
        } else {
            bool is_interruptible = (tachyum_cpl_is_supported(env, KERN_LVL) && tachyum_interruptable_at_cpl(env, KERN_LVL)) || 
                 (tachyum_cpl_is_supported(env, HYPV_LVL) && tachyum_interruptable_at_cpl(env, HYPV_LVL));
            tachyum_ipi_update_cpu_ie(env, is_interruptible, dst_lvl);
        }
    }
}

#endif
