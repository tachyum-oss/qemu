#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/log.h"
#include "qemu/error-report.h"
#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"
#include "hw/qdev-properties.h"
#include "hw/tachy/tachy_ipi.h"
#include "migration/vmstate.h"
#include "qemu/main-loop.h"

static bool tachyum_ipi_get_highest_pending_args(TachyumIPIState *ipi, uint64_t cpu_id, tachyum_irql_t *irql, int8_t *type)
{
    uint8_t found_irql = *irql, tmp_irql;
    int8_t found_type = -1;

    /* Find highest pending message */
    uint64_t cellid = tachyum_ipicpu_to_cellid(cpu_id);
    tachyum_ipicell cpumask = tachyum_ipicpu_to_cellmask(cpu_id);
    for (uint32_t tmp_type = 0; tmp_type < TIC_IPI_TYPE_NR; tmp_type++) {
        if (tachyum_ipi_is_enabled_and_pending(ipi, tmp_type, cellid) & cpumask) {
            tmp_irql = tachyum_ipi_kipicr_irql(ipi->kipicr[cpu_id], tmp_type);
            if (tachyum_has_higher_irqattr(
                create_irqattr(KERN_LVL, tmp_irql),
                create_irqattr(KERN_LVL, found_irql)
            )) {
                found_irql = tmp_irql;
                found_type = tmp_type;
            }
        }
    }

    if (found_type == -1)
        return false;

    *irql = found_irql;
    *type = found_type;
    return true;
}

/* receiver-cpu context fn. */
static bool tachyum_ipi_has_higher_pending(TachyumIPIState *ipi, uint64_t cpu_id, tachyum_irql_t irql)
{
    int8_t tmp_type;
    tachyum_irql_t tmp_irql = irql;
    return tachyum_ipi_get_highest_pending_args(ipi, cpu_id, &tmp_irql, &tmp_type);
}

/* sender-cpu context fn. */
static inline void tachyum_ipi_send_to_local_cpu(TachyumIPIState *ipi, uint64_t cpu_id, uint64_t type)
{
    /* Set pending message flag for receiver CPU */
    tachyum_ipicpu_set_atomic(&ipi->pending_ipi[IPI_TYPE_IDX(type)], cpu_id);
    /* Receiver Cpu has probably enabled interrupts so try to deliver the request.
     * This is only an optimisation for to execute 'cpu_handle_interrupt'.
     *  */
    if (tachyum_ipicpu_is_set(&ipi->cpu_ie, cpu_id)) {
        tachyum_ipi_raise_irq_on_cpu(ipi, ipi->cpus[cpu_id]);
    }
}

/*
 * Resolve a target (numa, core) pair to the IPI device owning that CPU and to
 * the CPU's index within that device. Both fields are taken verbatim from a
 * guest register, so neither can be trusted: a core id wider than cpu_nr would
 * run off ipi->cpus[] and off the cpu bitmap cells, and an out-of-range numa
 * id has no device at all. Out-of-range targets do not exist, so the IPI is
 * dropped.
 *
 * The machine lays sockets out contiguously -- socket S owns the global CPU
 * indices [S * cpu_nr, S * cpu_nr + cpu_nr) -- which tachyum_ipi_realize()
 * verifies, so a remote target's global index is directly computable.
 */
static TachyumIPIState *tachyum_ipi_resolve_target(TachyumIPIState *ipi,
                                                   uint64_t numa,
                                                   uint64_t core,
                                                   uint64_t *local_id)
{
    CPUState *cpu_obj;

    if (numa >= ipi->numa_nr || core >= ipi->cpu_nr) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "tachy.ipi: IPI to nonexistent target numa %" PRIu64
                      " core %" PRIu64 " (machine has %" PRIu64 " x %" PRIu64
                      "), dropped\n",
                      numa, core, ipi->numa_nr, ipi->cpu_nr);
        return NULL;
    }

    if (numa == ipi->ipi_id) {
        *local_id = core;
        return ipi;
    }

    cpu_obj = qemu_get_cpu(numa * ipi->cpu_nr + core);
    assert(cpu_obj);
    *local_id = env_to_ipi_cpuid(cpu_env(cpu_obj));
    return env_to_ipi(cpu_env(cpu_obj));
}

/* sender-cpu context fn. */
void tachyum_ipi_send_to_cpu(CPUTACHYUMState *env, uint64_t ra, uint64_t rb)
{
    TachyumIPIState *ipi = env_to_ipi(env);
    uint64_t cpu_id = FIELD_EX64(ra, IPI_RA, CORE);
    uint64_t numa = FIELD_EX64(ra, IPI_RA, NUMA);
    uint64_t type = FIELD_EX64(rb, IPI_RB, TYPE);
    TachyumIPIState *dst_ipi;

    dst_ipi = tachyum_ipi_resolve_target(ipi, numa, cpu_id, &cpu_id);
    if (dst_ipi) {
        tachyum_ipi_send_to_local_cpu(dst_ipi, cpu_id, type);
    }
}

/* receiver-cpu context fn. */
void tachyum_ipi_update_prio_thld(CPUTACHYUMState *env, uint8_t irql, TachyumGID gid)
{
    TachyumIPIState *ipi = env_to_ipi(env);
    uint64_t cpu_id = env_to_ipi_cpuid(env);

    if (gid)
        return;

    ipi->irqlm[cpu_id] = irql;

    /* If interrupts enabled, check */
    if (tachyum_ipicpu_is_set(&ipi->cpu_ie, cpu_id)) {
        if (tachyum_ipi_has_higher_pending(ipi, cpu_id, ipi->irqlm[cpu_id])) {
            tachyum_ipi_raise_irq_on_cpu(ipi, ipi->cpus[cpu_id]);
        }
    }
}

/* receiver-cpu context fn. */
void tachyum_ipi_update_cpu_ie(CPUTACHYUMState *env, bool ie, TachyumCPL at_cpl)
{
    TachyumIPIState *ipi = env_to_ipi(env);
    uint64_t cpu_id = env_to_ipi_cpuid(env);

    if (ie) {
        tachyum_ipicpu_set_atomic(&ipi->cpu_ie, cpu_id);
        if (tachyum_ipi_has_higher_pending(ipi, cpu_id, ipi->irqlm[cpu_id])) {
            tachyum_ipi_raise_irq_on_cpu(ipi, ipi->cpus[cpu_id]);
        }
    } else {
        tachyum_ipicpu_clr_atomic(&ipi->cpu_ie, cpu_id);
        tachyum_ipi_reset_irq_on_cpu(ipi, ipi->cpus[cpu_id]);
    }
}

/* receiver-cpu context fn. */
void tachyum_ipi_update_kipicr(CPUTACHYUMState *env, uint64_t val)
{
    uint64_t cpu_id = env_to_ipi_cpuid(env);
    TachyumIPIState *ipi = env_to_ipi(env);

    ipi->kipicr[cpu_id] = val;

    for (uint32_t type = 0; type < TIC_IPI_TYPE_NR; type++) {
        if (tachyum_ipi_kipicr_en(val, type))
            tachyum_ipicpu_set_atomic(&ipi->type_en[type], cpu_id);
        else
            tachyum_ipicpu_clr_atomic(&ipi->type_en[type], cpu_id);
    }

    /* Re-evaluate pending */
    if (tachyum_ipi_has_higher_pending(ipi, cpu_id, ipi->irqlm[cpu_id])) {
        tachyum_ipi_raise_irq_on_cpu(ipi, ipi->cpus[cpu_id]);
    }

}

/* receiver-cpu context fn. */
bool tachyum_ipi_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, uint64_t *isr, TachyumCPL cpu_cpl)
{
    static uint64_t ipi_isr[] = {
        ASSEMBLE_xISR_RWX(V_IPI0, I_IPI0, 0),
        ASSEMBLE_xISR_RWX(V_IPI1, I_IPI1, 0),
        ASSEMBLE_xISR_RWX(V_IPI2, I_IPI2, 0),
        ASSEMBLE_xISR_RWX(V_IPI3, I_IPI3, 0),
    };

    uint64_t cpu_id = env_to_ipi_cpuid(env);
    TachyumIPIState *ipi = env_to_ipi(env);

    tachyum_irql_t irql = PRIO_IDLE;
    int8_t type = 0;

    if (cpu_cpl == SYSM_LVL)
        return false;

    if (!tachyum_ipi_get_highest_pending_args(ipi, cpu_id, &irql, &type))
        return false;

    *irqattr = create_irqattr(cpu_cpl, irql);

    *isr = ipi_isr[IPI_TYPE_IDX(type)];
    ipi->offered[cpu_id] = IPI_TYPE_IDX(type);

    return true;
}

static const Property tachyum_ipi_properties[] = {
    DEFINE_PROP_UINT64("cpu-nr", TachyumIPIState, cpu_nr, 32),
    DEFINE_PROP_UINT64("cpu-ofs", TachyumIPIState, cpu_ofs, 0),
    DEFINE_PROP_UINT64("ipi-id", TachyumIPIState, ipi_id, 0),
    DEFINE_PROP_UINT64("numa-nr", TachyumIPIState, numa_nr, 1),
};

static void tachyum_ipi_realize(DeviceState *dev, Error **errp)
{
    TachyumIPIState *ipi = TACHYUM_IPI(dev);
    CPUState *cpu_obj;
    CPUTACHYUMState *env;

    if (ipi->cpu_nr > TACHYUM_IPI_CPU_MAX_NR) {
        error_setg(errp, "IPI: number of CPUs (%" PRIu64 ") exceeds limit %d",
                   ipi->cpu_nr, TACHYUM_IPI_CPU_MAX_NR);
        return;
    }
    if (ipi->ipi_id >= ipi->numa_nr) {
        error_setg(errp, "IPI: id %" PRIu64 " outside numa node count %" PRIu64,
                   ipi->ipi_id, ipi->numa_nr);
        return;
    }
    /* tachyum_ipi_resolve_target() maps a remote target on this layout. */
    if (ipi->cpu_ofs != ipi->ipi_id * ipi->cpu_nr) {
        error_setg(errp, "IPI: id %" PRIu64 " expects cpu offset %" PRIu64
                   ", got %" PRIu64, ipi->ipi_id, ipi->ipi_id * ipi->cpu_nr,
                   ipi->cpu_ofs);
        return;
    }

    ipi->cpus = g_new0(CPUState*, ipi->cpu_nr);

    for (uint32_t cpu_id = 0; cpu_id < ipi->cpu_nr; cpu_id++) {
        cpu_obj = qemu_get_cpu(cpu_id + ipi->cpu_ofs);
        assert(cpu_obj);
        env = cpu_env(cpu_obj);
        assert(env);
        env->dev_ipi = dev;
        ipi->cpus[cpu_id] = cpu_obj;
    }
}

static const VMStateDescription vmstate_tachyum_ipimap = {
    .name = "tachy.ipi/cpumap",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(cells, tachyum_ipimap, TACHYUM_IPI_CPUCELL_NR),
        VMSTATE_END_OF_LIST()
    },
};

static const VMStateDescription vmstate_tachyum_ipi = {
    .name = "tachy.ipi",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_STRUCT_ARRAY(pending_ipi, TachyumIPIState, TIC_IPI_TYPE_NR, 1,
                             vmstate_tachyum_ipimap, tachyum_ipimap),
        VMSTATE_STRUCT(cpu_ie, TachyumIPIState, 1, vmstate_tachyum_ipimap,
                       tachyum_ipimap),
        VMSTATE_STRUCT_ARRAY(type_en, TachyumIPIState, TIC_IPI_TYPE_NR, 1,
                             vmstate_tachyum_ipimap, tachyum_ipimap),
        VMSTATE_UINT64_ARRAY(kipicr, TachyumIPIState, TACHYUM_IPI_CPU_MAX_NR),
        VMSTATE_UINT8_ARRAY(offered, TachyumIPIState, TACHYUM_IPI_CPU_MAX_NR),
        VMSTATE_UINT8_ARRAY(irqlm, TachyumIPIState, TACHYUM_IPI_CPU_MAX_NR),
        VMSTATE_END_OF_LIST()
    },
};

static void tachyum_ipi_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    device_class_set_props(dc, tachyum_ipi_properties);
    dc->realize = tachyum_ipi_realize;
    dc->vmsd = &vmstate_tachyum_ipi;
}

static const TypeInfo tachyum_ipi_info = {
    .name          = TYPE_TACHYUM_IPI,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumIPIState),
    .class_init    = tachyum_ipi_class_init,
};

static void tachyum_ipi_register_types(void)
{
    type_register_static(&tachyum_ipi_info);
}

type_init(tachyum_ipi_register_types)

DeviceState *tachyum_ipi_create(uint8_t ipi_id, uint32_t numa_nr,
                               uint32_t cpu_nr, uint32_t cpu_ofs)
{
    DeviceState *dev = qdev_new(TYPE_TACHYUM_IPI);

    qdev_prop_set_uint64(dev, "ipi-id", ipi_id);
    qdev_prop_set_uint64(dev, "numa-nr", numa_nr);
    qdev_prop_set_uint64(dev, "cpu-nr", cpu_nr);
    qdev_prop_set_uint64(dev, "cpu-ofs", cpu_ofs);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);

    return dev;
}
