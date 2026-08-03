#ifndef HW_TACHYUM_MCC_H
#define HW_TACHYUM_MCC_H

#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"

#define TYPE_TACHYUM_MCC "tachy.mcc"
#define TACHYUM_MCC(obj) OBJECT_CHECK(TachyumMCCState, (obj), TYPE_TACHYUM_MCC)
#define TACHYUM_MCC_SIZE (0x10000000)
#define MCC_SPACESZ TACHYUM_MCC_SIZE

typedef struct TachyumMCCState {
    SysBusDevice    parent_obj;
    MemoryRegion    mmio;
    uint64_t        mmio_base;
    uint64_t        mmio_size;
    uint64_t        periph_id;
    uint64_t        start_ns;
    uint64_t        reg_counter;
    uint64_t        reg_nmithresh;
    uint64_t        cpu_nr;
    uint64_t        *data;
} TachyumMCCState;

DeviceState *tachyum_mcc_create(hwaddr mmio_base, uint32_t mmio_size, uint32_t cpu_nr);

bool tachyum_mcc_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, TachyumCPL cpu_cpl);
void tachyum_mcc_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpu_cpl);

static inline TachyumMCCState *env_to_mcc(CPUTACHYUMState *env)
{
    return env->dev_mcc;
}

#endif
