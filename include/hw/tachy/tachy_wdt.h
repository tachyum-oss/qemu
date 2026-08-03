#ifndef HW_TACHYUM_WDT_H
#define HW_TACHYUM_WDT_H

#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"

#define TYPE_TACHYUM_WDT "tachy.wdt"
#define TACHYUM_WDT(obj) OBJECT_CHECK(TachyumWDTState, (obj), TYPE_TACHYUM_WDT)

typedef struct TachyumWDTState {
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
} TachyumWDTState;

DeviceState *tachyum_wdt_create(hwaddr mmio_base, uint32_t mmio_size, uint32_t cpu_nr);

void tachyum_wdt_write_kwdt(void *opaque, uint64_t value);
uint64_t tachyum_wdt_read_kwdt(void *opaque);
void tachyum_wdt_write_kwdtc(void *opaque, uint64_t value);
uint64_t tachyum_wdt_read_kwdtc(void *opaque);
bool tachyum_wdt_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, TachyumCPL cpu_cpl);
void tachyum_wdt_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpu_cpl);

static inline TachyumWDTState *env_to_wdt(CPUTACHYUMState *env)
{
    return env->dev_wdt;
}

#endif
