#ifndef HW_TACHYUM_MCRGEN_H
#define HW_TACHYUM_MCRGEN_H

#include "qemu/main-loop.h"
#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"

#define TYPE_TACHYUM_MCRGEN "tachy.mcrgen"

#define TACHYUM_MCRGEN(obj) OBJECT_CHECK(TachyumMCRGenState, (obj), TYPE_TACHYUM_MCRGEN)

#define TACHYUM_MCRGEN_CPUCELL_NR            (16)

typedef uint32_t tachyum_mcrcell_t;
typedef struct {
    tachyum_mcrcell_t cells[TACHYUM_MCRGEN_CPUCELL_NR];
} tachyum_mcrmap_t;

#include "hw/tachy/tachy_devutils.h"

/* Generate 'mcrcpu' functions */
TACHYUM_UTILS_CELL_FNS(tachyum_mcrcell_t, tachyum_mcrmap_t, mcrcpu)

typedef struct TachyumMCRGenState {
    SysBusDevice parent_obj;
    uint64_t cpu_nr;
    uint64_t cpu_ofs;
    tachyum_mcrmap_t cpu_ie;
    tachyum_mcrmap_t icmcr_en;
    tachyum_mcrmap_t pending;
    CPUState **cpus;
    uint64_t rcnt;
    uint64_t *rbuf;
    QEMUTimer *timer;
    bool scheduled;
    bool enabled;
    uint64_t err_counter;
    uint64_t *icmcr;
    uint64_t injc0;
    uint64_t injc1;
    uint64_t injs1;
} TachyumMCRGenState;

static inline TachyumMCRGenState *env_to_mcrgen(CPUTACHYUMState *env)
{
    return env->dev_mcrgen;
}

static inline uint64_t env_to_mcrgen_cpuid(CPUTACHYUMState *env)
{
    uint64_t cpu_id = env_to_cpuid(env);
    uint64_t cpu_ofs = env_to_mcrgen(env)->cpu_ofs;
    assert(cpu_ofs <= cpu_id);
    return cpu_id - cpu_ofs;
}

DeviceState *tachyum_mcrgen_create(uint32_t cpu_nr);
bool tachyum_mcrgen_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, uint64_t *isr, TachyumCPL cpu_cpl);
void tachyum_mcrgen_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpl);
void tachyum_mcrgen_update_mcr_control(CPUTACHYUMState *env, uint64_t regval);
void tachyum_mcrgen_update_icmcr(CPUTACHYUMState *env, uint64_t val);
void tachyum_mcrgen_update_cpu_ie(CPUTACHYUMState *env, bool ie, TachyumCPL at_cpl);

void tachyum_mcrgen_inj_write(CPUTACHYUMState *env, uint64_t regno, uint64_t val);
uint64_t tachyum_mcrgen_inj_read(CPUTACHYUMState *env, uint64_t regno);

static inline bool tachyum_mcrgen_can_release_wfi(CPUTACHYUMState *env, TachyumCPL at_cpl)
{
    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    if (mcrgen == NULL)
        return false;

    uint64_t cpu_id = env_to_mcrgen_cpuid(env);
    uint8_t cell_id = tachyum_mcrcpu_to_cellid(cpu_id);
    tachyum_mcrcell_t cpumask = tachyum_mcrcpu_to_cellmask(cpu_id);

    return !!((
        tachyum_mcrcpu_get_cell(&mcrgen->pending, cell_id) &
        tachyum_mcrcpu_get_cell(&mcrgen->icmcr_en, cell_id) &
        cpumask
    ) && mcrgen->enabled);
}

static inline void tachyum_mcrgen_set_pending(TachyumMCRGenState *mcrgen, uint64_t cpu_id)
{
    tachyum_mcrcpu_set(&mcrgen->pending, cpu_id);
}

static inline void tachyum_mcrgen_clear_pending(TachyumMCRGenState *mcrgen, uint64_t cpu_id)
{
    tachyum_mcrcpu_clr(&mcrgen->pending, cpu_id);
}

static inline tachyum_mcrcell_t tachyum_mcrgen_can_deliver_irq(TachyumMCRGenState *mcrgen, uint64_t cpu_id)
{
    uint8_t cell_id = tachyum_mcrcpu_to_cellid(cpu_id);
    tachyum_mcrcell_t cpumask = tachyum_mcrcpu_to_cellmask(cpu_id);
    return (
        tachyum_mcrcpu_get_cell(&mcrgen->cpu_ie, cell_id) &
        tachyum_mcrcpu_get_cell(&mcrgen->pending, cell_id) &
        tachyum_mcrcpu_get_cell(&mcrgen->icmcr_en, cell_id) &
        cpumask
    ) && mcrgen->enabled;
}

static inline void tachyum_mcrgen_change_state_complete(CPUTACHYUMState *env, TachyumCPL src_lvl, TachyumCPL dst_lvl, bool in_exc)
{
    // Right now IPI does not support delivery inside Guest/VM. Any IPI in VM is trapped at hypervisor level
    // and emulated by interrupt injection. Ergo IPI has use one bit (native privileged level) per cpu to
    // know if IE is on or off. Ergo, switching to Guest/VM means IPI peripheral can always deliver IPI interrupts.

    // NOTE: evaluate only on RFI, on exception entry we might loose / overwrite current exception
    if (!in_exc) {
        if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
            tachyum_mcrgen_update_cpu_ie(env, true, dst_lvl);
        } else {
            bool is_interruptible = (tachyum_cpl_is_supported(env, KERN_LVL) && tachyum_interruptable_at_cpl(env, KERN_LVL)) || 
                 (tachyum_cpl_is_supported(env, HYPV_LVL) && tachyum_interruptable_at_cpl(env, HYPV_LVL));
            tachyum_mcrgen_update_cpu_ie(env, is_interruptible, dst_lvl);
        }
    }
}

#define TACHYUM_NIMGEN_RBUFSIZE (1024)

#endif
