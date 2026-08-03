#ifndef HW_TACHYUM_TIC_H
#define HW_TACHYUM_TIC_H

#include "hw/irq.h"
#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"

#define TYPE_TACHYUM_TIC "tachy.tic"

#define TACHYUM_TIC(obj) OBJECT_CHECK(TachyumTICState, (obj), TYPE_TACHYUM_TIC)

/* MMIO size of each TIC */
#define TACHYUM_TIC_MMIO_SIZE             (0x00100000)

/* Default relative CPU base */
/* TODO: Exact value is not in spec */
#define TACHYUM_TIC_CPU_BASE              (0x00000)
/* Single CPU memory space in Bytes */
#define TACHYUM_TIC_CPU_SPACE             (32)
/* Max number of cpus per TIC */
#define TACHYUM_TIC_CPU_MAX_NR            (32)

/* Default relative IRQ base */
/* TODO: Exact value is not in spec */
#define TACHYUM_TIC_IRQ_BASE              (0x10000)
/* Single IRQ memory space Bytes */
#define TACHYUM_TIC_IRQ_SPACE             (128)
/* Max number of interrupts per TIC */
#define TACHYUM_TIC_IRQ_MAX_NR            (8000)
/* Number if IRQ levels */
#define TACHYUM_TIC_IRQL_NR               (256)
/* Depth of outgoing queue */
#define TACHYUM_TIC_OUTG_NR               (32)
/* 512 bits in 32bit cells */
#define TACHYUM_TIC_CPUCELL_NR            (16)
/* Number of IRQL bitmap cells for 256 IRQL */
#define TACHYUM_TIC_IRQL_CELLS_NR         (8)

typedef uint16_t    tic_irqid_t;

typedef uint32_t    tic_cpucell_t;
typedef struct {
    tic_cpucell_t cells[TACHYUM_TIC_CPUCELL_NR];
} TachyumTICMap;

#define TIC_GID_TYPES 2

#define TIC_ANY_GUEST 65535 /* last valid value */

typedef struct TachyumTICState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    uint64_t            mmio_base;
    uint64_t            mmio_size;
    uint64_t            tic_id;
    /* accessing cpu struct */
    uint64_t            cpu_base;
    uint64_t            cpu_nr;
    /* accessing irq struct */
    uint64_t            irq_base;
    uint64_t            irq_nr;
    /* cpu domain offset */
    uint64_t            cpu_ofs;
    /* link to cpu instance */
    CPUState            **cpus;
    /* internal CPU table */
    void                *cpus_cam;
    /* internal IRQ table */
    void                *irqm;
    /* internal outgoing queue */
    void                *outg;
    /* Qemu specific, not in spec */
    void                *irql_map;
    /* priority list */
    tic_irqid_t         irql_list[TACHYUM_TIC_IRQL_NR];
    /* Priority list bitmap */
    uint32_t            irql_bits[TACHYUM_TIC_IRQL_CELLS_NR];
    /* internal Outgoing queue */
    uint32_t            outg_counter;
    /* Qemu specific, not in spec */
    TachyumTICMap         pending_not_claimed[TIC_GID_TYPES];
    /* Qemu specific, not in spec */
    TachyumTICMap         cpu_ie[TIC_GID_TYPES];
    TachyumTICMap         pending[TIC_GID_TYPES];
    QemuMutex           lock;
    uint64_t            highest_cpl;
} TachyumTICState;

void tachyum_tic_update_prio_thld(CPUTACHYUMState *env, uint8_t irql, TachyumGID gid);

void tachyum_tic_update_cpu_ie(CPUTACHYUMState *env, bool ie, TachyumGID gid);
bool tachyum_tic_claim(CPUTACHYUMState *env, target_ulong *irq_num, target_ulong *irq_prio, TachyumGID gid);
void tachyum_tic_eoi(CPUTACHYUMState *env, target_ulong eoi_val, TachyumGID gid);
bool tachyum_tic_is_pending(CPUTACHYUMState *env, TachyumGID gid);

DeviceState *tachyum_tic_create(uint8_t tic_id, hwaddr mem_base,
    uint32_t mem_size, uint32_t cpu_nr, uint32_t cpu_ofs, uint32_t irq_nr);

void tachyum_tic_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpl);
bool tachyum_tic_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, TachyumCPL cpu_cpl, TachyumGID gid);
bool tachyum_tic_can_release_wfi(CPUTACHYUMState *env, TachyumGID gid);

static inline void tachyum_tic_change_state_complete(CPUTACHYUMState *env, TachyumCPL src_lvl, TachyumCPL dst_lvl, bool in_exc)
{
    // NOTE: evaluate only on RFI, on exception entry we might loose / overwrite current exception
    if (!in_exc) {
        if (tachyum_is_in_guest(env, tachyum_cpl(env))) {
            tachyum_tic_update_cpu_ie(env, true, 0);
            tachyum_tic_update_cpu_ie(env, tachyum_interruptable_at_cpl(env, KERN_LVL), env->spr[CSR_HGID]);
        } else {
            bool is_interruptible = (tachyum_cpl_is_supported(env, KERN_LVL) && tachyum_interruptable_at_cpl(env, KERN_LVL)) || 
                 (tachyum_cpl_is_supported(env, HYPV_LVL) && tachyum_interruptable_at_cpl(env, HYPV_LVL));
            tachyum_tic_update_cpu_ie(env, is_interruptible, 0);
            tachyum_tic_update_cpu_ie(env, false, TIC_ANY_GUEST);
        }
    }
}

#endif
