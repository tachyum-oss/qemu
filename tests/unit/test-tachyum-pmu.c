/*
 * Unit tests for the Tachyum PMU model (target/tachyum/pmu/).
 *
 * pmu.c and counter.c are compiled straight into this binary and driven
 * directly, with the event generator replaced by a queue the test fills --
 * generator.c is deliberately not linked, so event_generator_t_constructor()
 * below is the one the PMU gets.  That is the whole point of the exercise:
 * counter arithmetic, CSR reset semantics and overflow interrupts are checked
 * against synthetic events rather than against whatever a running guest
 * happens to do.
 *
 * These tests began life under tests/tachy/pmu/ as a separate CMake+gtest
 * project that downloaded googletest at build time and was run by hand.
 * Nothing invoked it, so it went unnoticed when it stopped compiling; see
 * issue #391.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "target/tachyum/pmu/pmu.h"

/*
 * The PMU's debug path is compiled in but never enabled here.  Its trace state
 * normally comes from the per-target generated trace unit, which this binary
 * does not link -- the logging side proper comes from qemuutil as usual.
 */
uint16_t _TRACE_TACHYUM_PMU_DBG_DSTATE;

/* Events the fake generator will hand to the PMU, most recent first. */
static GArray *pending_events;

static bool test_get_event_value(struct event_generator_t *self,
                                 struct event_bundle_t *bundle)
{
    if (!pending_events || pending_events->len == 0) {
        return false;
    }
    *bundle = g_array_index(pending_events, struct event_bundle_t,
                            pending_events->len - 1);
    g_array_set_size(pending_events, pending_events->len - 1);
    return true;
}

static void test_reset_activated_events(struct event_generator_t *self) { }
static void test_activate_event(struct event_generator_t *self,
                                enum event_source src) { }
static void test_enable_pmu(struct event_generator_t *self, bool on) { }
static void test_update(struct event_generator_t *self) { }

/* Overrides generator.c, which this binary does not link. */
void event_generator_t_constructor(struct event_generator_t *self)
{
    self->get_event_value = test_get_event_value;
    self->reset_activated_events = test_reset_activated_events;
    self->activate_event = test_activate_event;
    self->enable_pmu = test_enable_pmu;
    self->update = test_update;
}

static void add_event(enum event_source src, uint64_t ticks)
{
    struct event_bundle_t b = {
        .module = src >> 8,
        .event = src & 0xff,
        .execution_level = 0xf,
        .value = 1,
        .ticks = ticks,
        .edges = 1,
    };

    g_array_append_val(pending_events, b);
}

static struct pmu_t *pmu_new(void)
{
    struct pmu_t *pmu = g_new0(struct pmu_t, 1);

    if (pending_events) {
        g_array_free(pending_events, TRUE);
    }
    pending_events = g_array_new(FALSE, FALSE, sizeof(struct event_bundle_t));
    pmu_t_constructor(pmu);
    return pmu;
}

static void pmu_free(struct pmu_t *pmu)
{
    g_array_free(pending_events, TRUE);
    pending_events = NULL;
    g_free(pmu);
}

#define WRITE(pmu, reg, val) ((pmu)->csr_write((pmu), (reg), (val)))
#define READ(pmu, reg)       ((pmu)->csr_read((pmu), (reg)))
/* Field deposit into an otherwise-zero register value. */
#define F(reg, attr, val)    (FIELD_DP64(0, reg, attr, (val)))

static void test_read_write_reset_fixed(void)
{
    struct pmu_t *pmu = pmu_new();

    WRITE(pmu, CSR_KPMF_REF_CLOCK, 12345);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_REF_CLOCK), ==, 12345);

    WRITE(pmu, CSR_KPMGC, F(KPMGC, FRST0, 1));
    g_assert_cmpuint(READ(pmu, CSR_KPMF_REF_CLOCK), ==, 0);

    /* The widest value a 48-bit counter holds is accepted. */
    WRITE(pmu, CSR_KPMF_REF_CLOCK, configurable_register_max_value);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_REF_CLOCK), ==,
                     configurable_register_max_value);

    pmu_free(pmu);
}

/*
 * One past that width is a programming error, and counter.c asserts on it.
 * Run in a subprocess so the abort is the assertion rather than the end of
 * the test binary.
 */
static void test_write_over_width(void)
{
    if (g_test_subprocess()) {
        struct pmu_t *pmu = pmu_new();

        WRITE(pmu, CSR_KPMF_REF_CLOCK, configurable_register_max_value + 1);
        pmu_free(pmu);
        return;
    }
    g_test_trap_subprocess(NULL, 0, 0);
    g_test_trap_assert_failed();
}

static void test_read_write_reset_all(void)
{
    struct pmu_t *pmu = pmu_new();
    const uint64_t ec = F(xPMEC, LVL, 0xf) |
                        F(xPMEC, MS, l2_cache_miss >> 8) |
                        F(xPMEC, ES, l2_cache_miss & 0xff);

    WRITE(pmu, CSR_KPMF_REF_CLOCK, 12345);
    WRITE(pmu, CSR_KPMF_CPU_CYCLES, 22345);
    WRITE(pmu, CSR_KPMF_INSTRUCTIONS, 32345);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_REF_CLOCK), ==, 12345);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_CPU_CYCLES), ==, 22345);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_INSTRUCTIONS), ==, 32345);

    /* Point every configurable counter at the same event. */
    WRITE(pmu, CSR_KPMEC0, ec);
    WRITE(pmu, CSR_KPMEC1, ec);
    WRITE(pmu, CSR_KPMEC2, ec);
    WRITE(pmu, CSR_KPMEC3, ec);

    WRITE(pmu, CSR_KPMED0, 42345);
    WRITE(pmu, CSR_KPMED1, 52345);
    WRITE(pmu, CSR_KPMED2, 62345);
    WRITE(pmu, CSR_KPMED3, 72345);
    g_assert_cmpuint(READ(pmu, CSR_KPMED0), ==, 42345);
    g_assert_cmpuint(READ(pmu, CSR_KPMED3), ==, 72345);

    /* A zero in the reset field leaves the counter alone. */
    WRITE(pmu, CSR_KPMGC, F(KPMGC, FRST0, 0));
    g_assert_cmpuint(READ(pmu, CSR_KPMF_REF_CLOCK), ==, 12345);
    WRITE(pmu, CSR_KPMGC, F(KPMGC, FRST0, 1));
    g_assert_cmpuint(READ(pmu, CSR_KPMF_REF_CLOCK), ==, 0);

    WRITE(pmu, CSR_KPMGC,
          F(KPMGC, FRST0, 1) | F(KPMGC, FRST1, 1) | F(KPMGC, FRST2, 1) |
          F(KPMGC, ERST0, 1) | F(KPMGC, ERST1, 1) | F(KPMGC, ERST2, 1) |
          F(KPMGC, ERST3, 1));

    g_assert_cmpuint(READ(pmu, CSR_KPMED0), ==, 0);
    g_assert_cmpuint(READ(pmu, CSR_KPMED1), ==, 0);
    g_assert_cmpuint(READ(pmu, CSR_KPMED2), ==, 0);
    g_assert_cmpuint(READ(pmu, CSR_KPMED3), ==, 0);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_REF_CLOCK), ==, 0);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_CPU_CYCLES), ==, 0);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_INSTRUCTIONS), ==, 0);

    pmu_free(pmu);
}

static void test_fixed_events(void)
{
    struct pmu_t *pmu = pmu_new();

    /* Fixed counters 1 and 2 on, at every execution level. */
    WRITE(pmu, CSR_KPMFC, F(KPMFC, LVL1, 0xf) | F(KPMFC, LVL2, 0xf));
    WRITE(pmu, CSR_KPMGC, F(KPMGC, FCEN1, 1) | F(KPMGC, FCEN2, 1));

    add_event(cpu_ticks, 1000);
    add_event(retired_instructions, 2000);
    add_event(cpu_ticks, 100);
    add_event(retired_instructions, 200);
    add_event(cpu_ticks, 10);
    add_event(retired_instructions, 20);
    pmu->update(pmu);

    /* Each counter accumulates only the event it is bound to. */
    g_assert_cmpuint(READ(pmu, CSR_KPMF_CPU_CYCLES), ==, 1110);
    g_assert_cmpuint(READ(pmu, CSR_KPMF_INSTRUCTIONS), ==, 2220);

    pmu_free(pmu);
}

static void test_overflow_interrupt(void)
{
    struct pmu_t *pmu = pmu_new();

    /* Start 100 short of wrapping, then feed 300 ticks. */
    WRITE(pmu, CSR_KPMF_CPU_CYCLES, configurable_register_max_value + 1 - 100);
    WRITE(pmu, CSR_KPMGC, F(KPMGC, FCEN1, 1));
    WRITE(pmu, CSR_KPMFC, F(KPMFC, INTE1, 1) | F(KPMFC, LVL1, 0xf));

    add_event(cpu_ticks, 300);
    pmu->update(pmu);

    g_assert_cmpuint(READ(pmu, CSR_KPMF_CPU_CYCLES), ==, 200);

    /* Only counter 1 overflowed. */
    g_assert_cmpuint(FIELD_EX64(READ(pmu, CSR_KPMGS), KPMGS, FOVF0), ==, 0);
    g_assert_cmpuint(FIELD_EX64(READ(pmu, CSR_KPMGS), KPMGS, FOVF1), ==, 1);
    g_assert_cmpuint(FIELD_EX64(READ(pmu, CSR_KPMGS), KPMGS, FOVF2), ==, 0);

    /* Writing the flag back clears it. */
    WRITE(pmu, CSR_KPMGS,
          FIELD_DP64(READ(pmu, CSR_KPMGS), KPMGS, FOVF1, 1));
    g_assert_cmpuint(FIELD_EX64(READ(pmu, CSR_KPMGS), KPMGS, FOVF1), ==, 0);

    pmu_free(pmu);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/tachyum/pmu/read-write-reset-fixed",
                    test_read_write_reset_fixed);
    g_test_add_func("/tachyum/pmu/write-over-width", test_write_over_width);
    g_test_add_func("/tachyum/pmu/read-write-reset-all",
                    test_read_write_reset_all);
    g_test_add_func("/tachyum/pmu/fixed-events", test_fixed_events);
    g_test_add_func("/tachyum/pmu/overflow-interrupt",
                    test_overflow_interrupt);

    return g_test_run();
}
