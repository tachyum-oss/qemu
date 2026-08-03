#include "common.h"
#include "pmu.h"

static bool pmu_t_active(const struct pmu_t *self)
{
    return self->any_timer_enabled;
}

static void pmu_t_update(struct pmu_t *self)
{
    struct event_bundle_t bundle;

    self->event_generator.update(&self->event_generator);
         
    while (self->event_generator.get_event_value(&self->event_generator, &bundle))
    {
        for (int i=0; i<configurable_counters; i++)
            self->configurable[i].update(&self->configurable[i], &bundle);

        for (int i=0; i<fixed_counters; i++)
            self->fixed[i].update(&self->fixed[i], &bundle);
    }
}

static bool pmu_t_int_request(const struct pmu_t *self)
{
    for (int i=0; i<fixed_counters; i++)
        if (self->fixed[i].int_request)
            return true;

    for (int i=0; i<configurable_counters; i++)
        if (self->configurable[i].int_request)
            return true;

  return false;
}

static void pmu_t_csr_write(struct pmu_t *self, target_ulong reg, target_ulong value)
{
    switch (reg)
    {
    case CSR_KPMF_REF_CLOCK:
        pmu_dbg("write counter CSR_KPMF_REF_CLOCK (ref_clock) <- %ld", value);
        self->fixed[0].write_counter(&self->fixed[0], value);
        break;
    case CSR_KPMF_CPU_CYCLES:
        pmu_dbg("write counter CSR_KPMF_CPU_CYCLES (cpu_cycles) <- %ld", value);
        self->fixed[1].write_counter(&self->fixed[1], value);
        break;
    case CSR_KPMF_INSTRUCTIONS:
        pmu_dbg("write counter CSR_KPMF_INSTRUCTIONS (instructons) <- %ld", value);
        self->fixed[2].write_counter(&self->fixed[2], value);
        break;
    case CSR_KPMED0:
        pmu_dbg("write counter CSR_KPMED0 <- 0x%lx", value);
        self->configurable[0].write_counter(&self->configurable[0], value);
        break;
    case CSR_KPMED1:
        pmu_dbg("write counter CSR_KPMED1 <- 0x%lx", value);
        self->configurable[1].write_counter(&self->configurable[1], value);
        break;
    case CSR_KPMED2:
        pmu_dbg("write counter CSR_KPMED2 <- 0x%lx", value);
        self->configurable[2].write_counter(&self->configurable[2], value);
        break;
    case CSR_KPMED3:
        pmu_dbg("write counter CSR_KPMED3 <- 0x%lx", value);
        self->configurable[3].write_counter(&self->configurable[3], value);
        break;
    case CSR_KPMEC0:
        pmu_dbg("write counter CSR_KPMEC0 <- 0x%lx", value);
        self->configurable[0].csr_write(&self->configurable[0], reg, value);
        pmu_dbg("configurable-0 event: %s", self->configurable[0].get_event_name(&self->configurable[0]));
        break;
    case CSR_KPMEC1:
        pmu_dbg("write counter CSR_KPMEC1 <- 0x%lx", value);
        self->configurable[1].csr_write(&self->configurable[1], reg, value);
        pmu_dbg("configurable-1 event: %s", self->configurable[1].get_event_name(&self->configurable[1]));
        break;
    case CSR_KPMEC2:
        pmu_dbg("write CSR_KPMEC2 <- 0x%lx", value);
        self->configurable[2].csr_write(&self->configurable[2], reg, value);
        pmu_dbg("configurable-2 event: %s", self->configurable[2].get_event_name(&self->configurable[2]));
        break;
    case CSR_KPMEC3:
        pmu_dbg("write CSR_KPMEC3 <- 0x%lx", value);
        self->configurable[3].csr_write(&self->configurable[3], reg, value);
        pmu_dbg("configurable-3 event: %s", self->configurable[3].get_event_name(&self->configurable[3]));
        break;
    case CSR_KPMGS: 
        pmu_dbg("write CSR_KPMGS <- 0x%lx", value);

        /* WR1C - write one to clear */
        if (FIELD_EX64(value, KPMGS, FOVF0) )
            self->fixed[0].int_request = 0;
        if (FIELD_EX64(value, KPMGS, FOVF1) )
            self->fixed[1].int_request = 0;
        if (FIELD_EX64(value, KPMGS, FOVF2) )
            self->fixed[2].int_request = 0;
        if (FIELD_EX64(value, KPMGS, EOVF0) )
            self->configurable[0].int_request = 0;
        if (FIELD_EX64(value, KPMGS, EOVF1) )
            self->configurable[1].int_request = 0;
        if (FIELD_EX64(value, KPMGS, EOVF2) )
            self->configurable[2].int_request = 0;
        if (FIELD_EX64(value, KPMGS, EOVF3) )
            self->configurable[3].int_request = 0;
        break;
/*
 *  case CSR_KPMGSS:
 *      // KPMGSS – is to facilitate testing, to easily simulate overflow 
 *      // interrupts without waiting for the performance counters to reach 
 *      // their overflow levels. If you don’t need this register in SW you can
 *      // just ignore it, it is probably still useful for HW verification.
 *      pmu_dbg("unsupported write CSR_KPMGSS <- 0x%lx", value);
 *      assert(0);
 *      break;
 */
    case CSR_KPMGC:
        pmu_dbg("write CSR_KPMGC <- 0x%lx", value);
        /* reset bits, enable bits */
        if (FIELD_EX64(value, KPMGC, FRST0))
            self->fixed[0].reset(&self->fixed[0]);
        if (FIELD_EX64(value, KPMGC, FRST1))
            self->fixed[1].reset(&self->fixed[1]);
        if (FIELD_EX64(value, KPMGC, FRST2))
            self->fixed[2].reset(&self->fixed[2]);
        if (FIELD_EX64(value, KPMGC, ERST0))
            self->configurable[0].reset(&self->configurable[0]);
        if (FIELD_EX64(value, KPMGC, ERST1))
            self->configurable[1].reset(&self->configurable[1]);
        if (FIELD_EX64(value, KPMGC, ERST2))
            self->configurable[2].reset(&self->configurable[2]);
        if (FIELD_EX64(value, KPMGC, ERST3))
            self->configurable[3].reset(&self->configurable[3]);

        /* we are going to switch the counter, lets update them when any
         * was running since last call of update() method
         */
        self->update(self);

        self->fixed[0].enabled = FIELD_EX64(value, KPMGC, FCEN0);
        self->fixed[1].enabled = FIELD_EX64(value, KPMGC, FCEN1);
        self->fixed[2].enabled = FIELD_EX64(value, KPMGC, FCEN2);
        self->configurable[0].enabled = FIELD_EX64(value, KPMGC, ECEN0);
        self->configurable[1].enabled = FIELD_EX64(value, KPMGC, ECEN1);
        self->configurable[2].enabled = FIELD_EX64(value, KPMGC, ECEN2);
        self->configurable[3].enabled = FIELD_EX64(value, KPMGC, ECEN3);

        /* update active state if any of the counters are enabled */
        self->any_timer_enabled = self->fixed[0].enabled | self->fixed[1].enabled | self->fixed[2].enabled |
            self->configurable[0].enabled | self->configurable[1].enabled |
            self->configurable[2].enabled | self->configurable[3].enabled;

        self->update_special_events(self);

        pmu_dbg("write CSR_KPMGC <- 0x%lx, enabled:%d%d%d %d%d%d%d", value,
            self->fixed[0].enabled, self->fixed[1].enabled, self->fixed[2].enabled,
            self->configurable[0].enabled, self->configurable[1].enabled,
            self->configurable[2].enabled, self->configurable[3].enabled);
        break;
    case CSR_KPMFC:
        self->fixed[0].int_enabled = FIELD_EX64(value, KPMFC, INTE0);
        self->fixed[0].execution_level = FIELD_EX64(value, KPMFC, LVL0);
        self->fixed[1].int_enabled = FIELD_EX64(value, KPMFC, INTE1);
        self->fixed[1].execution_level = FIELD_EX64(value, KPMFC, LVL1);
        self->fixed[2].int_enabled = FIELD_EX64(value, KPMFC, INTE2);
        self->fixed[2].execution_level = FIELD_EX64(value, KPMFC, LVL2);

        pmu_dbg("write CSR_KPMFC <- 0x%lx int ena:%d%d%d", value, 
            self->fixed[0].int_enabled, self->fixed[1].int_enabled, self->fixed[2].int_enabled);
        break;
    default:
        pmu_dbg("unsupported write to spr_names[%ld] <- 0x%lx", reg, value);
        assert(0);
        break;
    }
}

static uint64_t pmu_t_csr_read(const struct pmu_t *self, target_ulong reg)
{
    target_ulong value = 0;
    switch (reg)
    {
    case CSR_KPMF_REF_CLOCK:
        pmu_dbg("read f-counter CSR_KPMF_REF_CLOCK (ena %d, int %d, %s, %ld)", self->fixed[0].enabled, 
            self->fixed[0].int_enabled, self->fixed[0].get_event_name(&self->fixed[0]), 
            self->fixed[0].read_counter(&self->fixed[0]));        
        return self->fixed[0].read_counter(&self->fixed[0]);
    case CSR_KPMF_CPU_CYCLES:
        pmu_dbg("read f-counter CSR_KPMF_CPU_CYCLES (ena %d, int %d, %s, %ld)", self->fixed[1].enabled,
            self->fixed[1].int_enabled, self->fixed[1].get_event_name(&self->fixed[1]), 
            self->fixed[1].read_counter(&self->fixed[1]));
        return self->fixed[1].read_counter(&self->fixed[1]);
    case CSR_KPMF_INSTRUCTIONS:
        pmu_dbg("read f-counter CSR_KPMF_INSTRUCTIONS (ena %d, int %d, %s, %ld)", self->fixed[2].enabled,
            self->fixed[2].int_enabled, self->fixed[2].get_event_name(&self->fixed[2]),
            self->fixed[2].read_counter(&self->fixed[2]));
        return self->fixed[2].read_counter(&self->fixed[2]);
    case CSR_KPMED0:
        pmu_dbg("read c-counter CSR_KPMED0 (%d, %s, %ld)", self->configurable[0].enabled,
            self->configurable[0].get_event_name(&self->configurable[0]),
            self->configurable[0].read_counter(&self->configurable[0]));
        return self->configurable[0].read_counter(&self->configurable[0]);
    case CSR_KPMED1:
        pmu_dbg("read c-counter CSR_KPMED1 (%d, %s, %ld)", self->configurable[1].enabled,
        self->configurable[1].get_event_name(&self->configurable[1]),
        self->configurable[1].read_counter(&self->configurable[1]));
        return self->configurable[1].read_counter(&self->configurable[1]);
    case CSR_KPMED2:
        pmu_dbg("read c-counter CSR_KPMED2 (%d, %s, %ld)", self->configurable[2].enabled,
            self->configurable[2].get_event_name(&self->configurable[2]),
            self->configurable[2].read_counter(&self->configurable[2]));
        return self->configurable[2].read_counter(&self->configurable[2]);
    case CSR_KPMED3:
        pmu_dbg("read c-counter CSR_KPMED3 (%d, %s, %ld)", self->configurable[3].enabled,
            self->configurable[3].get_event_name(&self->configurable[3]),
            self->configurable[3].read_counter(&self->configurable[3]));
        return self->configurable[3].read_counter(&self->configurable[3]);
    case CSR_KPMEC0:
        pmu_dbg("read CSR_KPMEC0");
        return self->configurable[0].csr_read(&self->configurable[0], reg);
    case CSR_KPMEC1:
        pmu_dbg("read CSR_KPMEC1");
        return self->configurable[1].csr_read(&self->configurable[1], reg);
    case CSR_KPMEC2:
        pmu_dbg("read CSR_KPMEC2");
        return self->configurable[2].csr_read(&self->configurable[2], reg);
    case CSR_KPMEC3:
        pmu_dbg("write CSR_KPMEC3");
        return self->configurable[3].csr_read(&self->configurable[3], reg);
    case CSR_KPMGS: 
        value = 0;
        value = FIELD_DP64(value, KPMGS, FOVF0, (unsigned)self->fixed[0].int_request);
        value = FIELD_DP64(value, KPMGS, FOVF1, (unsigned)self->fixed[1].int_request);
        value = FIELD_DP64(value, KPMGS, FOVF2, (unsigned)self->fixed[2].int_request);
        value = FIELD_DP64(value, KPMGS, EOVF0, (unsigned)self->configurable[0].int_request);
        value = FIELD_DP64(value, KPMGS, EOVF1, (unsigned)self->configurable[1].int_request);
        value = FIELD_DP64(value, KPMGS, EOVF2, (unsigned)self->configurable[2].int_request);
        value = FIELD_DP64(value, KPMGS, EOVF3, (unsigned)self->configurable[3].int_request);
        return value;
    case CSR_KPMGC:
        pmu_dbg("read CSR_KPMGC");
        value = 0;
        value = FIELD_DP64(value, KPMGC, FCEN0, (unsigned)self->fixed[0].enabled);
        value = FIELD_DP64(value, KPMGC, FCEN1, (unsigned)self->fixed[1].enabled);
        value = FIELD_DP64(value, KPMGC, FCEN2, (unsigned)self->fixed[2].enabled);
        value = FIELD_DP64(value, KPMGC, ECEN0, (unsigned)self->configurable[0].enabled);
        value = FIELD_DP64(value, KPMGC, ECEN1, (unsigned)self->configurable[1].enabled);
        value = FIELD_DP64(value, KPMGC, ECEN2, (unsigned)self->configurable[2].enabled);
        value = FIELD_DP64(value, KPMGC, ECEN3, (unsigned)self->configurable[3].enabled);
        return value;
    case CSR_KPMFC:
        pmu_dbg("read CSR_KPMFC");
        value = 0;
        value = FIELD_DP64(value, KPMFC, INTE0, (unsigned)self->fixed[0].int_enabled);
        value = FIELD_DP64(value, KPMFC, LVL0, (unsigned)self->fixed[0].execution_level);
        value = FIELD_DP64(value, KPMFC, INTE1, (unsigned)self->fixed[1].int_enabled);
        value = FIELD_DP64(value, KPMFC, LVL1, (unsigned)self->fixed[1].execution_level);
        value = FIELD_DP64(value, KPMFC, INTE2, (unsigned)self->fixed[2].int_enabled);
        value = FIELD_DP64(value, KPMFC, LVL2, (unsigned)self->fixed[2].execution_level);
        return value;
    default:
        pmu_dbg("unsupported read from spr_names[%ld]", reg);
        assert(0);
        return 0;
    }
}

static void pmu_t_update_special_events(struct pmu_t *self)
{
    self->event_generator.reset_activated_events(&self->event_generator);

    for (int i=0; i<configurable_counters; i++)
        if (self->configurable[i].enabled)
            self->event_generator.activate_event(&self->event_generator, 
                (enum event_source)((self->configurable[i].source_module << 8) | 
                self->configurable[i].source_event));

    for (int i=0; i<fixed_counters; i++)
        if (self->fixed[i].enabled)
            self->event_generator.activate_event(&self->event_generator,
                (enum event_source)((self->fixed[i].source_module << 8) | 
                self->fixed[i].source_event));
}

void pmu_t_constructor(struct pmu_t* self)
{
    event_generator_t_constructor(&self->event_generator);

    for (int i=0; i<configurable_counters; i++)
        counter_t_constructor(&self->configurable[i], null_event);

    counter_t_constructor(&self->fixed[0], ref_time);
    counter_t_constructor(&self->fixed[1], cpu_ticks);
    counter_t_constructor(&self->fixed[2], retired_instructions);
    self->any_timer_enabled = false;

    self->active = pmu_t_active;
    self->update = pmu_t_update;
    self->int_request = pmu_t_int_request;
    self->csr_write = pmu_t_csr_write;
    self->csr_read = pmu_t_csr_read;
    self->update_special_events = pmu_t_update_special_events;
    event_generator_t_constructor(&self->event_generator);
}
