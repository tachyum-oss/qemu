#ifndef HW_TACHYUM_NUMA_H
#define HW_TACHYUM_NUMA_H

#include "hw/sysbus.h"
#include "system/numa.h"

static inline bool numa_enabled(MachineState *ms)
{
    return (ms->numa_state && ms->numa_state->num_nodes) ? true : false;
}

static inline int tachyum_numa_socket_count(MachineState *ms)
{
    return numa_enabled(ms) ? ms->numa_state->num_nodes : 1;
}

const CPUArchIdList *tachyum_numa_possible_cpu_arch_ids(MachineState *ms);

CpuInstanceProperties tachyum_numa_cpu_index_to_instance_props(MachineState *ms, unsigned cpu_index);

int64_t tachyum_numa_get_default_cpu_node_id(const MachineState *ms, int idx);

#endif
