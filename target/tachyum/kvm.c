/*
 * Tachyum implementation of KVM hooks
 *
 * Copyright 2021 Tachyum
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 *
 */

#include "qemu/osdep.h"
#include <sys/ioctl.h>
#include <sys/ptrace.h>

#include <linux/elf.h>
#include <linux/kvm.h>

#include "qapi/error.h"
#include "cpu.h"
#include "qemu/timer.h"
#include "qemu/error-report.h"
#include "qemu/host-utils.h"
#include "qemu/log.h"
#include "qemu/main-loop.h"
#include "exec/gdbstub.h"
#include "system/runstate.h"
#include "system/kvm.h"
#include "system/kvm_int.h"
#include "kvm_tachy.h"
#include "hw/acpi/acpi.h"
#include "hw/acpi/ghes.h"
#include "hw/tachy/virt.h"

// Uncomment to get tachy specific KVM debug messages
#define DEBUG_KVM

#ifdef DEBUG_KVM
#define DPRINTF(fmt, ...) \
    do { fprintf(stderr, fmt, ## __VA_ARGS__); } while (0)
#else
#define DPRINTF(fmt, ...) \
    do { } while (0)
#endif

const KVMCapabilityInfo kvm_arch_required_capabilities[] = {
    KVM_CAP_LAST_INFO
};

unsigned long kvm_arch_vcpu_id(CPUState *cpu)
{
    return cpu->cpu_index;
}

int kvm_arch_init(MachineState *ms, KVMState *s)
{
    kvm_async_interrupts_allowed = true;

    return 0;
}

int kvm_arch_irqchip_create(KVMState *s)
{
    return 0;
}

int kvm_arch_pre_create_vcpu(CPUState *cs, Error **errp)
{
    return 0;
}

int kvm_arch_init_vcpu(CPUState *cs)
{
    return 0;
}

void kvm_arch_accel_class_init(ObjectClass *oc)
{
}

int kvm_arch_destroy_vcpu(CPUState *cs)
{
    return 0;
}

void kvm_tachyum_reset_vcpu(CPUState *cs)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;

    env->pc = cpu->env.loader_start;
    env->gpr[TACHYUM_ARG0_REG] = 0;
    env->gpr[TACHYUM_ARG0_REG + 1] = cpu->env.fdt_start;
}

int kvm_arch_put_registers(CPUState *cs, KvmPutState level, Error **errp)
{
    int ret;
    struct kvm_one_reg reg;

    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;

    for (int i = 0; i <= 31; i++) {
        reg.id = KVM_REG_TACHYUM_CORE_REG(regs[i]);
        reg.addr = (uintptr_t) &env->gpr[i];
        ret = kvm_vcpu_ioctl(cs, KVM_SET_ONE_REG, &reg);
        if (ret) {
            return ret;
        }
    }

    reg.id = KVM_REG_TACHYUM_CORE_REG(pc);
    reg.addr = (uintptr_t) &env->pc;
    ret = kvm_vcpu_ioctl(cs, KVM_SET_ONE_REG, &reg);
    if (ret) {
        return ret;
    }

   /*
    * Setting VCPU events should be triggered after syncing the registers
    * to avoid overwriting potential changes made by KVM upon calling
    * KVM_SET_VCPU_EVENTS ioctl
    */
    ret = kvm_put_vcpu_events(cpu);

    return ret;
}

int kvm_arch_get_registers(CPUState *cs, Error **errp)
{
    struct kvm_one_reg reg;
    int ret;

    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;

    for (int i = 0; i <= 31; i++) {
        reg.id = KVM_REG_TACHYUM_CORE_REG(regs[i]);
        reg.addr = (uintptr_t) &env->gpr[i];
        ret = kvm_vcpu_ioctl(cs, KVM_GET_ONE_REG, &reg);
        if (ret) {
            return ret;
        }
    }

    reg.id = KVM_REG_TACHYUM_CORE_REG(pc);
    reg.addr = (uintptr_t) &env->pc;
    ret = kvm_vcpu_ioctl(cs, KVM_GET_ONE_REG, &reg);

    return ret;

}

int kvm_put_vcpu_events(TACHYUMCPU *cpu)
{
    return 0;
}

int kvm_get_vcpu_events(TACHYUMCPU *cpu)
{
    return 0;
}

void kvm_arch_pre_run(CPUState *cs, struct kvm_run *run)
{
    int ret;
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    if (cpu_test_interrupt(cs, CPU_INTERRUPT_EXTINT)) {
        struct kvm_interrupt intr = { .irq = 10 };
        ret = kvm_vcpu_ioctl(cs, KVM_INTERRUPT, &intr);
        if (ret < 0) {
            printf("Interrupt injection failed %d \n", ret);
        }
        cpu_reset_interrupt(cs, CPU_INTERRUPT_EXTINT);
    }

    if (!is_locked) bql_unlock();
}

MemTxAttrs kvm_arch_post_run(CPUState *cs, struct kvm_run *run)
{
    return MEMTXATTRS_UNSPECIFIED;
}

int kvm_arch_process_async_events(CPUState *cs)
{
    return cs->halted;
}

int kvm_arch_insert_sw_breakpoint(CPUState *cs, struct kvm_sw_breakpoint *bp)
{
    return 0;
}

int kvm_arch_remove_sw_breakpoint(CPUState *cs, struct kvm_sw_breakpoint *bp)
{
    return 0;
}

int kvm_arch_insert_hw_breakpoint(target_ulong addr,
                                  target_ulong len, int type)
{
    return 0;
}

int kvm_arch_remove_hw_breakpoint(target_ulong addr,
                                  target_ulong len, int type)
{
    return 0;
}

void kvm_arch_remove_all_hw_breakpoints(void)
{
}

void kvm_arch_update_guest_debug(CPUState *cs, struct kvm_guest_debug *dbg)
{
#if 0
    if (kvm_sw_breakpoints_active(cs)) {
        dbg->control |= KVM_GUESTDBG_ENABLE;// | KVM_GUESTDBG_USE_SW_BP;
    }
#endif
}

int kvm_arch_handle_exit(CPUState *cs, struct kvm_run *run)
{
    int ret = -1;

    switch (run->exit_reason) {
//    case KVM_EXIT_HLT:
//        break;
//    case KVM_EXIT_DEBUG:
//        if (kvm_tachyum_handle_debug(cs, run)) {
//            ret = EXCP_DEBUG;
//        } /* otherwise return to guest */
//        break;
    default:
        qemu_log_mask(LOG_UNIMP, "%s: un-handled exit reason %d\n",
                      __func__, run->exit_reason);
        break;
    }
    return ret;
}

bool kvm_arch_stop_on_emulation_error(CPUState *cs)
{
    return true;
}

void kvm_arch_init_irq_routing(KVMState *s)
{ }


int kvm_arch_fixup_msi_route(struct kvm_irq_routing_entry *route,
                             uint64_t address, uint32_t data, PCIDevice *dev)
{
    return 0;
}

int kvm_arch_add_msi_route_post(struct kvm_irq_routing_entry *route,
                                int vector, PCIDevice *dev)
{
    return 0;
}

int kvm_arch_release_virq_post(int virq)
{
    return 0;
}

int kvm_arch_msi_data_to_gsi(uint32_t data)
{
    return data & 0xffff;
}

int kvm_arch_get_default_type(MachineState *machine)
{
    return 0;
}

