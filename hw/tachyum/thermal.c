#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/log.h"
#include "qemu/error-report.h"
#include "qemu/main-loop.h"

#include "hw/qdev-properties.h"
#include "target/tachyum/cpu.h"
#include "hw/sysbus.h"
#include "hw/tachy/tachy_thermal.h"

static void tachyum_thermal_progress(TachyumThermalState *thermal)
{
    // increment temperature on every read/write
    thermal->regs[TACHYUM_THERMAL_TEMPERATURE_REG] += thermal->direction;
    // bounce limits
    if (thermal->regs[TACHYUM_THERMAL_TEMPERATURE_REG] >= 120)
        thermal->direction = -3;
    if (thermal->regs[TACHYUM_THERMAL_TEMPERATURE_REG] < 30)
        thermal->direction = +7;
}

static uint64_t tachyum_thermal_read(void *opaque, hwaddr addr, unsigned size)
{
    TachyumThermalState *thermal = ((TachyumThermalState *)opaque);
    uint64_t index = addr >> 2;
    assert(size == 4);

    tachyum_thermal_progress(thermal);
    return (index < TACHYUM_THERMAL_REGS_NR) ? thermal->regs[index] : 0;
}

static void tachyum_thermal_write(void *opaque, hwaddr addr, uint64_t value, unsigned size)
{
    TachyumThermalState *thermal = ((TachyumThermalState *)opaque);
    uint64_t index = addr >> 2;
    assert(size == 4);

    tachyum_thermal_progress(thermal);
    if (index == TACHYUM_THERMAL_THRESHOLD_REG)
        thermal->regs[index] = value;
}

static const MemoryRegionOps tachyum_thermal_ops = {
    .read = tachyum_thermal_read,
    .write = tachyum_thermal_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void tachyum_thermal_realize(DeviceState *dev, Error **errp)
{
    TachyumThermalState *thermal = TACHYUM_THERMAL(dev);

#if 0
    for (int cpu_id = 0; cpu_id < thermal->cpu_nr; cpu_id++) {
        cpu_obj = qemu_get_cpu(cpu_id);
        assert(cpu_obj);
        env = cpu_env(cpu_obj);
        assert(env);
    }
#endif

    // default temperature
    thermal->regs[TACHYUM_THERMAL_TEMPERATURE_REG] = 35;
    thermal->direction = +7;

    memory_region_init_io(&thermal->mmio, OBJECT(dev), &tachyum_thermal_ops, thermal, TYPE_TACHYUM_THERMAL, thermal->mmio_size);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &thermal->mmio);
}

static const Property tachyum_thermal_properties[] = {
    DEFINE_PROP_UINT64("mmio-base", TachyumThermalState, mmio_base, 0),
    DEFINE_PROP_UINT64("mmio-size", TachyumThermalState, mmio_size, 0),
    DEFINE_PROP_UINT64("periph-id", TachyumThermalState, periph_id, 0),
    DEFINE_PROP_UINT64("cpu-nr", TachyumThermalState, cpu_nr, 256),
};

static void tachyum_thermal_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    device_class_set_props(dc, tachyum_thermal_properties);
    dc->realize     = tachyum_thermal_realize;
}

static const TypeInfo tachyum_thermal_info = {
    .name          = TYPE_TACHYUM_THERMAL,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumThermalState),
    .class_init    = tachyum_thermal_class_init,
};

static void tachyum_thermal_register_type(void)
{
    type_register_static(&tachyum_thermal_info);
}
type_init(tachyum_thermal_register_type)

DeviceState *tachyum_thermal_create(hwaddr mmio_base, uint32_t mmio_size, uint32_t cpu_nr)
{
    DeviceState *dev = qdev_new(TYPE_TACHYUM_THERMAL);

    /* Generic MMIO address */
    qdev_prop_set_uint64(dev, "mmio-base", mmio_base);
    qdev_prop_set_uint64(dev, "mmio-size", mmio_size);
    qdev_prop_set_uint64(dev, "periph-id", 0);
    qdev_prop_set_uint64(dev, "cpu-nr", cpu_nr);

    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, mmio_base);

    return dev;
}
