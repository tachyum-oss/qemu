/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * Copyright (C) 2021 Tachyum
 *
 * Copyright (C) 2012 - Virtual Open Systems and Columbia University
 * Author: Christoffer Dall <c.dall@virtualopensystems.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef __TACHYUM_KVM_H__
#define __TACHYUM_KVM_H__

#ifndef __ASSEMBLY__

#include <linux/types.h>
#include <asm/ptrace.h>

// TODO verify this define
#define __KVM_HAVE_READONLY_MEM
#define __KVM_HAVE_IRQ_LINE

// TODO verify this define
#define KVM_COALESCED_MMIO_PAGE_OFFSET 1

#define KVM_INTERRUPT_SET       -1U
#define KVM_INTERRUPT_UNSET     -2U

/* for KVM_GET_REGS and KVM_SET_REGS */
struct kvm_regs {
};

/* for KVM_GET_FPU and KVM_SET_FPU */
struct kvm_fpu {
};

/* KVM Debug exit structure */
struct kvm_debug_exit_arch {
};

/* for KVM_SET_GUEST_DEBUG */
struct kvm_guest_debug_arch {
};

/* definition of registers in kvm_run */
struct kvm_sync_regs {
};

/* for KVM_GET_SREGS and KVM_SET_SREGS */
struct kvm_sregs {
};

/* CORE registers for KVM_GET_ONE_REG and KVM_SET_ONE_REG */
struct kvm_tachyum_core {
        unsigned long regs[32];
        unsigned long rsp;
        unsigned long pc;
        unsigned long mode;
};

/* Possible privilege modes for kvm_tachyum_core */
#define KVM_TACHYUM_MODE_U        3
#define KVM_TACHYUM_MODE_H        2
#define KVM_TACHYUM_MODE_S        1


#define KVM_CORE_REG_SIZE       8

// TODO evaluate moving these regs to kvm_sregs

/* CSR registers for KVM_GET_ONE_REG and KVM_SET_ONE_REG */
struct kvm_tachyum_csr {
        unsigned long kcsr;
        unsigned long kgcr;
        unsigned long kvmsr;
        unsigned long kip;
        unsigned long kifa;
        unsigned long kivt;
        unsigned long kisr;
};

/* TIMER registers for KVM_GET_ONE_REG and KVM_SET_ONE_REG */
struct kvm_tachyum_timer {
        unsigned long ktime;
        unsigned long ktimer;
        unsigned long ktimeofs;
};

/* Possible states for kvm_tachyum_timer */
#define KVM_TACHYUM_TIMER_STATE_OFF       0
#define KVM_TACHYUM_TIMER_STATE_ON        1


/* Normal registers */
#define KVM_REG_TACHYUM_CORE_REG(name)      (offsetof(struct kvm_tachyum_core, name) / sizeof(unsigned long))



#endif /* __ASSEMBLY__ */

#endif /* __TACHYUM_KVM_H__ */
