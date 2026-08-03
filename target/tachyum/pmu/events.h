/*
 * Copyright (C) 2021 Tachyum, Inc
 */

/* List of Tachyum PMU events
 * Should be automatically generated
 * high 8 bits: module (xPMEC.MS), low 8 bits: event (xPMEC.ES)
 */

EVENT_SOURCE(null_event, = 0x0000)
/* core module events */
EVENT_SOURCE(ref_time, = 0x0101)
EVENT_SOURCE(cpu_ticks,)
EVENT_SOURCE(retired_instructions,)
/* cache_l2 module events */
EVENT_SOURCE(l2_cache_reference, = 0x0201)
EVENT_SOURCE(l2_cache_miss,)
EVENT_SOURCE(l2_cache_loads,)
EVENT_SOURCE(l2_cache_load_misses,)
EVENT_SOURCE(l2_cache_stores,)
EVENT_SOURCE(l2_cache_store_misses,)
EVENT_SOURCE(l2_cache_prefetches,)
/* back end module events */
EVENT_SOURCE(branch_instructions, = 0x0301)
EVENT_SOURCE(branch_misses,)
EVENT_SOURCE(bus_cycles,)
EVENT_SOURCE(stalled_cycles_backend,)
/* front end module events */
EVENT_SOURCE(stalled_cycles_frontend, = 0x0401)
EVENT_SOURCE(dcache_loads,)
EVENT_SOURCE(dcache_load_misses,)
EVENT_SOURCE(dcache_stores,)
EVENT_SOURCE(dcache_store_misses,)
EVENT_SOURCE(dcache_prefetches,)
/* instruction cache module events */
EVENT_SOURCE(icache_loads, = 0x0501)
EVENT_SOURCE(icache_load_misses,)
EVENT_SOURCE(icache_prefetches,)
/* data tlb module events */
EVENT_SOURCE(dtlb_loads, = 0x0601)
EVENT_SOURCE(dtlb_load_misses,)
EVENT_SOURCE(dtlb_stores,)
EVENT_SOURCE(dtlb_store_misses,)
/* instruction tlb module events */
EVENT_SOURCE(itlb_loads, = 0x0701)
EVENT_SOURCE(itlb_load_misses,)
/* bpu module events */
EVENT_SOURCE(bpu_loads, = 0x0801)
EVENT_SOURCE(bpu_load_misses,)

/* special debuggnig events */
EVENT_SOURCE(special_module, = 0xdd00)
EVENT_SOURCE(special_event_1,)
EVENT_SOURCE(special_event_2,)
EVENT_SOURCE(special_event_3,)
EVENT_SOURCE(special_event_4,)
EVENT_SOURCE(special_event_5,)
EVENT_SOURCE(special_event_6,)
EVENT_SOURCE(special_event_7,)
