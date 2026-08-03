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
#include "hw/tachy/tachy_timer.h"
#include "hw/tachy/tachy_pmu.h"
#include "hw/core/cpu.h"
#include "target/tachyum/cpu.h"
#include "target/tachyum/cpu_bits.h"
#include "qemu/log.h"

/* timer context fn. */
static inline void tachyum_timer_generic_cb(CPUTACHYUMState *env, TachyumTimerCPLI timer_cpli)
{
    TachyumTimerState *timer = env_to_timer(env);
    uint64_t cpu_id = env_to_cpuid(env);

    tachyum_tmrcpu_set_atomic(&timer->pending[timer_cpli], cpu_id);
    tachyum_timer_sync_interrupt(env, cpu_id, timer_cpli);
}

/* timer context fn. */
static inline void tachyum_kernel_timer_cb(void *opaque)
{
    TACHYUMCPU *cpu = (TACHYUMCPU*)opaque;
    tachyum_timer_generic_cb(&cpu->env, TIMER_KERN_CPLI);
}

/* timer context fn. */
static inline void tachyum_hypervisor_timer_cb(void *opaque)
{
    TACHYUMCPU *cpu = (TACHYUMCPU*)opaque;
    tachyum_timer_generic_cb(&cpu->env, TIMER_HYPV_CPLI);
}

/* timer context fn. */
static inline void tachyum_system_management_timer_cb(void *opaque)
{
    TACHYUMCPU *cpu = (TACHYUMCPU*)opaque;
    tachyum_timer_generic_cb(&cpu->env, TIMER_SYSM_CPLI);
}

/* cpu context fn. */
static inline void tachyum_timer_cpu_cb(void *opaque, TachyumTimerCPLI timer_cpli)
{
    TACHYUMCPU *cpu = (TACHYUMCPU*)opaque;
    TachyumTimerState *timer = env_to_timer(&cpu->env);
    uint64_t cpu_id = env_to_cpuid(&cpu->env);

    tachyum_tmrcpu_set_atomic(&timer->pending[timer_cpli], cpu_id);
    tachyum_timer_sync_interrupt(&cpu->env, cpu_id, timer_cpli);
}

/* cpu context fn. */
uint64_t tachyum_timer_update_timer(void *opaque, uint64_t value, TachyumCPL cpu_cpl)
{
    TACHYUMCPU *cpu = (TACHYUMCPU*)opaque;
    TachyumTimerState *timer = env_to_timer(&cpu->env);
    uint64_t cpu_id = env_to_cpuid(&cpu->env);
    uint64_t current_time, new_time;
    TachyumTimerCPLI timer_cpl = tachyum_timer_cpl(cpu_cpl);

    current_time = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    new_time = muldiv64(value, NANOSECONDS_PER_SECOND, TACHYUM_TIMER_FREQ);

    if (current_time < new_time) {
        tachyum_tmrcpu_clr_atomic(&timer->pending[timer_cpl], cpu_id);
        timer_mod(timer->timers[cpu_id][timer_cpl], new_time);
    } else {
        /* Call callback directly if already expired, re-arm is costly */
        tachyum_timer_cpu_cb(opaque, timer_cpl);
    }

    return 0;
}

static void tachyum_timer_realize(DeviceState *dev, Error **errp)
{
    TachyumTimerState *timer = TACHYUM_TIMER(dev);
    CPUState *cpu_obj;
    CPUTACHYUMState *env;

    assert(timer->cpu_nr);
    timer->timec = g_new0(TimerTIMEC, timer->cpu_nr);
    timer->timers = g_new0(TimerQTimer, timer->cpu_nr);
    timer->cpus = g_new0(CPUState*, timer->cpu_nr);
    for (int cpu_id = 0; cpu_id < timer->cpu_nr; cpu_id++) {
        cpu_obj = qemu_get_cpu(cpu_id);
        assert(cpu_obj);
        env = cpu_env(cpu_obj);
        assert(env);
        env->dev_timer = dev;
        timer->cpus[cpu_id] = cpu_obj;
        timer->timers[cpu_id][TIMER_SYSM_CPLI] = timer_new_ns(QEMU_CLOCK_VIRTUAL, &tachyum_system_management_timer_cb, cpu_obj);
        timer->timers[cpu_id][TIMER_HYPV_CPLI] = timer_new_ns(QEMU_CLOCK_VIRTUAL, &tachyum_hypervisor_timer_cb, cpu_obj);
        timer->timers[cpu_id][TIMER_KERN_CPLI] = timer_new_ns(QEMU_CLOCK_VIRTUAL, &tachyum_kernel_timer_cb, cpu_obj);
    }
}

static const Property tachyum_timer_properties[] = {
    DEFINE_PROP_UINT32("freq", TachyumTimerState, freq, TACHYUM_TIMER_FREQ),
    DEFINE_PROP_UINT64("cpu-nr", TachyumTimerState, cpu_nr, 0),
};

static void tachyum_timer_class_init(ObjectClass *klass, const void *data)
{
    /* TODO: Enable if spec requires additonal attributes */
    DeviceClass *dc = DEVICE_CLASS(klass);
    dc->realize = tachyum_timer_realize;
    device_class_set_props(dc, tachyum_timer_properties);
}

static const TypeInfo tachyum_timer_info = {
    .name          = TYPE_TACHYUM_TIMER,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumTimerState),
    .class_init    = tachyum_timer_class_init,
};

static void tachyum_timer_register_types(void)
{
    type_register_static(&tachyum_timer_info);
}

type_init(tachyum_timer_register_types)

DeviceState *tachyum_timer_create(uint32_t cpu_nr)
{
    /* Create a single device that handles multiple cores, based on 'env' */
    DeviceState *dev = qdev_new(TYPE_TACHYUM_TIMER);

    qdev_prop_set_uint64(dev, "cpu-nr", cpu_nr);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);

    return dev;
}
