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
#include "hw/tachy/tachy_mcc.h"

static uint64_t tachyum_mcc_read(void *opaque, hwaddr addr, unsigned size)
{
    TachyumMCCState *mcc = ((TachyumMCCState *)opaque);
    uint64_t index = (addr & (TACHYUM_MCC_SIZE - 1)) >> 3;
    assert(size == 8);
    return mcc->data[index];
}

static void tachyum_mcc_write(void *opaque, hwaddr addr, uint64_t value, unsigned size)
{
    TachyumMCCState *mcc = ((TachyumMCCState *)opaque);
    uint64_t index = (addr & (TACHYUM_MCC_SIZE - 1)) >> 3;
    assert(size == 8);
    mcc->data[index] = value;
}

static const MemoryRegionOps tachyum_mcc_ops = {
    .read = tachyum_mcc_read,
    .write = tachyum_mcc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 8,
        .max_access_size = 8,
    },
    .impl = {
        .min_access_size = 8,
        .max_access_size = 8,
    },
};

static void tachyum_mcc_realize(DeviceState *dev, Error **errp)
{
    TachyumMCCState *mcc = TACHYUM_MCC(dev);
    CPUTACHYUMState *env;
    CPUState *cpu_obj;

    for (int cpu_id = 0; cpu_id < mcc->cpu_nr; cpu_id++) {
        cpu_obj = qemu_get_cpu(cpu_id);
        assert(cpu_obj);
        env = cpu_env(cpu_obj);
        assert(env);
        env->dev_mcc = dev;
    }

    mcc->data = g_malloc0(TACHYUM_MCC_SIZE);

    memory_region_init_io(&mcc->mmio, OBJECT(dev), &tachyum_mcc_ops, mcc, TYPE_TACHYUM_MCC, mcc->mmio_size);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &mcc->mmio);
}

static const Property tachyum_mcc_properties[] = {
    DEFINE_PROP_UINT64("mmio-base", TachyumMCCState, mmio_base, 0),
    DEFINE_PROP_UINT64("mmio-size", TachyumMCCState, mmio_size, 0),
    DEFINE_PROP_UINT64("periph-id", TachyumMCCState, periph_id, 0),
    DEFINE_PROP_UINT64("cpu-nr", TachyumMCCState, cpu_nr, 256),
};

static void tachyum_mcc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    device_class_set_props(dc, tachyum_mcc_properties);
    dc->realize     = tachyum_mcc_realize; //TODO: reset, wvmsd
    set_bit(DEVICE_CATEGORY_WATCHDOG, dc->categories);//FIXME
}

static const TypeInfo tachyum_mcc_info = {
    .name          = TYPE_TACHYUM_MCC,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumMCCState),
    .class_init    = tachyum_mcc_class_init,
};

static void tachyum_mcc_register_type(void)
{
    type_register_static(&tachyum_mcc_info);
}
type_init(tachyum_mcc_register_type)

DeviceState *tachyum_mcc_create(hwaddr mmio_base, uint32_t mmio_size, uint32_t cpu_nr)
{
    DeviceState *dev = qdev_new(TYPE_TACHYUM_MCC);

    /* Generic MMIO address */
    qdev_prop_set_uint64(dev, "mmio-base", mmio_base);
    qdev_prop_set_uint64(dev, "mmio-size", mmio_size);
    qdev_prop_set_uint64(dev, "periph-id", 0);
    qdev_prop_set_uint64(dev, "cpu-nr", cpu_nr);

    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, mmio_base);

    return dev;
}
