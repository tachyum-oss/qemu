/*
 * Copyright (c) 2019 Tachyum, Inc
 * based on the RISCV CLINT device
 * and the PXA2 Timer code
 *
 * This code is licensed under the GPL.
 */
/*
 * SiFive CLINT (Core Local Interruptor)
 *
 * Copyright (c) 2016-2017 Sagar Karandikar, sagark@eecs.berkeley.edu
 * Copyright (c) 2017 SiFive, Inc.
 *
 * This provides real-time clock, and timer.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2 or later, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "hw/hw.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "system/system.h"
#include "hw/irq.h"
#include "hw/sysbus.h"
#include "hw/qdev-properties.h"
#include "hw/tachy/tachy_mcrgen.h"
#include "hw/core/cpu.h"
#include "target/tachyum/cpu.h"
#include "target/tachyum/cpu_bits.h"
#include "qemu/log.h"
#include "qemu/guest-random.h"

static inline void tachyum_mcrgen_raise_irq_on_cpu(TachyumMCRGenState *timer, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_interrupt(cpu, CPU_INTERRUPT_MCR);

    if (!is_locked) bql_unlock();
}

static inline void tachyum_mcrgen_reset_irq_on_cpu(TachyumMCRGenState *timer, CPUState *cpu)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_reset_interrupt(cpu, CPU_INTERRUPT_MCR);

    if (!is_locked) bql_unlock();
}

/* count must be power of 2 */
static inline uint64_t tachyum_mcrgen_randnum(TachyumMCRGenState *mcrgen)
{
    uint64_t id = qatomic_fetch_add(&mcrgen->rcnt, 1) & (TACHYUM_NIMGEN_RBUFSIZE - 1);
    return mcrgen->rbuf[id];
}

/* Called from CPU context */
static bool tachyum_mcrgen_should_schedule_next_failure(TachyumMCRGenState *mcrgen)
{
    uint64_t ilimit = FIELD_EX64(mcrgen->injc1, MCR2_INJC1, ILIMIT);
    return !!((mcrgen->injc0 & R_MCR2_INJC0_EN_MASK) &&
              (mcrgen->injc1 & R_MCR2_INJC1_EN_MASK) &&
              ((ilimit == 0) || (ilimit > mcrgen->err_counter)));
}


/* Called from CPU context */
static void tachyum_mcrgen_schedule_next_failure(TachyumMCRGenState *mcrgen, uint64_t time_s)
{
    uint64_t new_time_ns;

#if 0
    uint64_t rand_time_s;

    /* Set-up timer */
    rand_time_s = tachyum_mcrgen_randnum(mcrgen);
    rand_time_s &= ((16) - 1); /* modulo of 16 seconds */
    rand_time_s += 20; /* wait at least 20 seconds before next failure */
    printf("\n\n Failure occurs in %ld seconds \n\n", rand_time_s);
    new_time_ns = rand_time_s * NANOSECONDS_PER_SECOND + qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
#endif

    new_time_ns = time_s * (NANOSECONDS_PER_SECOND) + qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    mcrgen->scheduled = true;
    timer_mod(mcrgen->timer, new_time_ns);

    if (!is_locked) bql_unlock();
}

static void tachyum_mcrgen_reset_next_failure(TachyumMCRGenState *mcrgen)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    timer_del(mcrgen->timer);
    mcrgen->scheduled = false;

    if (!is_locked) bql_unlock();
}

void tachyum_mcrgen_update_mcr_control(CPUTACHYUMState *env, uint64_t regval)
{
    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    if (mcrgen == NULL)
        return;

    mcrgen->enabled = !!regval;

#if 0
    if (!regval) {
        tachyum_mcrgen_reset_next_failure(mcrgen);
    } else if (!mcrgen->scheduled) {
        tachyum_mcrgen_schedule_next_failure(mcrgen);
    }
#endif
}

static inline void tachyum_mcrgen_reevaluate_trigger(TachyumMCRGenState *mcrgen)
{
    if (((mcrgen->injc0 & R_MCR2_INJC0_EN_MASK) &&
        (mcrgen->injc1 & R_MCR2_INJC1_EN_MASK) &&
        (FIELD_EX64(mcrgen->injc1, MCR2_INJC1, ILIMIT))))
    {
        mcrgen->err_counter = 0;
    }

    if (tachyum_mcrgen_should_schedule_next_failure(mcrgen)) {
        tachyum_mcrgen_schedule_next_failure(mcrgen, FIELD_EX64(mcrgen->injc1, MCR2_INJC1, CNT));
    } else {
        tachyum_mcrgen_reset_next_failure(mcrgen);
    }
}

void tachyum_mcrgen_update_icmcr(CPUTACHYUMState *env, uint64_t val)
{
    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    if (mcrgen == NULL)
        return;

    uint64_t cpu_id = env_to_mcrgen_cpuid(env);
    mcrgen->icmcr[cpu_id] = val;
    if (val & R_xICMCR_EN_MASK)
        tachyum_mcrcpu_set(&mcrgen->icmcr_en, cpu_id);
    else
        tachyum_mcrcpu_clr(&mcrgen->icmcr_en, cpu_id);
}

void tachyum_mcrgen_inj_write(CPUTACHYUMState *env, uint64_t regno, uint64_t val)
{
    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    if (mcrgen == NULL)
        return;

    if (regno == CSR_MCR2_INJC0) {
        mcrgen->injc0 = val;
        tachyum_mcrgen_reevaluate_trigger(mcrgen);
    } else if (CSR_MCR2_INJC1) {
        mcrgen->injc1 = val;
        tachyum_mcrgen_reevaluate_trigger(mcrgen);
    } else if (CSR_MCR2_INJS) {
        mcrgen->err_counter = 0;
    }
}

uint64_t tachyum_mcrgen_inj_read(CPUTACHYUMState *env, uint64_t regno)
{
    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    if (mcrgen == NULL)
        return 0;

    if (regno == CSR_MCR2_INJC0) {
        return mcrgen->injc0;
    } else if (regno == CSR_MCR2_INJC1) {
        return mcrgen->injc1;
    } else if (regno == CSR_MCR2_INJS) {
        return  FIELD_DP64(0, MCR2_INJS, ICNT, mcrgen->err_counter) |
                FIELD_DP64(0, MCR2_INJS, ICNTO, mcrgen->err_counter > 255);
    }

    return 0;
}

/* timer context fn. */
static inline void mcrgen_failure_cb(void *opaque)
{
    TachyumMCRGenState *mcrgen = opaque;
    mcrgen->scheduled = false;
    uint64_t cpu_id = tachyum_mcrgen_randnum(mcrgen) % mcrgen->cpu_nr;
    tachyum_mcrgen_set_pending(mcrgen, cpu_id);
    mcrgen->err_counter++;
    if (tachyum_mcrgen_can_deliver_irq(mcrgen, cpu_id))
        tachyum_mcrgen_raise_irq_on_cpu(mcrgen, mcrgen->cpus[cpu_id]);
}

typedef struct {
    uint16_t ctrl;
    uint16_t status;
    uint16_t addr;
    uint16_t addr_info;
    uint16_t corrected;
} tachyum_mcr_regbank;

static tachyum_mcr_regbank tachyum_mcr_banks[] = {
    { CSR_MCR0_CONTROL, CSR_MCR0_STATUS, CSR_MCR0_ADDRESS, CSR_MCR0_ADDR_INFO, CSR_MCR0_CORRECTED },
    { CSR_MCR1_CONTROL, CSR_MCR1_STATUS, CSR_MCR1_ADDRESS, CSR_MCR1_ADDR_INFO, CSR_MCR1_CORRECTED },
    { CSR_MCR2_CONTROL, CSR_MCR2_STATUS, CSR_MCR2_ADDRESS, CSR_MCR2_ADDR_INFO, CSR_MCR2_CORRECTED },
    { CSR_MCR3_CONTROL, CSR_MCR3_STATUS, CSR_MCR3_ADDRESS, CSR_MCR3_ADDR_INFO, CSR_MCR3_CORRECTED },
    { CSR_MCR4_CONTROL, CSR_MCR4_STATUS, CSR_MCR4_ADDRESS, CSR_MCR4_ADDR_INFO, CSR_MCR4_CORRECTED },
    { CSR_MCR5_CONTROL, CSR_MCR5_STATUS, CSR_MCR5_ADDRESS, CSR_MCR5_ADDR_INFO, CSR_MCR5_CORRECTED },
};

/* Generate random data for MCR registetrs */
static void tachyum_mcrgen_gen_mcr_failure(CPUTACHYUMState *env)
{
    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    uint64_t bank_id = tachyum_mcrgen_randnum(mcrgen) % ARRAY_SIZE(tachyum_mcr_banks);
    tachyum_mcr_regbank *mcr_bank = &tachyum_mcr_banks[bank_id];
    env->spr[mcr_bank->ctrl] = tachyum_mcrgen_randnum(mcrgen);
    env->spr[mcr_bank->status] = tachyum_mcrgen_randnum(mcrgen) | R_MCR0_STATUS_V_MASK;
    env->spr[mcr_bank->addr] = tachyum_mcrgen_randnum(mcrgen);
    env->spr[mcr_bank->addr_info] = tachyum_mcrgen_randnum(mcrgen);
    env->spr[mcr_bank->corrected] = tachyum_mcrgen_randnum(mcrgen);
}

bool tachyum_mcrgen_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, uint64_t *isr, TachyumCPL cpu_cpl)
{
    static uint64_t faults[] = {
#if TACHYUM_NOT_IMPLEMENTED
        ASSEMBLE_xISR_RWX(V_ERR, I_ERR, R_xISR_EXEC_MASK),
        ASSEMBLE_xISR_RWX(V_CMC, I_CMC, 0),
#endif
        ASSEMBLE_xISR_RWX(V_MCR, A_MCR, 0),
    };

    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    if (mcrgen == NULL)
        return false;

    if (cpu_cpl == SYSM_LVL)
        return false;

    uint64_t cpu_id = env_to_mcrgen_cpuid(env);
    uint64_t fault_idx = tachyum_mcrgen_randnum(mcrgen) % SIZEOF_ARRAY(faults);
    uint64_t fault_isr = faults[fault_idx];

    /* Report back to qemu */
    *isr = fault_isr;
    *irqattr = create_irqattr(cpu_cpl, FIELD_EX64(mcrgen->icmcr[cpu_id], xICMCR, IRQL));

    /* Generate additionals info into registers */
    switch (FIELD_EX64(fault_isr, xISR, VECTOR)) {
        case V_MCR:
            tachyum_mcrgen_gen_mcr_failure(env);
        break;
    }

    return true;
}

void tachyum_mcrgen_cpu_acked(CPUTACHYUMState *env, bool accepted, TachyumCPL cpl)
{
    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    if (mcrgen == NULL)
        return;

    uint64_t cpu_id = env_to_mcrgen_cpuid(env);
    /* Raise next fault after previous is processed */
    if (accepted) {
        tachyum_mcrgen_reset_irq_on_cpu(mcrgen, mcrgen->cpus[cpu_id]);
        tachyum_mcrgen_clear_pending(mcrgen, cpu_id);
        if (tachyum_mcrgen_should_schedule_next_failure(mcrgen)) {
            tachyum_mcrgen_schedule_next_failure(mcrgen, FIELD_EX64(mcrgen->injc1, MCR2_INJC1, CNT));
        }
    }
}

void tachyum_mcrgen_update_cpu_ie(CPUTACHYUMState *env, bool ie, TachyumCPL at_cpl)
{
    TachyumMCRGenState *mcrgen = env_to_mcrgen(env);
    if (mcrgen == NULL)
        return;

    uint64_t cpu_id = env_to_mcrgen_cpuid(env);
    if (ie) {
        tachyum_mcrcpu_set_atomic(&mcrgen->cpu_ie, cpu_id);
        if (tachyum_mcrgen_can_deliver_irq(mcrgen, cpu_id))
            tachyum_mcrgen_raise_irq_on_cpu(mcrgen, mcrgen->cpus[cpu_id]);
    } else {
        tachyum_mcrcpu_clr_atomic(&mcrgen->cpu_ie, cpu_id);
        tachyum_mcrgen_reset_irq_on_cpu(mcrgen, mcrgen->cpus[cpu_id]);
    }
}

static void tachyum_mcrgen_realize(DeviceState *dev, Error **errp)
{
    TachyumMCRGenState *mcrgen = TACHYUM_MCRGEN(dev);
    CPUState *cpu_obj;
    CPUTACHYUMState *env;

    mcrgen->rcnt = 0;
    mcrgen->cpus = g_new0(CPUState*, mcrgen->cpu_nr);
    assert(mcrgen->cpus);
    mcrgen->icmcr = g_new0(uint64_t, mcrgen->cpu_nr);
    assert(mcrgen->icmcr);
    mcrgen->rbuf = g_new0(uint64_t, TACHYUM_NIMGEN_RBUFSIZE);
    assert(mcrgen->rbuf);
    qemu_guest_getrandom_nofail(mcrgen->rbuf, TACHYUM_NIMGEN_RBUFSIZE * sizeof(mcrgen->rbuf[0]));

    for (uint32_t cpu_id = 0; cpu_id < mcrgen->cpu_nr; cpu_id++) {
        cpu_obj = qemu_get_cpu(cpu_id + mcrgen->cpu_ofs);
        assert(cpu_obj);
        env = cpu_env(cpu_obj);
        assert(env);
        env->dev_mcrgen = dev;
        mcrgen->cpus[cpu_id] = cpu_obj;
    }

    mcrgen->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, &mcrgen_failure_cb, mcrgen);
}

static const Property tachyum_mcrgen_properties[] = {
    DEFINE_PROP_UINT64("cpu-nr", TachyumMCRGenState, cpu_nr, 32),
};

static void tachyum_mcrgen_class_init(ObjectClass *klass, const void *data)
{
    /* TODO: Enable if spec requires additonal attributes */
    DeviceClass *dc = DEVICE_CLASS(klass);
    dc->realize = tachyum_mcrgen_realize;
    device_class_set_props(dc, tachyum_mcrgen_properties);
}

static const TypeInfo tachyum_mcrgen_info = {
    .name          = TYPE_TACHYUM_MCRGEN,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumMCRGenState),
    .class_init    = tachyum_mcrgen_class_init,
};

static void tachyum_mcrgen_register_types(void)
{
    type_register_static(&tachyum_mcrgen_info);
}

type_init(tachyum_mcrgen_register_types)

/*
 * Create Tachyum_Timer device.
 */
DeviceState *tachyum_mcrgen_create(uint32_t cpu_nr)
{
    DeviceState *dev = qdev_new(TYPE_TACHYUM_MCRGEN);

    qdev_prop_set_uint64(dev, "cpu-nr", cpu_nr);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);

    return dev;
}
