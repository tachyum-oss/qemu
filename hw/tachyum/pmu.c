/*
 * Copyright (c) 2019 Tachyum, Inc
 * based on the RISCV CLINT device
 * and the PXA2 Timer code
 *
 * This code is licensed under the GPL.
 */

#include "qemu/osdep.h"
#include "hw/hw.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "system/system.h"
#include "hw/irq.h"
#include "hw/sysbus.h"
#include "hw/qdev-properties.h"
#include "hw/core/cpu.h"
#include "hw/tachy/tachy_pmu.h"
#include "target/tachyum/cpu.h"
#include "target/tachyum/cpu_bits.h"
#include "trace.h"

uint64_t tachyum_pmu_update_timer(TachyumPmuState *pmu)
{
    uint64_t new_time;

    if (!pmu || !pmu->timer)
        return 0;

    new_time = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + TACHYUM_PMU_UPDATE_INTERVAL;
    timer_mod(pmu->timer, new_time);

    if (!pmu->timer_running)
        trace_tachyum_pmu_timer_start();

    pmu->timer_running = true;
    return 0;
}

void tachyum_pmu_eoi(CPUTACHYUMState *env)
{
    TachyumPmuState* pmu = env_to_pmu(env);
    uint64_t cpu_id = env_to_cpuid(env);

    qatomic_set(&pmu->state[cpu_id].pending, false);
}

/* timer context fn. */
static inline void tachyum_pmu_cb(void *opaque)
{
    TachyumPmuState *pmu = (TachyumPmuState*)opaque;
    int cpu_id;

    for (cpu_id = 0; cpu_id < pmu->cpu_nr; cpu_id++) {
         if (!pmu->state[cpu_id].active)
            continue;
        
        tachyum_pmu_emulator.update(cpu_id);
        if (!tachyum_pmu_emulator.int_request(cpu_id))
            continue;

        qatomic_set(&pmu->state[cpu_id].pending, true);
        if (qatomic_read(&pmu->state[cpu_id].cpu_ie) && 
            tachyum_pmu_has_pending(pmu, cpu_id)) {
                tachyum_pmu_raise_irq_on_cpu(pmu->state[cpu_id].cpu);
        }
    }
    
    if (pmu->active_units > 0 || --pmu->timer_countdown > 0) {
        tachyum_pmu_update_timer(pmu);
        return;
    }

    trace_tachyum_pmu_timer_stop();
    pmu->timer_running = false;
}

void tachyum_pmu_cpu_acked(CPUTACHYUMState *env, bool accepted)
{
    if (accepted) {
        CPUState *cs = (CPUState*)env_archcpu(env);
        tachyum_pmu_reset_irq_on_cpu(cs);
    }
}

void tachyum_pmu_realize(DeviceState *dev, Error **errp)
{
    TachyumPmuState *pmu = TACHYUM_PMU(dev);
    CPUState *cpu_obj;
    CPUTACHYUMState *env;

    assert(pmu->cpu_nr);
    tachyum_pmu_emulator.init(pmu->cpu_nr);
    pmu->state = g_new0(TachyumPmuCpuState, pmu->cpu_nr);
    pmu->timer_running = false;
    pmu->timer_countdown = 0;
    pmu->active_units = 0;

    for (int cpu_id = 0; cpu_id < pmu->cpu_nr; cpu_id++) {
        cpu_obj = qemu_get_cpu(cpu_id);
        assert(cpu_obj);
        env = cpu_env(cpu_obj);
        assert(env);
        env->dev_pmu = dev;
        pmu->state[cpu_id].cpu = cpu_obj;
        // all tables are initialized with zero values
    }

    pmu->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, &tachyum_pmu_cb, pmu);
}

static const Property tachyum_pmu_properties[] = {
    DEFINE_PROP_UINT64("cpu-nr", TachyumPmuState, cpu_nr, 0),
};

static void tachyum_pmu_class_init(ObjectClass *klass, const void *data)
{
    /* TODO: Enable if spec requires additonal attributes */
    DeviceClass *dc = DEVICE_CLASS(klass);
    dc->realize = tachyum_pmu_realize;
    device_class_set_props(dc, tachyum_pmu_properties);
}

static const TypeInfo tachyum_pmu_info = {
    .name          = TYPE_TACHYUM_PMU,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumPmuState),
    .class_init    = tachyum_pmu_class_init,
};

static void tachyum_pmu_register_types(void)
{
    type_register_static(&tachyum_pmu_info);
}

type_init(tachyum_pmu_register_types)

DeviceState *tachyum_pmu_create(uint32_t cpu_nr)
{
    /* Create a single device that handles multiple cores, based on 'env' */
    DeviceState *dev = qdev_new(TYPE_TACHYUM_PMU);

    qdev_prop_set_uint64(dev, "cpu-nr", cpu_nr);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);

    return dev;
}
