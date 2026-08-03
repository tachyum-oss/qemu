#include <time.h>
#include "common.h"
#include "pmu_emulator.h"
#include "pmu.h"

struct pmu_t* tachyum_pmu_emulator_instances = NULL;

static void tachyum_pmu_emulator_init(int cpu_nr)
{
    int i;
    tachyum_pmu_emulator_instances = g_malloc0(sizeof(struct pmu_t) * cpu_nr);

    for (i = 0; i < cpu_nr; i++)
        pmu_t_constructor(&tachyum_pmu_emulator_instances[i]);
}

static void tachyum_pmu_emulator_deinit(void)
{
    g_free(tachyum_pmu_emulator_instances);
}

static bool tachyum_pmu_emulator_active(int cpu)
{
    struct pmu_t* pmu = &tachyum_pmu_emulator_instances[cpu];
    return pmu->active(pmu);
}

static void tachyum_pmu_emulator_update(int cpu)
{
    struct pmu_t* pmu = &tachyum_pmu_emulator_instances[cpu];
    pmu->update(pmu);
}

static bool tachyum_pmu_emulator_int_request(int cpu)
{
    struct pmu_t* pmu = &tachyum_pmu_emulator_instances[cpu];
    return pmu->int_request(pmu);
}

static void tachyum_pmu_emulator_csr_write(int cpu, target_ulong reg, target_ulong value)
{
    struct pmu_t* pmu = &tachyum_pmu_emulator_instances[cpu];
    pmu->csr_write(pmu, reg, value);
}

static target_ulong tachyum_pmu_emulator_csr_read(int cpu, target_ulong reg)
{
    struct pmu_t* pmu = &tachyum_pmu_emulator_instances[cpu];
    return pmu->csr_read(pmu, reg);
}

struct tachyum_pmu_emulator_t tachyum_pmu_emulator = {
    .init = tachyum_pmu_emulator_init,
    .deinit = tachyum_pmu_emulator_deinit,
    .active = tachyum_pmu_emulator_active,
    .update = tachyum_pmu_emulator_update,
    .int_request = tachyum_pmu_emulator_int_request,
    .csr_write = tachyum_pmu_emulator_csr_write,
    .csr_read = tachyum_pmu_emulator_csr_read
};
