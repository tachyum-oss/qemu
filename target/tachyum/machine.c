/*
 * QEMU Tachyum CPU
 *
 * Copyright (c) 2021 Tachyum Inc, Matus Kysel
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see
 * <http://www.gnu.org/licenses/lgpl-2.1.html>
 */

#include "qemu/osdep.h"
#include "cpu.h"
#include "migration/cpu.h"

static const VMStateDescription vms_vfpr = {
    .name = "vfpr",
    .version_id = 0,
    .minimum_version_id = 0,
    .fields = (VMStateField[]){
        VMSTATE_UINT64_ARRAY(u64, TachyumVectorReg, SLEN_64),
        VMSTATE_END_OF_LIST()
    }
};

static const VMStateDescription vms_atomic = {
    .name = "atomic",
    .version_id = 0,
    .minimum_version_id = 0,
    .fields = (VMStateField[]){
        VMSTATE_UINT64(addr, TACHYUMAtomic),
        VMSTATE_UINT64(val, TACHYUMAtomic),
        VMSTATE_UINT64(val128, TACHYUMAtomic),
        VMSTATE_END_OF_LIST()
    }
};

/*
 * FCSR is the single architectural source of truth for all FP control/status:
 * fp_status (softfloat rounding mode, FTZ/DAZ, accumulated exception flags) and
 * fpe_enables_qemu (the trap-enable masks in QEMU format) are both caches
 * derived from it, so neither is migrated directly.  The live flag bits are
 * only folded back into spr[CSR_FCSR] on a guest FCSR read, so refresh it here
 * before the spr[] array is serialized; post_load rebuilds the caches from it.
 */
static int tachyum_cpu_pre_save(void *opaque)
{
    TACHYUMCPU *cpu = opaque;
    CPUTACHYUMState *env = &cpu->env;

    env->spr[CSR_FCSR] = tachyum_cpu_get_fcsr(env);
    return 0;
}

static int tachyum_cpu_post_load(void *opaque, int version_id)
{
    TACHYUMCPU *cpu = opaque;
    CPUTACHYUMState *env = &cpu->env;

    /*
     * Rebuild fp_status and fpe_enables_qemu from the migrated FCSR.  The
     * static fp_status properties (NaN rules, tininess, ...) are reestablished
     * by the destination's CPU reset before the vmstate load, and set_fcsr only
     * touches the dynamic parts, so this reconstructs the complete FP state.
     */
    tachyum_cpu_set_fcsr(env, env->spr[CSR_FCSR]);
    return 0;
}

const VMStateDescription vmstate_tachyum_cpu = {
    .name = "cpu",
    //.unmigratable = 1, //if we want to disable
    .version_id = 1,
    .minimum_version_id = 1,
    .pre_save = tachyum_cpu_pre_save,
    .post_load = tachyum_cpu_post_load,
    .fields = (VMStateField[]){
        VMSTATE_UINTTL_ARRAY(env.gpr, TACHYUMCPU, TACHYUM_NUM_REGISTERS),
        VMSTATE_UINTTL_ARRAY(env.spr, TACHYUMCPU, TACHYUM_NUM_SREGS),
        VMSTATE_STRUCT_ARRAY(env.vfpr, TACHYUMCPU, TACHYUM_NUM_REGISTERS, 0,
                             vms_vfpr, TachyumVectorReg),
        /*
         * Predicate (mask) registers drive every predicated/vector op.  They
         * are opaque bitmasks (PRED_T is __uint128_t) with no element sub-
         * structure, so migrate the whole file as a raw byte buffer.  Tachyum
         * is little-endian and only ever runs on little-endian hosts, so the
         * raw copy is endianness-safe in practice.
         */
        VMSTATE_BUFFER_UNSAFE(env.predr, TACHYUMCPU, 0,
                              sizeof_field(CPUTACHYUMState, predr)),

        VMSTATE_UINTTL(env.prev_prio, TACHYUMCPU),
        VMSTATE_UINTTL(env.irq_is_claimed, TACHYUMCPU),

        /* Exception delivery state (some can be pending mid-exception). */
        VMSTATE_UINTTL(env.except_ifa, TACHYUMCPU),
        VMSTATE_UINTTL(env.except_isr, TACHYUMCPU),
        VMSTATE_UINTTL(env.except_esr, TACHYUMCPU),
        VMSTATE_UINTTL(env.except_lvl, TACHYUMCPU),
        VMSTATE_UINTTL(env.except_irqa, TACHYUMCPU),
        VMSTATE_UINTTL(env.isr_info, TACHYUMCPU),

        VMSTATE_UINTTL(env.pc, TACHYUMCPU),
        VMSTATE_UINTTL(env.purge_active, TACHYUMCPU),
        VMSTATE_UINTTL(env.sysflags, TACHYUMCPU),
        VMSTATE_UINT64(env.supported_cpls, TACHYUMCPU),

        VMSTATE_UINT32(env.features, TACHYUMCPU),
        /*
         * Not derivable from UVCR on the destination: UVCR holds a garbage
         * reset value until the guest's first write to it.
         */
        VMSTATE_UINT32(env.vec_size, TACHYUMCPU),
        VMSTATE_UINTTL(env.resetvec, TACHYUMCPU),

        VMSTATE_STRUCT(env.atomic, TACHYUMCPU, 0, vms_atomic, TACHYUMAtomic),
        VMSTATE_BOOL(env.tb_contains_rwin_push, TACHYUMCPU),
        VMSTATE_BOOL(env.tb_contains_rwin_pop, TACHYUMCPU),
        VMSTATE_UINTTL(env.tb_old_rsp, TACHYUMCPU),
        VMSTATE_UINTTL_ARRAY(env.tb_rwin, TACHYUMCPU, TACHYUM_NUM_REGISTERS),
        VMSTATE_BOOL(env.need_update_ra, TACHYUMCPU),
        VMSTATE_UINTTL(env.sig_ra_value, TACHYUMCPU),

        VMSTATE_END_OF_LIST()
    }
};
