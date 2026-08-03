#ifndef HW_TACHYUM_THERMAL_H
#define HW_TACHYUM_THERMAL_H

#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"

#define TYPE_TACHYUM_THERMAL "tachy.temp"
#define TACHYUM_THERMAL(obj) OBJECT_CHECK(TachyumThermalState, (obj), TYPE_TACHYUM_THERMAL)

#define TACHYUM_THERMAL_TEMPERATURE_REG (0)
#define TACHYUM_THERMAL_THRESHOLD_REG   (1)
#define TACHYUM_THERMAL_REGS_NR         (2)

typedef struct TachyumThermalState {
    SysBusDevice    parent_obj;
    MemoryRegion    mmio;
    uint64_t        mmio_base;
    uint64_t        mmio_size;
    uint64_t        periph_id;
    QEMUTimer       *reset_timer;
    QEMUTimer       *nmi_timer;
    uint64_t        start_ns;
    uint64_t        reg_counter;
    uint64_t        reg_nmithresh;
    uint64_t        cpu_nr;
    int64_t         direction;
    uint32_t        regs[TACHYUM_THERMAL_REGS_NR];
} TachyumThermalState;

DeviceState *tachyum_thermal_create(hwaddr mmio_base, uint32_t mmio_size, uint32_t cpu_nr);

#endif
