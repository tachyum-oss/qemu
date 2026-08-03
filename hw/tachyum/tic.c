#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/log.h"
#include "qemu/error-report.h"
#include "hw/pci/msi.h"
#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"
#include "hw/qdev-properties.h"
#include "hw/tachy/tachy_tic.h"
#include "qemu/main-loop.h"
#include "system/kvm.h"

#include "hw/tachy/tachy_devutils.h"

/* Uncomment to enable Big Qemu lock */
//#define TACHYUM_TIC_USE_BQL

/* Generate 'ticcpu' functions */
TACHYUM_UTILS_CELL_FNS(tic_cpucell_t, TachyumTICMap, ticcpu)

typedef uint32_t    tic_cpuid_t;
typedef uint8_t     tic_irql_t;
typedef uint16_t    tic_irqid_t;

#define TIC_INVALID_CPU_ID      ((tic_cpuid_t)(~(0U)))
#define TIC_INVALID_IRQ_ID      ((tic_irqid_t)(~(0U)))
#define TIC_INVALID_OUTG_IDX    ((uint8_t)(~(0U)))

/* HW uses only two bits, don't use mask */
typedef enum TachyumIRQState {
    TIC_IRQ_INACTIVE    = 0x0,
    TIC_IRQ_ASSERTED    = 0x1,
    TIC_IRQ_ASSIGNED    = 0x3,
} TachyumIRQState;

typedef struct TachyumIRQControl {
    uint32_t gid        :8;
    uint32_t irql       :8;
    uint32_t res        :8;
    uint32_t retry      :2;
    uint32_t broadcast  :2;
    uint32_t coalesce   :2;
    uint32_t type       :1;
    uint32_t enable     :1;
} TachyumIRQControl;

typedef struct TachyumIRQStatus {
    uint32_t source     :10;
    uint32_t res1       :6;
    uint32_t age        :4;
    uint32_t coal_count :4;
    uint32_t res2       :7;
    uint32_t state      :1;
} TachyumIRQStatus;

typedef struct TachyumIRQPointers {
    uint32_t prev:13;
    uint32_t res1:3;
    uint32_t next:13;
    uint32_t res2:3;
} TachyumIRQPointers;

typedef struct TachyumIRQ {
    TachyumTICMap         affinity;
    TachyumIRQPointers    ptrs;
    TachyumIRQStatus      status;
    TachyumIRQControl     ctrl;
} TachyumIRQ;

typedef struct TachyumOutgQControl {
    uint32_t gid        :8;
    uint32_t res1       :16;
    uint32_t retry      :2;
    uint32_t broadcast  :2;
    uint32_t res2       :3;
    uint32_t pending     :1;
} TachyumOutgQControl;

typedef struct TachyumOutgQStatus {
    uint32_t source     :10;
    uint32_t res1       :6;
    uint32_t age        :4;
    uint32_t attempts   :2;
    uint32_t res2       :8;
    uint32_t state      :1;
} TachyumOutgQStatus;

typedef struct TachyumOutgQIRQ {
    uint32_t irql       :8;
    uint32_t irq        :13;
    uint32_t res1       :2;
    uint32_t aff_next   :9;
} TachyumOutgQIRQ;

typedef struct TachyumOutgQ {
    TachyumTICMap         affinity;
    TachyumOutgQIRQ       irq;
    TachyumOutgQStatus    status;
    TachyumOutgQControl   ctrl;
} TachyumOutgQ;

typedef struct TachyumCAMTrack {
    /* CPU IRQL */
    uint32_t irql       :8;
    uint32_t gid        :8;
    uint32_t outst      :8;
    uint32_t res1       :7;
    uint32_t active     :1;
} TachyumCAMTrack;

/* Qemu specific fields */
typedef struct TachyumCAMPriv {
    /* TIC IRQL of CPU */
    tic_irql_t      irql;
    uint8_t         outg_idx;
} TachyumCAMPriv;

typedef struct TachyumCAM {
    TachyumCAMTrack   tracker;
    TachyumCAMPriv    priv;
} TachyumCAM;

#define tic_irqm(idx) (((TachyumIRQ*)tic->irqm)[(idx)])
#define tic_outg(idx) (((TachyumOutgQ*)tic->outg)[(idx)])
#define irql_map(idx) (((TachyumTICMap*)tic->irql_map)[(idx)])
#define tic_cam(idx)  (((TachyumCAM*)tic->cpus_cam)[(idx)])

#define tachyum_tic_has_higher_irql tachyum_has_higher_prio

#define in_range(start, size, x) \
    (((x) >= (start)) && ((x) < (start) + (size)))

#define in_nr_range(start, nr, width, x) \
    in_range(start, ((nr) * (width)), x)

#define in_field_range(type, field, x) \
    in_range(offsetof(type, field), sizeof_field(type, field), (x))

static inline TachyumTICState *env_to_tic(CPUTACHYUMState *env)
{
    return env->dev_tic;
}

static inline uint64_t env_to_tic_cpuid(CPUTACHYUMState *env)
{
    uint64_t cpu_id = env_to_cpuid(env);
    uint64_t cpu_ofs = env_to_tic(env)->cpu_ofs;
    assert(cpu_ofs <= cpu_id);
    return cpu_id - cpu_ofs;
}

static inline uint64_t cpuid_to_qcpuid(TachyumTICState *ipi, uint64_t cpu_id)
{
    return ipi->cpu_ofs + cpu_id;
}

static inline void tachyum_tic_lock(TachyumTICState *tic)
{
    qemu_mutex_lock(&tic->lock);
}

static inline void tachyum_tic_unlock(TachyumTICState *tic)
{
    qemu_mutex_unlock(&tic->lock);
}

/* Shift / mask is all all about division / modulo of 32 to hit ID / BIT in uint32_t[] */
#define IRQL_CELL_ID(irql)              ((irql) >> 5)
#define IRQL_CELL_BIT(irql)             (1 << ((irql) & 0x1F))
#define CELL_AND_BIT_TO_IRQL(id, bit)   (((id) << 5) + (bit))

static inline void tic_irqlmap_set_bit(TachyumTICState *tic, TachyumIRQL irql)
{
    tic->irql_bits[IRQL_CELL_ID(irql)] |= IRQL_CELL_BIT(irql);
}

static inline void tic_irqlmap_clr_bit(TachyumTICState *tic, TachyumIRQL irql)
{
    tic->irql_bits[IRQL_CELL_ID(irql)] &= ~IRQL_CELL_BIT(irql);
}

static inline uint32_t tic_irqlmap_bits(TachyumTICState *tic, uint8_t cell_id)
{
    return tic->irql_bits[cell_id];
}

static inline TachyumIRQL tic_irqlbits_find_and_clear(uint32_t *bits, uint8_t cell_id)
{
    uint32_t position = ffsl(*bits) - 1;
    (*bits) &= ~(1 << position);
    return CELL_AND_BIT_TO_IRQL(cell_id, position);
}

static inline int tachyum_tic_addr_to_idx(TachyumTICState *tic, uint64_t addr, uint64_t width, uint64_t max_nr, uint64_t *idx, uint64_t *ofs)
{
    *idx = addr / (width);
    *ofs = addr - ((*idx) * (width));
    return (*idx) >= max_nr;
}

static inline uint64_t tachyum_tic_generic_read(TachyumTICState *tic, void *base, uint64_t addr, uint8_t size)
{
    uint64_t tmp;
    /* Expect only 32bit access */
    assert(size == 4);
    tmp = *((uint32_t*)((uint64_t)base + addr));
    return tmp;
}

static inline void tachyum_tic_generic_write(TachyumTICState *tic, void *base, uint64_t addr, uint64_t value, uint8_t size)
{
    /* Expect only 32bit access */
    assert(size == 4);
    *((uint32_t*)((uint64_t)base + addr)) = value;
}

/* Ignore unsigned comparison with '0' */
#pragma GCC push_options
#pragma GCC diagnostic ignored "-Wtype-limits"

static void tachyum_tic_write(void *opaque, hwaddr addr, uint64_t value, unsigned size)
{
    TachyumTICState *tic = opaque;
    uint64_t idx, ofs, rel_addr;
    (void)tic;

    if (in_nr_range(tic->irq_base, tic->irq_nr, TACHYUM_TIC_IRQ_SPACE, addr)) {
        rel_addr = addr - tic->irq_base;
        if (tachyum_tic_addr_to_idx(tic, rel_addr, TACHYUM_TIC_IRQ_SPACE, tic->irq_nr, &idx, &ofs)) {
            qemu_log_mask(LOG_GUEST_ERROR,
                "TIC: invalid IRQ mmio write at %" HWADDR_PRIx ", index %" PRIu64 "\n", addr, idx);
        }
        if (in_field_range(TachyumIRQ, affinity, ofs)) {
            tachyum_tic_generic_write(tic, &tic_irqm(idx), ofs, value, size);
        } else if (in_field_range(TachyumIRQ, ctrl, ofs)) {
            tachyum_tic_generic_write(tic, &tic_irqm(idx), ofs, value, size);
        } else {
            qemu_log_mask(LOG_GUEST_ERROR,
                "TIC: invalid IRQ mmio write at %" HWADDR_PRIx ", index %" PRIu64 ", offset %" PRIu64 "\n",addr, idx, ofs);
        }
    } else {
        qemu_log_mask(LOG_GUEST_ERROR, "TIC: invalid IRQ mmio write at %" HWADDR_PRIx "\n", addr);
    }
}

static uint64_t tachyum_tic_read(void *opaque, hwaddr addr, unsigned size)
{
    TachyumTICState *tic = opaque;
    uint64_t idx, ofs, rel_addr;
    uint64_t value = 0;

    if (in_nr_range(tic->irq_base, tic->irq_nr, TACHYUM_TIC_IRQ_SPACE, addr)) {
        rel_addr = addr - tic->irq_base;
        if (tachyum_tic_addr_to_idx(tic, rel_addr, TACHYUM_TIC_IRQ_SPACE, tic->irq_nr, &idx, &ofs)) {
            qemu_log_mask(LOG_GUEST_ERROR,
                "TIC: invalid IRQ mmio read at %" HWADDR_PRIx ", index %" PRIu64 "\n", addr, idx);
        }
        if (in_field_range(TachyumIRQ, affinity, ofs)) {
            value = tachyum_tic_generic_read(tic, &tic_irqm(idx), ofs, size);
        } else if (in_field_range(TachyumIRQ, ctrl, ofs)) {
            value = tachyum_tic_generic_read(tic, &tic_irqm(idx), ofs, size);
        } else {
            qemu_log_mask(LOG_GUEST_ERROR,
                "TIC: invalid IRQ mmio read at %" HWADDR_PRIx ", index %" PRIu64 ", offset %" PRIu64 "\n",addr, idx, ofs);
        }
    } else {
        qemu_log_mask(LOG_GUEST_ERROR, "TIC: invalid IRQ mmio read at %" HWADDR_PRIx "\n", addr);
    }

    return value;
}

#pragma GCC pop_options

static inline void tachyum_tic_set_cpu_ie(TachyumTICState *tic, tic_cpuid_t cpu_id, TachyumGID gid)
{
    tachyum_ticcpu_set(&tic->cpu_ie[!!gid], cpu_id);
}

static inline void tachyum_tic_clear_cpu_ie(TachyumTICState *tic, tic_cpuid_t cpu_id, TachyumGID gid)
{
    tachyum_ticcpu_clr(&tic->cpu_ie[!!gid], cpu_id);
}

static inline void tachyum_tic_raise_irq_on_cpu(TachyumTICState *tic, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_interrupt(cpu, CPU_INTERRUPT_EXTINT);

    if (!is_locked) bql_unlock();
}

static inline void tachyum_tic_reset_irq_on_cpu(TachyumTICState *tic, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_reset_interrupt(cpu, CPU_INTERRUPT_EXTINT);

    if (!is_locked) bql_unlock();
}

static const MemoryRegionOps tachyum_tic_ops = {
    .read = tachyum_tic_read,
    .write = tachyum_tic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4
    },
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void tachyum_tic_irql_list_insert(TachyumTICState *tic, tic_irqid_t irq_id, tic_irql_t irql)
{
    tic_irqid_t head_idx = tic->irql_list[irql];
    if (head_idx == TIC_INVALID_IRQ_ID) {
        tic->irql_list[irql] = irq_id;
        tic_irqlmap_set_bit(tic, irql);
        tic_irqm(irq_id).ptrs.prev = irq_id;
        tic_irqm(irq_id).ptrs.next = irq_id;
    } else {
        tic_irqid_t next_idx = tic_irqm(head_idx).ptrs.next;
        tic_irqm(head_idx).ptrs.next = irq_id;
        tic_irqm(next_idx).ptrs.prev = irq_id;
        tic_irqm(irq_id).ptrs.next = next_idx;
        tic_irqm(irq_id).ptrs.prev = head_idx;
    }
    tic_irqm(irq_id).status.state = TIC_IRQ_ASSERTED;
}

static void tachyum_tic_irql_list_remove(TachyumTICState *tic, tic_irqid_t irq_id, TachyumIRQState irq_state)
{
    tic_irql_t irql = tic_irqm(irq_id).ctrl.irql;
    tic_irqid_t head_idx = tic->irql_list[irql];

    tic_irqid_t next_idx = tic_irqm(irq_id).ptrs.next;
    tic_irqid_t prev_idx = tic_irqm(irq_id).ptrs.prev;
    tic_irqm(next_idx).ptrs.prev = tic_irqm(irq_id).ptrs.prev;
    tic_irqm(prev_idx).ptrs.next = tic_irqm(irq_id).ptrs.next;

    if (head_idx == irq_id) {
        if (irq_id == tic_irqm(irq_id).ptrs.next) {
            tic->irql_list[irql] = TIC_INVALID_IRQ_ID;
            tic_irqlmap_clr_bit(tic, irql);
        } else {
            tic->irql_list[irql] = tic_irqm(irq_id).ptrs.next;
        }
    }

    tic_irqm(irq_id).status.state = irq_state;
}

static TachyumGID tachyum_tic_gid(TachyumTICState *tic, target_ulong irq_id)
{
    return tic_irqm(irq_id).ctrl.gid;
}

static bool tachyum_tic_irq_match_gid(TachyumTICState *tic, target_ulong irq_id, TachyumGID gid)
{
    TachyumGID irq_gid = tic_irqm(irq_id).ctrl.gid;
    return irq_gid == gid;
}

static bool tic_claim_one_waiting_irq_at_irql_for_cpu_gid(
    TachyumTICState *tic, tic_cpuid_t cpu_id, target_ulong *irq_num, target_ulong *irq_prio, tic_irql_t irql, TachyumGID gid)
{
    tic_irqid_t head_irq_id = tic->irql_list[irql];
    tic_irqid_t curs_irq_id = head_irq_id;
    tic_cpucell_t cpumask, this_cpumask = tachyum_ticcpu_to_cellmask(cpu_id);

    assert(TIC_INVALID_IRQ_ID != tic->irql_list[irql]);
    uint8_t cell_idx = tachyum_ticcpu_to_cellid(cpu_id);

    do {
        cpumask = this_cpumask & tic_irqm(curs_irq_id).affinity.cells[cell_idx];
        if (!cpumask || !tachyum_tic_irq_match_gid(tic, curs_irq_id, gid)) {
            /* No match, skip to next */
            curs_irq_id = tic_irqm(curs_irq_id).ptrs.next;
        } else {
            /* Return highest */
            *irq_num = curs_irq_id;
            *irq_prio = tic_irqm(curs_irq_id).ctrl.irql;
            tachyum_tic_irql_list_remove(tic, curs_irq_id, TIC_IRQ_INACTIVE);
            return true;
        }
    } while (curs_irq_id != head_irq_id);

    return false;
}

static bool tic_claim_one_waiting_irq_for_cpu_gid(TachyumTICState *tic, tic_cpuid_t cpu_id, target_ulong *irq_num, target_ulong *irq_prio, TachyumGID gid)
{
    TachyumIRQL irql;
    uint32_t bits;

    for (uint32_t cell_id = 0; cell_id < TACHYUM_TIC_IRQL_CELLS_NR; cell_id++) {
        bits = tic_irqlmap_bits(tic, cell_id);
        while (bits != 0) {
            irql = tic_irqlbits_find_and_clear(&bits, cell_id);
            if (tic_claim_one_waiting_irq_at_irql_for_cpu_gid(tic, cpu_id, irq_num, irq_prio, irql, gid))
                return true;
        }
    }

    return false;
}

static void tachyum_tic_process_irq_request(TachyumTICState *tic, tic_irqid_t irq_id, int level)
{
    if (tic_irqm(irq_id).status.state == TIC_IRQ_INACTIVE) {
        tachyum_tic_irql_list_insert(tic, irq_id, tic_irqm(irq_id).ctrl.irql);
    }
    /* What should we do if is already active, age_count++ ? */
}

static tic_cpucell_t tachyum_tic_match_cell_to_poke(TachyumTICState *tic, tic_irqid_t irq_id, TachyumGID gid, uint32_t cell_idx) {
    tic_cpucell_t cpumask = tic_irqm(irq_id).affinity.cells[cell_idx];
    cpumask &= tachyum_ticcpu_get_cell(&tic->cpu_ie[!!gid], cell_idx);
    return cpumask;
}

/* affinity && cpu_ie_at_lvl && not_poked */
static tic_cpuid_t tachyum_tic_match_irq_with_cpu(TachyumTICState *tic, TachyumGID gid, tic_irqid_t irq_id) {
    tic_cpucell_t cpumask;
    for (uint32_t cell_idx = 0; cell_idx < TACHYUM_TIC_CPUCELL_NR; cell_idx++) {
        cpumask = tachyum_tic_match_cell_to_poke(tic, irq_id, gid, cell_idx);
        if (cpumask)
            return tachyum_ticcpu_by_cellmask(cpumask, cell_idx);
    }
    return TIC_INVALID_CPU_ID;
}

static void tachyum_tic_make_cpu_pending(TachyumTICState *tic, uint64_t cpu_id, TachyumGID gid)
{
    tachyum_ticcpu_set(&tic->pending[!!gid], cpu_id);
}

static bool tachyum_tic_find_one_waiting_irq_at_irql_and_make_cpu_at_gid_pending(
    TachyumTICState *tic, tic_irql_t irql, TachyumGID gid, tic_cpuid_t cpu_id)
{
    tic_irqid_t head_irq_id = tic->irql_list[irql];
    tic_irqid_t curs_irq_id = head_irq_id;
    tic_cpucell_t cpumask, this_cpumask = tachyum_ticcpu_to_cellmask(cpu_id);

#if defined(TACHYUM_TIC_USE_BQL)
    assert(bql_locked());
#endif

    assert(TIC_INVALID_IRQ_ID != tic->irql_list[irql]);
    uint8_t cell_idx = tachyum_ticcpu_to_cellid(cpu_id);

    do {
        cpumask = tachyum_tic_match_cell_to_poke(tic, curs_irq_id, gid, cell_idx);
        cpumask &= this_cpumask;
        if (!cpumask || !tachyum_tic_irq_match_gid(tic, curs_irq_id, gid)) {
            curs_irq_id = tic_irqm(curs_irq_id).ptrs.next;
        } else {
            tachyum_tic_make_cpu_pending(tic, cpu_id, gid);
            return true;
        }
    } while (curs_irq_id != head_irq_id);

    return false;
}

static bool tachyum_tic_find_one_waiting_irq_and_make_cpu_gid_pending(
    TachyumTICState *tic, TachyumGID gid, tic_cpuid_t cpu_id)
{
    TachyumIRQL irql;
    uint32_t bits;

#if defined(TACHYUM_TIC_USE_BQL)
    assert(bql_locked());
#endif

    for (uint32_t cell_id = 0; cell_id < TACHYUM_TIC_IRQL_CELLS_NR; cell_id++) {
        bits = tic_irqlmap_bits(tic, cell_id);
        while (bits != 0) {
            irql = tic_irqlbits_find_and_clear(&bits, cell_id);
            if (tachyum_tic_find_one_waiting_irq_at_irql_and_make_cpu_at_gid_pending(tic, irql, gid, cpu_id))
                return true;
        }
    }

    /* No appropriate interrupt at all */
    return false;
}

/* Notify CPU to make interrupt offer */
static void tachyum_tic_poke_self_pending(TachyumTICState *tic, uint64_t cpu_id, TachyumGID gid)
{
#if defined(TACHYUM_TIC_USE_BQL)
    assert(bql_locked());
#endif

    if (tachyum_ticcpu_is_set(&tic->pending[!!gid], cpu_id)) {
        tachyum_tic_raise_irq_on_cpu(tic, tic->cpus[cpu_id]);
    }
}

void tachyum_tic_update_prio_thld(CPUTACHYUMState *env, uint8_t irql, TachyumGID gid)
{
    uint64_t cpu_id = env_to_tic_cpuid(env);
    TachyumTICState *tic = env_to_tic(env);

#if defined(TACHYUM_TIC_USE_BQL)
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();
#else
    tachyum_tic_lock(tic);
#endif

    tachyum_ticcpu_clr(&tic->pending[!!gid], cpu_id);
    tachyum_tic_find_one_waiting_irq_and_make_cpu_gid_pending(tic, gid, cpu_id);

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_unlock(tic);
#endif

    tachyum_tic_poke_self_pending(tic, cpu_id, gid);

#if defined(TACHYUM_TIC_USE_BQL)
    if (!is_locked) bql_unlock();
#endif
}

static void tachyum_tic_kvm_irq_request(void *opaque, int irq, int level)
{
#ifdef CONFIG_KVM
    if (level > 0)
        kvm_set_irq(kvm_state, irq, !!level);
#endif
}

static void tachyum_tic_irq_request(void *opaque, int irq, int level)
{
    TachyumTICState *tic = (TachyumTICState*)opaque;
    tic_cpuid_t cpu_id = TIC_INVALID_CPU_ID;
    TachyumGID gid = 0;
    assert(irq < tic->irq_nr);

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_lock(tic);
#endif

    if (tic_irqm(irq).ctrl.enable && level > 0) {
        tachyum_tic_process_irq_request(tic, irq, level);

        gid = tachyum_tic_gid(tic, irq);
        cpu_id = tachyum_tic_match_irq_with_cpu(tic, gid, irq);
        if (cpu_id != TIC_INVALID_CPU_ID) {
            tachyum_tic_make_cpu_pending(tic, cpu_id, gid);
        }
    }

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_unlock(tic);
#endif

    /* expecting that device already locked BQL */
    assert(bql_locked());

    if (cpu_id != TIC_INVALID_CPU_ID) {
        tachyum_tic_poke_self_pending(tic, cpu_id, gid);
    }
}

void tachyum_tic_eoi(CPUTACHYUMState *env, target_ulong eoi_val, TachyumGID gid)
{
    tic_cpuid_t cpu_id = env_to_tic_cpuid(env);
    TachyumTICState *tic = env_to_tic(env);
    (void)tic;
    (void)cpu_id;

#if defined(TACHYUM_TIC_USE_BQL)
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();
#else
    tachyum_tic_lock(tic);
#endif

    //tachyum_tic_update_tracking(tic, cpu_id, tic_cam(cpu_id).tracker.irql);

#if defined(TACHYUM_TIC_USE_BQL)
    if (!is_locked) bql_unlock();
#else
    tachyum_tic_unlock(tic);
#endif
}

bool tachyum_tic_claim(CPUTACHYUMState *env, target_ulong *irq_num, target_ulong *irq_prio, TachyumGID gid)
{
#if defined(TACHYUM_TIC_USE_BQL)
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();
#endif

    bool result = true, reset_irq = false;
    tic_cpuid_t cpu_id = env_to_tic_cpuid(env);
    TachyumTICState *tic = env_to_tic(env);
    (void)reset_irq;

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_lock(tic);
#endif

    if (!tic_claim_one_waiting_irq_for_cpu_gid(tic, cpu_id, irq_num, irq_prio, gid)) {
        *irq_num = IRQ_NONE;
        *irq_prio = PRIO_IDLE;
        result = false;
    }

    tachyum_ticcpu_clr(&tic->pending[!!gid], cpu_id);
    tachyum_tic_find_one_waiting_irq_and_make_cpu_gid_pending(tic, cpu_id, gid);

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_unlock(tic);
#endif

#if defined(TACHYUM_TIC_USE_BQL)
    if (!is_locked) bql_unlock();
#endif

    return result;
}

static bool tachyum_tic_find_one_irq_at_irql_for_cpu_gid_to_claim(
    TachyumTICState *tic, tic_irql_t irql, tic_cpuid_t cpu_id, TachyumGID gid)
{
    tic_irqid_t head_irq_id = tic->irql_list[irql];
    tic_irqid_t curs_irq_id = head_irq_id;
    tic_cpucell_t cpumask, this_cpumask = tachyum_ticcpu_to_cellmask(cpu_id);

    assert(TIC_INVALID_IRQ_ID != tic->irql_list[irql]);
    uint8_t cell_idx = tachyum_ticcpu_to_cellid(cpu_id);

    do {
        cpumask = tachyum_tic_match_cell_to_poke(tic, curs_irq_id, gid, cell_idx);
        cpumask &= this_cpumask;
        if (!cpumask) {
            /* Not our CPU */
            curs_irq_id = tic_irqm(curs_irq_id).ptrs.next;
        } else if (gid != tic_irqm(curs_irq_id).ctrl.gid) {
            curs_irq_id = tic_irqm(curs_irq_id).ptrs.next;
        } else {
            return true;
        }
    } while (curs_irq_id != head_irq_id);

    return false;
}

static bool tachyum_tic_find_one_irq_for_cpu_at_gid_to_claim(
    TachyumTICState *tic, uint64_t cpu_id, TachyumGID gid, uint8_t *irql_out)
{
    TachyumIRQL irql;
    uint32_t bits;

    for (uint32_t cell_id = 0; cell_id < TACHYUM_TIC_IRQL_CELLS_NR; cell_id++) {
        bits = tic_irqlmap_bits(tic, cell_id);
        while (bits != 0) {
            irql = tic_irqlbits_find_and_clear(&bits, cell_id);
            if (tachyum_tic_find_one_irq_at_irql_for_cpu_gid_to_claim(tic, irql, cpu_id, gid)) {
                *irql_out = irql;
                return true;
            }
        }
    }

    return false;
}

void tachyum_tic_update_cpu_ie(CPUTACHYUMState *env, bool ie, TachyumGID gid)
{
    uint64_t cpu_id = env_to_tic_cpuid(env);
    TachyumTICState *tic = env_to_tic(env);
    bool reset_irq = false;
    (void)reset_irq;

#if defined(TACHYUM_TIC_USE_BQL)
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();
#endif

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_lock(tic);
#endif

    /* Update CAM tracker */
    if (ie) {
        assert(gid != TIC_ANY_GUEST);
        tachyum_tic_set_cpu_ie(tic, cpu_id, gid);
        tachyum_tic_find_one_waiting_irq_and_make_cpu_gid_pending(tic, gid, cpu_id);
    } else {
        tachyum_tic_clear_cpu_ie(tic, cpu_id, gid);
    }

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_unlock(tic);
#endif

    if (ie) {
        tachyum_tic_poke_self_pending(tic, cpu_id, gid);
    }

#if defined(TACHYUM_TIC_USE_BQL)
    if (!is_locked) bql_unlock();
#endif
}

/* What IRQ_attribute (comparable CPL + IRQL) can TIC offers at CPL level */
bool tachyum_tic_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, TachyumCPL cpu_cpl, TachyumGID gid)
{
    tic_cpuid_t cpu_id = env_to_tic_cpuid(env);
    TachyumTICState *tic = env_to_tic(env);
    uint8_t irql;
    bool status = false;

    if (cpu_cpl == SYSM_LVL)
        return false;

#if defined(TACHYUM_TIC_USE_BQL)
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();
#endif

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_lock(tic);
#endif

    if (tachyum_tic_find_one_irq_for_cpu_at_gid_to_claim(tic, cpu_id, gid, &irql)) {
        *irqattr = create_irqattr(cpu_cpl, irql);
        status = true;
    }

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_unlock(tic);
#endif

#if defined(TACHYUM_TIC_USE_BQL)
    if (!is_locked) bql_unlock();
#endif

    /* Nothing to offer */
    return status;
}

/* CPU response to previous 'tachyum_tic_offers_irqattr' */
void tachyum_tic_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpl)
{
    tic_cpuid_t cpu_id = env_to_tic_cpuid(env);
    TachyumTICState *tic = env_to_tic(env);

    tachyum_tic_reset_irq_on_cpu(tic, tic->cpus[cpu_id]);
    /* Do nothing claim will perform the action */
}

bool tachyum_tic_can_release_wfi(CPUTACHYUMState *env, TachyumGID gid)
{
    tic_cpuid_t cpu_id = env_to_tic_cpuid(env);
    TachyumTICState *tic = env_to_tic(env);
    bool status;

#if defined(TACHYUM_TIC_USE_BQL)
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();
#endif

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_lock(tic);
#endif

    TachyumIRQL irql = 0;
    status = tachyum_tic_find_one_irq_for_cpu_at_gid_to_claim(
        tic, cpu_id, gid, &irql);

#if !defined(TACHYUM_TIC_USE_BQL)
    tachyum_tic_unlock(tic);
#endif

#if defined(TACHYUM_TIC_USE_BQL)
    if (!is_locked) bql_unlock();
#endif

    return status;
}

static void tachyum_tic_realize(DeviceState *dev, Error **errp)
{
    TachyumTICState *tic = TACHYUM_TIC(dev);
    CPUState *cpu_obj;
    CPUTACHYUMState *env;

    for (uint32_t irql = 0; irql < TACHYUM_TIC_IRQL_NR; irql++) {
        tic->irql_list[irql] = TIC_INVALID_IRQ_ID;
    }

    for (uint32_t bits_id = 0; bits_id < TACHYUM_TIC_IRQL_CELLS_NR; bits_id++) {
        tic->irql_bits[bits_id] = 0;
    }

    qemu_mutex_init(&tic->lock);

    tic->cpus_cam = g_new0(TachyumCAM, tic->cpu_nr);
    assert(tic->cpus_cam);

    tic->cpus = g_new0(CPUState*, tic->cpu_nr);
    assert(tic->cpus);

    /* Invalidate all outg index */
    for (int cpu_id = 0; cpu_id < tic->cpu_nr; cpu_id++) {
        cpu_obj = qemu_get_cpu(cpu_id + tic->cpu_ofs);
        assert(cpu_obj);
        env = cpu_env(cpu_obj);
        assert(env);
        env->dev_tic = dev;
        tic->cpus[cpu_id] = cpu_obj;
        tic_cam(cpu_id).priv.outg_idx = TIC_INVALID_OUTG_IDX;
    }

    tic->outg = g_new0(TachyumOutgQControl, TACHYUM_TIC_OUTG_NR);
    assert(tic->outg);

    tic->irqm = g_new0(TachyumIRQ, tic->irq_nr);
    assert(tic->irqm);

    /* IRQL map is initialized to '0' */
    tic->irql_map = g_new0(TachyumTICMap, TACHYUM_TIC_IRQL_NR);
    assert(tic->irql_map);

    tic->outg_counter = TACHYUM_TIC_OUTG_NR;

    memory_region_init_io(&tic->mmio, OBJECT(dev), &tachyum_tic_ops, tic, TYPE_TACHYUM_TIC, tic->mmio_size);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &tic->mmio);

    if (kvm_enabled()) {
        qdev_init_gpio_in(dev, tachyum_tic_kvm_irq_request, tic->irq_nr);
    } else {
        qdev_init_gpio_in(dev, tachyum_tic_irq_request, tic->irq_nr);
    }

    msi_nonbroken = true;
}

static const Property tachyum_tic_properties[] = {
    DEFINE_PROP_UINT64("mmio-base", TachyumTICState, mmio_base, 0),
    DEFINE_PROP_UINT64("mmio-size", TachyumTICState, mmio_size, 0),
    DEFINE_PROP_UINT64("irq-base", TachyumTICState, irq_base, TACHYUM_TIC_IRQ_BASE),
    DEFINE_PROP_UINT64("irq-nr", TachyumTICState, irq_nr, TACHYUM_TIC_IRQ_MAX_NR),
    DEFINE_PROP_UINT64("cpu-base", TachyumTICState, cpu_base, TACHYUM_TIC_CPU_BASE),
    DEFINE_PROP_UINT64("cpu-nr", TachyumTICState, cpu_nr, TACHYUM_TIC_CPU_MAX_NR),
    DEFINE_PROP_UINT64("cpu-ofs", TachyumTICState, cpu_ofs, 0),
    DEFINE_PROP_UINT64("tic-id", TachyumTICState, tic_id, 0),
};

static void tachyum_tic_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    device_class_set_props(dc, tachyum_tic_properties);
    dc->realize = tachyum_tic_realize;
}

static const TypeInfo tachyum_tic_info = {
    .name          = TYPE_TACHYUM_TIC,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumTICState),
    .class_init    = tachyum_tic_class_init,
};

static void tachyum_tic_register_types(void)
{
    type_register_static(&tachyum_tic_info);
}

type_init(tachyum_tic_register_types)

DeviceState *tachyum_tic_create(uint8_t tic_id, hwaddr mmio_base,
    uint32_t mmio_size, uint32_t cpu_nr, uint32_t cpu_ofs, uint32_t irq_nr)
{
    DeviceState *dev = qdev_new(TYPE_TACHYUM_TIC);

    assert(cpu_nr != 0);
    assert(mmio_size >= TACHYUM_TIC_MMIO_SIZE);

    /* Limit max CPUs */
    if (cpu_nr > TACHYUM_TIC_CPU_MAX_NR) {
        error_setg(&error_fatal, "TIC: Requested number of CPUs (%" PRIu16 ") exceeds limit %" PRIu16 "\n",
            cpu_nr, TACHYUM_TIC_CPU_MAX_NR);
    }

    qdev_prop_set_uint64(dev, "tic-id", tic_id);
    qdev_prop_set_uint64(dev, "cpu-nr", cpu_nr);
    qdev_prop_set_uint64(dev, "cpu-ofs", cpu_ofs);
    qdev_prop_set_uint64(dev, "cpu-base", TACHYUM_TIC_CPU_BASE);

    /* Limit max IRQ number */
    if (irq_nr > TACHYUM_TIC_IRQ_MAX_NR) {
        error_setg(&error_fatal, "TIC: Requested number of IRQs (%" PRIu16 ") exceeds limit %" PRIu16 "\n",
            irq_nr, TACHYUM_TIC_IRQ_MAX_NR);
    }

    qdev_prop_set_uint64(dev, "irq-nr", irq_nr);
    qdev_prop_set_uint64(dev, "irq-base", TACHYUM_TIC_IRQ_BASE);

    /* Generic MMIO address */
    qdev_prop_set_uint64(dev, "mmio-base", mmio_base);
    qdev_prop_set_uint64(dev, "mmio-size", mmio_size);

    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, mmio_base);

    return dev;
}
