#ifndef TARGET_CPU_H
#define TARGET_CPU_H

#include "tachyum-opc.h"

static inline void cpu_clone_regs_child(CPUTACHYUMState *env,
                                        target_ulong newsp,
                                        unsigned flags)
{
    if (newsp) {
        env->gpr[TACHYUM_SP_REG] = newsp;
    }
    env->gpr[TACHYUM_RETVAL_REG] = 0;
}

/*
 * The register-window spill stack lives at the low end of the thread's stack
 * region and grows up towards SP (which grows down from newsp), mirroring the
 * layout target_cpu_copy_regs() sets up for the initial thread.  Only clone3()
 * tells us how big that region is; legacy clone(2) passes no size, so RSP is
 * left as inherited.  This matches arch/tachyum/kernel/process.c:copy_thread().
 */
static inline void cpu_clone_regs_child_stack(CPUTACHYUMState *env,
                                              target_ulong newsp,
                                              target_ulong stack_size)
{
    if (newsp && stack_size) {
        /* musl/glibc : offset 16 not to touch the guard area */
        env->spr[CSR_RSP] = newsp - stack_size + 16;
    }
}
#define cpu_clone_regs_child_stack cpu_clone_regs_child_stack

static inline void cpu_clone_regs_parent(CPUTACHYUMState *env, unsigned flags)
{
}

static inline void cpu_set_tls(CPUTACHYUMState *env, target_ulong newtls)
{
    env->gpr[TACHYUM_TP_REG] = newtls;
}

static inline abi_ulong get_sp_from_cpustate(CPUTACHYUMState *state)
{
    return state->gpr[TACHYUM_SP_REG];
}
#endif
