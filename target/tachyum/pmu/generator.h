#pragma once
#include "common.h"

/*
 * To emulate performance counters on QEMU side we need interface to tell which 
 * and how much the counter should increment with respect to configuration of the
 * counter. In hardware we have various sources of single bit and multi bit 
 * signals, normally we would just need a function returning the event value 
 * (true, false or numeric value for multi bit signals) and for each cpu cycle
 * the counter would be incremented by one when some condition is met. 
 * Since we are running in simulated environment and this approach would be too
 * difficult and expensive to achieve, we provide simple structure telling the 
 * PMU how much a counter should be incremented.
 * Emulator will provide "cached" list of event bundles which will be periodically 
 * checked by the PMU update handler
 *
 * Examples:
 *   - branch miss: {module=BE, event=BRANCH_MISSES, value=1, ticks=100, 
 *     edges=100}
 *   - superscalar execution: {module=MESH, event=IRETIRED, value=4, ticks=100, 
 *     edges=100}
 *   - frontend stalls: {moduke=GE, event=STALLED_CYC_FRONTEND, value=1, 
 *     ticks=1000, edges=1}
 */

struct event_bundle_t 
{
    /* signal origin */
    int module;
    int event;
    /* in which layer was it observed */
    int execution_level; 
    /* 1 for single bit events */
    int value;
    /* for events which take longer time the ticks will be always greater or
     * equal to edges. For single shot events, ticks will be equal to edges
     */
    int64_t ticks;
    int64_t edges;
};

void event_bundle_t_constructor(struct event_bundle_t *self);
void event_bundle_t_constructor_event(struct event_bundle_t *self, enum event_source src, uint64_t number);

struct event_generator_t
{
    int64_t last_ticks;
    int64_t last_microseconds;
    int64_t passed_ticks;
    int64_t passed_microseconds;
    uint64_t collect_microseconds;
    bool collect_active;
    uint64_t collect_last;
    int phase;
    enum event_source special_event;

    /* special mode triggering */
    void (*reset_activated_events)(struct event_generator_t *self);
    void (*activate_event)(struct event_generator_t *self, enum event_source event);
    void (*enable_pmu)(struct event_generator_t *self, bool enable);

    void (*update)(struct event_generator_t *self);
    /* returns true when the list is not empty and more bundles can be retrieved */
    bool (*get_event_value)(struct event_generator_t *self, struct event_bundle_t *bundle);
};

void event_generator_t_constructor(struct event_generator_t *self);
