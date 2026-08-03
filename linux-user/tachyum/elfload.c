/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "qemu/osdep.h"
#include "qemu.h"
#include "loader.h"
#include "target_elf.h"
#include "elf.h"


const char *get_elf_cpu_model(uint32_t eflags)
{
    return "any";
}

void elf_core_copy_regs(target_elf_gregset_t *r, const CPUTACHYUMState *env)
{
    for (int i = 0; i < 32; i++) {
        r->gpr[i] = tswapal(env->gpr[i]);
    }
    r->pc = tswapal(env->pc);
    r->rsp = tswapal(env->spr[CSR_RSP]);
    /* sigaltstack_use_flag and rwra are kernel-private. */
}

const VdsoImageInfo *get_vdso_image_info(uint32_t elf_flags)
{
#include VDSO_HEADER
    /*
     * The prebuilt vdso is flat-ABI: its syscall stubs take arguments and
     * return the result in r24+, which under the register-window ABI are
     * the caller's outgoing registers.  RW guests keep the sigtramp page
     * (whose two-instruction trampoline is ABI-independent) instead.
     */
    return elf_flags & EF_TACHYUM_REGISTER_ABI_RW ? NULL : &vdso_flat_image_info;
}
