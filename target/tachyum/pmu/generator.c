#include "common.h"
#include "generator.h"
#include "target/tachyum/tachyum-time.h"

/*
 * The event rates below are driven off the guest time base rather than the
 * host TSC or CLOCK_REALTIME, so they are independent of the host clock
 * frequency, do not jump when the VM is paused or when the host wall clock is
 * stepped, and are deterministic under -icount.  A "tick" is one guest
 * nanosecond, which is what this generator already saw under -icount.
 */
static int64_t tachyum_pmu_microseconds(void)
{
    return tachyum_time_ns() / 1000;
}

void event_bundle_t_constructor(struct event_bundle_t *self)
{
    self->module = 0;
    self->event = 0;
    self->execution_level = 0;
    self->value = 0;
    self->ticks = 0;
    self->edges = 0;
}

void event_bundle_t_constructor_event(struct event_bundle_t *self, enum event_source src, uint64_t number)
{
    event_bundle_t_constructor(self);

    self->module = src >> 8;
    self->event = src & 0xff;
    self->execution_level = 0b0001;
    self->value = 1;
    self->ticks = number;
    self->edges = 1;
}

static void event_generator_t_enable_pmu(struct event_generator_t *self, bool enable)
{
    self->collect_active = false;
    self->collect_microseconds = 0;
}

static void event_generator_t_reset_activated_events(struct event_generator_t *self)
{
    self->collect_active = false;
}

static void event_generator_t_activate_event(struct event_generator_t *self, enum event_source event)
{
    if (event == special_event_4)
    {
        uint64_t now = tachyum_pmu_microseconds();
        if (now - self->collect_last > 5000000)
        {
          /* reset counter after 5 seconds of inactivity 
           * be sure to wait 5 seconds after testing runs
           */
          self->collect_microseconds = 0;
        }
        self->collect_last = now;
        self->collect_active = true; 
    }
  
    if ((event & 0xff00) != special_module)
        return;

    self->special_event = event;
}

static void event_generator_t_update(struct event_generator_t *self)
{
    int64_t current_ticks = tachyum_time_ns();
    int64_t current_microseconds = tachyum_pmu_microseconds();

    if (self->last_ticks == 0)
    {
      self->last_ticks = current_ticks;
      self->last_microseconds = current_microseconds;
    }

    self->passed_ticks = current_ticks - self->last_ticks;
    self->passed_microseconds = current_microseconds - self->last_microseconds;
    self->last_ticks = current_ticks;
    self->last_microseconds = current_microseconds;

    self->collect_microseconds += self->passed_microseconds;

    self->phase = 0;
}

static bool event_generator_t_get_event_value(struct event_generator_t *self, struct event_bundle_t* bundle)
{
    if (self->passed_ticks == 0 && self->passed_microseconds == 0)
        return false;

    switch (self->phase++)
    {
    case 0:                                   
        event_bundle_t_constructor_event(bundle, cpu_ticks, self->passed_ticks/8);
        return true;
    case 1: 
        /* 4 instructions per cycle */
        event_bundle_t_constructor_event(bundle, retired_instructions, self->passed_ticks/2); 
        return true;
    case 2: 
        event_bundle_t_constructor_event(bundle, branch_instructions, self->passed_ticks/16);
        return true;
    case 3: 
        /* 1% */
        event_bundle_t_constructor_event(bundle, branch_misses, self->passed_ticks/16/100);
        return true;
    case 4: 
        /* microseconds since program started */
        event_bundle_t_constructor_event(bundle, bus_cycles, self->passed_microseconds);
        return true;
    case 5: 
        event_bundle_t_constructor_event(bundle, l2_cache_reference, 1000);
        return true;
    case 6: 
        /* toggle 1%/10% miss rate */
        event_bundle_t_constructor_event(bundle, l2_cache_miss,
            (self->special_event != special_event_1) ? 10 : 100);
        return true;
    case 7:
        if (self->special_event == special_event_1)
        {
            event_bundle_t_constructor_event(bundle, self->special_event, 10);
            return true;
        }
        if (self->special_event == special_event_2)
        {
            event_bundle_t_constructor_event(bundle, self->special_event, 10);
            return true;
        }
        if (self->special_event == special_event_3)
        {
            /* generate frequent overflows */
            event_bundle_t_constructor_event(bundle, cpu_ticks, configurable_register_period/4);
            return true;
        }
        if (self->special_event == special_event_4)
        {
            if (self->collect_active)
            {
                event_bundle_t_constructor_event(bundle, self->special_event, self->collect_microseconds);
                self->collect_microseconds = 0;
                return true;
            }
            return false;
        }
        return false;
    case 8:
        return false;
    default:
        assert(0);
    }
    return false;
}

void event_generator_t_constructor(struct event_generator_t *self)
{
    self->last_ticks = 0;
    self->last_microseconds = 0;
    self->passed_ticks = 0;
    self->passed_microseconds = 0;
    self->collect_microseconds = 0;
    self->collect_active = false;
    self->collect_last = 0;
    self->phase = 0;
    self->special_event = null_event;

    self->reset_activated_events = event_generator_t_reset_activated_events;
    self->activate_event = event_generator_t_activate_event;
    self->enable_pmu = event_generator_t_enable_pmu;
    self->update = event_generator_t_update;
    self->get_event_value = event_generator_t_get_event_value;
}
