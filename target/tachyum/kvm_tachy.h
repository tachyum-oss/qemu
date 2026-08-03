/*
 * QEMU KVM support -- Tachyum
 *
 * Copyright (c) 2021 Tachyum
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 *
 */

#ifndef QEMU_KVM_TACHYUM_H
#define QEMU_KVM_TACHYUM_H

#include "system/kvm.h"
#include "system/memory.h"
#include "qemu/error-report.h"


/**
 * kvm_tachyum_vcpu_init:
 * @cs: CPUState
 *
 * Initialize (or reinitialize) the VCPU
 *
 * Returns: 0 if success else < 0 error code
 */
int kvm_tachyum_vcpu_init(CPUState *cs);


/**
 * kvm_tachyum_reset_vcpu
 * @cs: CPUState
 *
 * Reset the VCPU
 */
void kvm_tachyum_reset_vcpu(CPUState *cs);

/**
 * kvm_tachyum_vcpu_finalize:
 * @cs: CPUState
 * @feature: feature to finalize
 *
 * Finalizes the configuration of the specified VCPU feature.
 *
 * Returns: 0 if success else < 0 error code
 */
int kvm_tachyum_vcpu_finalize(CPUState *cs, int feature);

/**
 * kvm_get_vcpu_events:
 * @cpu: TACHYUMCPU
 *
 * Get VCPU related state from kvm.
 *
 * Returns: 0 if success else < 0 error code
 */
int kvm_get_vcpu_events(TACHYUMCPU *cpu);

/**
 * kvm_put_vcpu_events:
 * @cpu: TACHYUMCPU
 *
 * Put VCPU related state to kvm.
 *
 * Returns: 0 if success else < 0 error code
 */
int kvm_put_vcpu_events(TACHYUMCPU *cpu);


#endif /* QEMU_KVM_TACHYUM_H */
