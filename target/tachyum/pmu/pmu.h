#pragma once
#include "generator.h"
#include "counter.h"

struct pmu_t 
{
    struct event_generator_t event_generator;
    struct counter_t fixed[fixed_counters];
    struct counter_t configurable[configurable_counters];
    bool any_timer_enabled;

    /* qemu/unit test interface */
    bool (*active)(const struct pmu_t *self);
    void (*update)(struct pmu_t *self);
    bool (*int_request)(const struct pmu_t *self);
    void (*csr_write)(struct pmu_t *self, target_ulong reg, target_ulong value);
    target_ulong (*csr_read)(const struct pmu_t *self, target_ulong reg);

    /* private */
    void (*update_special_events)(struct pmu_t *self);
};

void pmu_t_constructor(struct pmu_t *self);
