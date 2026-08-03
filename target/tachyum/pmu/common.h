#pragma once
#include "qemu/osdep.h"
#include "exec/cpu-defs.h"
#include "target/tachyum/cpu_registers.h"
#include "target/tachyum/tachyum-spr.h"
#include "target/tachyum/trace.h"

/*
 * Trace events cannot be variadic, so the PMU's printf-style debug messages
 * are formatted here and handed to a single string-carrying event.  Enable
 * with -trace tachyum_pmu_dbg.
 */
#define pmu_dbg(fmt, ...) \
	do { \
		if (trace_event_get_state_backends(TRACE_TACHYUM_PMU_DBG)) { \
			g_autofree char *_msg = \
				g_strdup_printf(fmt, ## __VA_ARGS__); \
			trace_tachyum_pmu_dbg(_msg); \
		} \
	} while (0)

enum event_source
{
#define EVENT_SOURCE(name, value) name value,
#include "events.h"
#undef EVENT_SOURCE
};

enum 
{
    fixed_counters = 3,
    configurable_counters = 4,
    execution_levels = 4,
    configurable_register_len = 48,
    configurable_register_period = 1ull << configurable_register_len,
    configurable_register_max_value = configurable_register_period-1
};
