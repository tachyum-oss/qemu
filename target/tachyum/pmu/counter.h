#pragma once
#include "common.h"
#include "generator.h"

struct counter_t 
{
    /* KPMEDx - 48 bit counter data register */
    uint64_t value;
    /* KPMECx.LVL 4 bits */
    int execution_level;
    /* KPMECx.EDG 1 bit, 0 = when on, 1 = only transition */
    int edge;
    /* KPMECx.INV 1 bit, 1 = invert after comparison */
    bool invert; 
    /* KPMECx.INTE 1 bit, 1 = interrupt enabled */
    bool int_enabled;
    /* KPMECx.INTT 1 bit, 0 = irq on overflow, 1 = on event */
    int int_type;
    /* KPMECx.CMP 1 bit, 1 = comparator & inverter enabled */
    bool comparator;
    /* KPMECx.ET 8 bits, event comparator threshold */
    int threshold; 
    /* KPMECx.MS 8 bits, module selection */
    int source_module;
    /* KPMECx.ES 8 bits, event selection */
    int source_event;   
    /* KPMGC.ECENx - counter enabled */
    bool enabled;
    /* KPMGS.EOVFx - overflow */
    bool overflow;
    /* private */
    int int_request;

    /* KPMGC.ERSTx - reset */
    void (*reset)(struct counter_t *self);

    void (*update)(struct counter_t *self, const struct event_bundle_t* bundle);
    void (*write_counter)(struct counter_t *self, uint64_t new_value);
    uint64_t (*read_counter)(const struct counter_t *self);
    void (*csr_write)(struct counter_t *self, uint64_t reg, uint64_t value);
    uint64_t (*csr_read)(const struct counter_t *self, uint64_t reg);
    const char* (*get_event_name)(const struct counter_t *self);
};

void counter_t_constructor(struct counter_t *self, enum event_source e);
