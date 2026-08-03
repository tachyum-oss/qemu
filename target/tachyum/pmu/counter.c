#include "counter.h"
#include "../tachyum-spr.h"

static void counter_t_reset(struct counter_t *self)
{
    self->value = 0;
}

static void counter_t_update(struct counter_t *self, const struct event_bundle_t* bundle)
{
    /* discard bundle when counting not enabled */
    if (!self->enabled)
        return;

    /* matching event? */
    if (bundle->module != self->source_module || bundle->event != self->source_event)
        return;

    /* countable? */
    if (bundle->value == 0)
        return;

    /* check execution level */
    if (!(bundle->execution_level & self->execution_level))
        return;

    /* only single bit values for now */
    assert(bundle->value == 1); 
    int64_t increment = self->edge == 0 ? bundle->ticks : bundle->edges;

    /* apply threshold comparison and inversion */
    if (self->comparator)
    {
        bool should_count = bundle->value > self->threshold;
        if (self->invert)
            should_count = !should_count;

        if (!should_count)
            increment = 0;

        /* comparator has single bit output */
    } else
    {
        /* multi bit value (just 1 for single bit signals) */
        increment *= bundle->value;
    }

    if (increment > 0 && self->int_enabled && self->int_type == 1)
    {
        self->int_request = true;
    }

    self->value += increment;

    if (self->value > configurable_register_max_value)
    {
        self->value &= configurable_register_max_value;
        self->overflow = true;
        if (self->int_enabled && self->int_type == 0)
            self->int_request = true;
    } 
}

static void counter_t_write_counter(struct counter_t *self, uint64_t new_value)
{
    assert(new_value <= configurable_register_max_value);
    self->value = new_value;
}

static uint64_t counter_t_read_counter(const struct counter_t *self)
{
    /* needs to be configured prior reading */
    assert(self->source_event != 0 || self->source_module != 0);
    assert(self->value <= configurable_register_max_value);
    return self->value;
}

static void counter_t_csr_write(struct counter_t *self, uint64_t reg, uint64_t value)
{
    /* caller is responsible for routing csr writes to the right counter */
    assert(reg >= CSR_KPMEC0 && reg <= CSR_KPMEC3);
    
    int new_source_event = FIELD_EX64(value, xPMEC, ES);
    int new_source_module = FIELD_EX64(value, xPMEC, MS);

    if (self->enabled)
    {
        /* modification of source is not allowed when counter is running */
        assert(self->source_event == new_source_event);
        assert(self->source_module == new_source_module);
    }

    self->source_event = new_source_event;
    self->source_module = new_source_module;    
    self->threshold = FIELD_EX64(value, xPMEC, ET);
    self->comparator = FIELD_EX64(value, xPMEC, CMP);
    self->int_type = FIELD_EX64(value, xPMEC, INTT);
    self->int_enabled = FIELD_EX64(value, xPMEC, INTE);
    self->invert = FIELD_EX64(value, xPMEC, INV);
    self->edge = FIELD_EX64(value, xPMEC, EDG);
    self->execution_level = FIELD_EX64(value, xPMEC, LVL);
}

static uint64_t counter_t_csr_read(const struct counter_t *self, uint64_t reg)
{
    /* caller is responsible for routing csr reads to the right counter */
    assert(reg >= CSR_KPMEC0 && reg <= CSR_KPMEC3);

    uint64_t value = 0;
    value = FIELD_DP64(value, xPMEC, ES, (unsigned)self->source_event);
    value = FIELD_DP64(value, xPMEC, MS, (unsigned)self->source_module);
    value = FIELD_DP64(value, xPMEC, ET, (unsigned)self->threshold);
    value = FIELD_DP64(value, xPMEC, CMP, self->comparator);
    value = FIELD_DP64(value, xPMEC, INTT, (unsigned)self->int_type);
    value = FIELD_DP64(value, xPMEC, INTE, (unsigned)self->int_enabled);
    value = FIELD_DP64(value, xPMEC, INV, self->invert);
    value = FIELD_DP64(value, xPMEC, EDG, (unsigned)self->edge);
    value = FIELD_DP64(value, xPMEC, LVL, (unsigned)self->execution_level);
    return value;
}

static const char* counter_t_get_event_name(const struct counter_t *self)
{
    switch ((self->source_module << 8) | self->source_event)
    {
#define EVENT_SOURCE(id, val) \
    case id: return #id;
#include "events.h"
#undef EVENT_SOURCE
    default:
        /*
         * Only ever called to format a debug message, so an event source we
         * do not have a name for must not be fatal.
         */
        return "unknown";
    }
}

void counter_t_constructor(struct counter_t *self, enum event_source e/* = null_event*/)
{
    self->value = 0;
    self->execution_level = 0;
    self->edge = 0;
    self->invert = false; 
    self->int_enabled = false;
    self->int_type = 0;
    self->comparator = false;
    self->threshold = 0; 
    self->source_module = e >> 8;
    self->source_event = e & 0xff;
    self->enabled = 0;
    self->overflow = 0;
    self->int_request = 0;

    self->reset = counter_t_reset;
    self->update = counter_t_update;
    self->write_counter = counter_t_write_counter;
    self->read_counter = counter_t_read_counter;
    self->csr_write = counter_t_csr_write;
    self->csr_read = counter_t_csr_read;
    self->get_event_name = counter_t_get_event_name;
}
