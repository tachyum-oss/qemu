
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/log.h"
#include "qemu/error-report.h"
#include "qemu/main-loop.h"

#include "system/reset.h"
#include "system/watchdog.h"

#include "hw/qdev-properties.h"
#include "target/tachyum/cpu.h"
#include "hw/sysbus.h"
#include "hw/tachy/tachy_wdt.h"

#define TACHYUM_REARM_TICKS       (750000000)
#define TACHYUM_WDT_CLK           (50000000)
#define NS_PER_WD_TICK          (NANOSECONDS_PER_SECOND / TACHYUM_WDT_CLK)

#define TACHYUM_WDT_REG_COUNTER   (0)
#define TACHYUM_WDT_REG_CONTROL   (8)
#define TACHYUM_WDT_REG_RELOAD    (4)

FIELD(TACHYUM_WDT_REG_CONTROL, EN, 0, 1)

volatile uint64_t deadline_nsx;

void qmp_watchdog_set_action(WatchdogAction action, Error **errp);

static inline void tachyum_wdt_raise_irq_on_cpu(TachyumWDTState *wdt, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_interrupt(cpu, CPU_INTERRUPT_WDT_NMI);

    if (!is_locked) bql_unlock();
}

static inline void tachyum_wdt_reset_irq_on_cpu(TachyumWDTState *wdt, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_reset_interrupt(cpu, CPU_INTERRUPT_WDT_NMI);

    if (!is_locked) bql_unlock();
}

static inline void tachyum_wdt_reset_cb(void *opaque)
{
    TachyumWDTState *wdt = opaque;
    (void)wdt;

    /* Disable watchdog in next reset */
    // wdt->reg_control &= ~R_TACHYUM_WDT_REG_CONTROL_EN_MASK;
    watchdog_perform_action();
}

static inline void tachyum_wdt_nmi_cb(void *opaque)
{
    // Error *errp = NULL;
    TachyumWDTState *wdt = opaque;

    tachyum_wdt_raise_irq_on_cpu(wdt, qemu_get_cpu(0));
}

static inline void tachyum_wdt_rearm(TachyumWDTState *wdt)
{
    uint64_t start_ns, reset_deadline_ns, nmi_deadline_ns;

    start_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    reset_deadline_ns = ((uint64_t)TACHYUM_REARM_TICKS * (NS_PER_WD_TICK)) + start_ns;

    if (wdt->reg_nmithresh) {
        nmi_deadline_ns = wdt->reg_nmithresh < TACHYUM_REARM_TICKS ? TACHYUM_REARM_TICKS - wdt->reg_nmithresh : TACHYUM_REARM_TICKS;
        nmi_deadline_ns = (nmi_deadline_ns * (NS_PER_WD_TICK)) + start_ns;
        timer_mod(wdt->nmi_timer, nmi_deadline_ns);
    }

    wdt->start_ns = start_ns;
    timer_mod(wdt->reset_timer, reset_deadline_ns);
}

#if 0
static void tachyum_wdt_write(void *opaque, hwaddr addr, uint64_t value, unsigned size)
{
    TachyumWDTState *wdt = opaque;

    if (size == 4) {
        if (addr == TACHYUM_WDT_REG_CONTROL) {
            wdt->reg_control = value;
            tachyum_wdt_rearm(wdt);
        } else if (addr == TACHYUM_WDT_REG_RELOAD) {
            wdt->reg_reload = value;
            tachyum_wdt_rearm(wdt);
        }
    }
}

static uint64_t tachyum_wdt_read(void *opaque, hwaddr addr, unsigned size)
{
    TachyumWDTState *wdt = opaque;
    uint64_t value = 0, deadline_ns;

    if (size == 4) {
        if (addr == TACHYUM_WDT_REG_COUNTER) {
            deadline_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            deadline_ns = deadline_ns - wdt->start_ns;
            value = (deadline_ns / NS_PER_WD_TICK);
            wdt->reg_counter = value > 0xFFFFFFFFU ? 0xFFFFFFFFU : value;
        } else if (addr == TACHYUM_WDT_REG_CONTROL) {
            value = wdt->reg_control;
        } else if (addr == TACHYUM_WDT_REG_RELOAD) {
            value = wdt->reg_reload;
        }
    }

    return value;
}
#endif

void tachyum_wdt_write_kwdt(void *opaque, uint64_t value)
{
    TachyumWDTState *wdt = opaque;
    wdt->reg_counter = TACHYUM_REARM_TICKS;
    tachyum_wdt_rearm(wdt);
}

uint64_t tachyum_wdt_read_kwdt(void *opaque)
{
    TachyumWDTState *wdt = opaque;
    uint64_t value = 0, deadline_ns;

    deadline_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    deadline_ns = deadline_ns - wdt->start_ns;
    value = (deadline_ns / NS_PER_WD_TICK);
    return value > 0xFFFFFFFFU ? 0xFFFFFFFFU : value;
}

void tachyum_wdt_write_kwdtc(void *opaque, uint64_t value)
{
    TachyumWDTState *wdt = opaque;
    wdt->reg_nmithresh = value & ((1UL << 48) - 1);
}

uint64_t tachyum_wdt_read_kwdtc(void *opaque)
{
    TachyumWDTState *wdt = opaque;

    return wdt->reg_nmithresh;
}

#if 0
static const MemoryRegionOps tachyum_wdt_ops = {
    .read = tachyum_wdt_read,
    .write = tachyum_wdt_write,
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
#endif

static void tachyum_wdt_realize(DeviceState *dev, Error **errp)
{
    TachyumWDTState *wdt = TACHYUM_WDT(dev);
    CPUTACHYUMState *env;
    CPUState *cpu_obj;

    wdt->reset_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, &tachyum_wdt_reset_cb, wdt);
    wdt->nmi_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, &tachyum_wdt_nmi_cb, wdt);

    for (int cpu_id = 0; cpu_id < wdt->cpu_nr; cpu_id++) {
        cpu_obj = qemu_get_cpu(cpu_id);
        assert(cpu_obj);
        env = cpu_env(cpu_obj);
        assert(env);
        env->dev_wdt = dev;
        // wdt->cpus[cpu_id] = cpu_obj;
    }

#if 0
    memory_region_init_io(&wdt->mmio, OBJECT(dev), &tachyum_wdt_ops, wdt, TYPE_TACHYUM_WDT, wdt->mmio_size);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &wdt->mmio);
#endif
}

static const Property tachyum_wdt_properties[] = {
    DEFINE_PROP_UINT64("mmio-base", TachyumWDTState, mmio_base, 0),
    DEFINE_PROP_UINT64("mmio-size", TachyumWDTState, mmio_size, 0),
    DEFINE_PROP_UINT64("periph-id", TachyumWDTState, periph_id, 0),
    DEFINE_PROP_UINT64("cpu-nr", TachyumWDTState, cpu_nr, 256),
};

static void tachyum_wdt_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    device_class_set_props(dc, tachyum_wdt_properties);
    dc->realize     = tachyum_wdt_realize; //TODO: reset, wvmsd
    set_bit(DEVICE_CATEGORY_WATCHDOG, dc->categories);
}

static const TypeInfo tachyum_wdt_info = {
    .name          = TYPE_TACHYUM_WDT,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumWDTState),
    .class_init    = tachyum_wdt_class_init,
};

bool tachyum_wdt_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, TachyumCPL cpu_cpl)
{
    *irqattr = create_irqattr(cpu_cpl, 1);
    return true;
}

void tachyum_wdt_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpu_cpl)
{
    TachyumWDTState *wdt = env_to_wdt(env);

    tachyum_wdt_reset_irq_on_cpu(wdt, qemu_get_cpu(0));
}

static void tachyum_wdt_register_type(void)
{
    type_register_static(&tachyum_wdt_info);
}
type_init(tachyum_wdt_register_type)

DeviceState *tachyum_wdt_create(hwaddr mmio_base, uint32_t mmio_size, uint32_t cpu_nr)
{
    DeviceState *dev = qdev_new(TYPE_TACHYUM_WDT);

    /* Generic MMIO address */
    qdev_prop_set_uint64(dev, "mmio-base", mmio_base);
    qdev_prop_set_uint64(dev, "mmio-size", mmio_size);
    qdev_prop_set_uint64(dev, "periph-id", 0);
    qdev_prop_set_uint64(dev, "cpu-nr", cpu_nr);

    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    // sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, mmio_base);

    return dev;
}
