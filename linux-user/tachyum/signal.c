/*
 *  Emulation of Linux signals
 *
 *  Copyright (c) 2003 Fabrice Bellard
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, see <http://www.gnu.org/licenses/>.
 */
#include "qemu/osdep.h"
#include "qemu.h"
#include "user-internals.h"
#include "cpu.h"
#include "signal-common.h"
#include "linux-user/trace.h"
#include "target/tachyum/tachyum-opc.h"
#include "vdso-asmoffset.h"

/* Signal handler invocation must be transparent for the code being
   interrupted. Complete CPU state is saved on entry and restored
   before returning from the handler. Process sigmask is also saved to block
   signals while the handler is running. The handler gets its own stack,
   which also doubles as storage for the CPU state and sigmask.
*/

// Room for 2Kb VLEN (the "* 2" is because TachyumVectorReg is 1Kb)
//#define TACHYUM_NUM_VREGS_IN_LONGS ((sizeof (TachyumVectorReg) * 2 / sizeof (abi_long)) * TACHYUM_NUM_REGISTERS)
#define TACHYUM_NUM_VREGS_IN_LONGS ((sizeof (TachyumVectorReg) / sizeof (abi_long)) * TACHYUM_NUM_REGISTERS)

#ifndef __TACHYUM_FEATURE_PRF
// Add these types only if we are not getting them from kernel headers.
// Maybe there is better way than this ifndef -> I guess usage of different type names could be fine

// Room for 2Kb VLEN
//typedef struct { __u64 pred[4]; } tachyum_pred_reg_t;
// Room for 1Kb VLEN
typedef struct { __u64 pred[2]; } tachyum_pred_reg_t;

// p0 is a constant, so the first item is ignored and it works as padding
struct tachyum_predicate_regs {
    tachyum_pred_reg_t pred_regs[PREG_SZ];
};
#endif


// This must match similar structures in:
//    sim/tachyum/tachyum-signal.c (gdbsim -- target_sigcontext_t)
//    sysdeps/unix/sysv/linux/tachy/sys/ucontext.h (GLIBC -- mcontext_t)
//    arch/tachy/include/uapi/asm/sigcontext.h (Linux -- struct sigcontext) ?
//    src/runtime/defs_linux_tachy.go (GO -- sigcontext struct)
struct target_sigcontext {
    abi_long gpr[TACHYUM_NUM_REGISTERS];
    abi_long pc;
    abi_long rsp;
    abi_long sigaltstack_use_flag;
    abi_long rwra;
    abi_long vfpr[TACHYUM_NUM_VREGS_IN_LONGS];
    abi_long fcsr;
    abi_long rsrv2[3];
    struct tachyum_predicate_regs predicate;
} __attribute__((__aligned__(16)));

struct target_ucontext {
    unsigned long uc_flags;
    struct target_ucontext *uc_link;
    target_stack_t uc_stack;
    abi_long uc_sigmask[16];
    struct target_sigcontext uc_mcontext;
};

struct target_rt_sigframe {
    /*
     * No trampoline here: like the kernel, the rt_sigreturn trampoline
     * lives in the vdso (flat guests), or on its own sigtramp page (RW
     * guests, which don't get the flat-ABI vdso) -- either way
     * default_rt_sigreturn points at it.
     */
    target_siginfo_t info;
    struct target_ucontext uc;
    /* We need to add additional padding for sigframe in case async signal will
       be received in function prologue where we are doing store instruction
       with negative offset and just later we modify SP. This padding is used
       in signal handler, that is creating sigframe based on actual SP value,
       so it will not touch any values that we stored before adjusting SP value */
    long long __sigframe_padding[MEMOFS_SKEW / sizeof(long long)];
};

/*
 * The vdso's signal-frame unwind info describes this frame layout with the
 * constants in vdso-asmoffset.h -- keep them in sync.
 */
QEMU_BUILD_BUG_ON(offsetof(struct target_rt_sigframe, uc.uc_mcontext)
                  != offsetof_uc_mcontext);
QEMU_BUILD_BUG_ON(offsetof(struct target_sigcontext, pc) != offsetof_mc_pc);
QEMU_BUILD_BUG_ON(offsetof(struct target_sigcontext, vfpr) != offsetof_mc_vfpr);
#if VLEN_BITS == 1024
/*
 * A narrower build shrinks the vfpr save slots below (TACHYUM_NUM_VREGS_IN_
 * LONGS scales with the build's VLEN), deviating from the fixed-1024-bit
 * kernel sigcontext layout that the vdso's vector/predicate unwind rows
 * (and glibc, and gdbsim) assume.  The gpr/pc rows above stay valid.
 */
QEMU_BUILD_BUG_ON(sizeof(TachyumVectorReg) != sizeof_vreg);
QEMU_BUILD_BUG_ON(sizeof(tachyum_pred_reg_t) != sizeof_predreg);
QEMU_BUILD_BUG_ON(offsetof(struct target_sigcontext, predicate)
                  != offsetof_mc_predicate);
#endif

static abi_ulong get_sigframe(struct target_sigaction *ka,
                              CPUTACHYUMState *regs, size_t framesize)
{
    abi_ulong sp = get_sp_from_cpustate(regs);

    /* If we are on the alternate signal stack and would overflow it, don't.
       Return an always-bogus address instead so we will die with SIGSEGV. */
    if (on_sig_stack(sp) && !likely(on_sig_stack(sp - framesize)))
        return -1L;

    /* This is the X/Open sanctioned signal stack switching.  */
    sp = target_sigsp(sp, ka) - framesize;

    sp &= ~15UL;

    return sp;
}

static void setup_sigcontext(struct target_sigcontext *sc, CPUTACHYUMState *env)
{
    for (int i = 0; i < TACHYUM_NUM_REGISTERS; i++)
        __put_user(env->gpr[i], &sc->gpr[i]);

    __put_user(env->pc, &sc->pc);
    __put_user(env->spr[CSR_RSP], &sc->rsp);
    /* Kernel-private bookkeeping slots: QEMU models neither, but they must
     * not leak whatever guest stack garbage occupied the frame (issue #445;
     * arch_dump.c zeroes the same pair in core notes). */
    __put_user(0, &sc->sigaltstack_use_flag);
    __put_user(0, &sc->rwra);

    for (int i = 0; i < TACHYUM_NUM_REGISTERS; i++)
        for (int velem = 0; velem < SIZEOF_ARRAY(env->vfpr[0].d); velem++)
            __put_user(env->vfpr[i].d[velem], &sc->vfpr[i * SIZEOF_ARRAY(env->vfpr[0].d) + velem]);

    /* predicate registers exclude p0 register */
    char *paddr[PREG_SZ] = {
        NULL,
        (char *)&sc->predicate.pred_regs[1], (char *)&sc->predicate.pred_regs[2],
        (char *)&sc->predicate.pred_regs[3], (char *)&sc->predicate.pred_regs[4],
        (char *)&sc->predicate.pred_regs[5], (char *)&sc->predicate.pred_regs[6],
        (char *)&sc->predicate.pred_regs[7]
    };

    for (int i = 1; i < PREG_SZ; i++) {
        char *env_addr = (char *)&env->predr[i];
        /* __put_user() can handle up to 64 bits */
        for (int j = 0; j < sizeof (PRED_T); j += sizeof (abi_long))
            __put_user(*(abi_long *)(env_addr + j), (abi_long *)(paddr[i] + j));
    }

    /* env->spr[CSR_FCSR] is only a cache refreshed on architectural reads;
     * the live sticky flags sit in env->fp_status.  Derive the real value so
     * the handler sees the interrupted computation's flags (issue #445;
     * machine.c does the same for migration). */
    __put_user(tachyum_cpu_get_fcsr(env), &sc->fcsr);
}

static void setup_ucontext(struct target_ucontext *uc,
                           CPUTACHYUMState *env, target_sigset_t *set)
{
    __put_user(0,    &(uc->uc_flags));
    __put_user(0,    &(uc->uc_link));

    target_save_altstack(&uc->uc_stack, env);

    for (int i = 0; i < TARGET_NSIG_WORDS; i++)
        __put_user(set->sig[i], &(uc->uc_sigmask[i]));

    setup_sigcontext(&uc->uc_mcontext, env);
}


#include "tachyum-opc-ctor.h"

/* Install trampoline to jump back from signal handler.
 * The trampoline calls syscall rt_sigreturn that restores user context.
 */
static inline void install_sigtramp(uint32_t *tramp, unsigned int syscall_id)
{
    /*
     *     li   r31, syscall_id     0x387c008b for rt_sigreturn
     *     kcall                    0x000000d0
     *
     * The same two instructions glibc's sigrestorer.S and the kernel's vdso
     * rt_sigreturn.S assemble to.  TACHYUM_SYSCALL_REG is r31 under both the
     * flat and the register-window ABI, so the trampoline is ABI-independent.
     */
    __put_user(TACHYUM_CTOR_INSN_LI(TACHYUM_SYSCALL_REG, syscall_id), tramp + 0);
    __put_user(TACHYUM_CTOR_INSN_KCALL, tramp + 1);
}

void setup_rt_frame(int sig, struct target_sigaction *ka,
                           target_siginfo_t *info,
                           target_sigset_t *set, CPUTACHYUMState *env)
{
    abi_ulong frame_addr;
    abi_ulong sa_restorer;
    struct target_rt_sigframe *frame;

    frame_addr = get_sigframe(ka, env, sizeof(*frame));
    trace_user_setup_rt_frame(env, frame_addr);

    if (!lock_user_struct(VERIFY_WRITE, frame, frame_addr, 0)) {
        goto badframe;
    }

    setup_ucontext(&frame->uc, env, set);
    frame->info = *info;

    /*
     * Set up to return from userspace.  The kernel (arch/tachyum/kernel/
     * signal.c setup_rt_frame()) defaults the handler's return address to its
     * own rt_sigreturn trampoline -- the vdso entry there and here for flat
     * guests, the sigtramp page built by setup_sigtramp() for RW guests --
     * and only takes the guest's sa_restorer
     * when SA_RESTORER says the guest supplied one.  glibc always does supply
     * one (sigrestorer.S via SET_SA_RESTORER), so the trampoline is the
     * fallback for everything that goes to rt_sigaction(2) directly.
     */
    sa_restorer = default_rt_sigreturn;
    if (ka->sa_flags & TARGET_SA_RESTORER) {
        sa_restorer = ka->sa_restorer;
    }

    env->pc = ka->_sa_handler;
    env->gpr[TACHYUM_SP_REG] = frame_addr;
    env->gpr[TACHYUM_ARG0_REG] = sig;
    env->gpr[TACHYUM_ARG0_REG + 1] = frame_addr + offsetof(struct target_rt_sigframe, info);
    env->gpr[TACHYUM_ARG0_REG + 2] = frame_addr + offsetof(struct target_rt_sigframe, uc);
    env->gpr[TACHYUM_RA_REG] = sa_restorer;
    tachyum_cpu_set_fcsr(env, 0);
    // Return address has to be saved to 'ra' on rsp
    if (on_sig_stack(frame_addr)) {
        TaskState *ts = (TaskState *)thread_cpu->opaque;
        /* set rsp at the top of the alternate stack */
        env->spr[CSR_RSP] = ts->sigaltstack_used.ss_sp;
        frame->uc.uc_mcontext.sigaltstack_use_flag = 1;

    }
    env->spr[CSR_RSP] += sizeof(abi_long) * REG_WINDOW_SZ;
    env->need_update_ra = true;
    env->sig_ra_value = sa_restorer;

    return;

badframe:
    unlock_user_struct(frame, frame_addr, 1);
    if (sig == TARGET_SIGSEGV) {
        ka->_sa_handler = TARGET_SIG_DFL;
    }
    force_sig(TARGET_SIGSEGV);
}

static void restore_sigcontext(CPUTACHYUMState *env, struct target_sigcontext *sc)
{
    for (int i = 0; i < TACHYUM_NUM_REGISTERS; i++)
        __get_user(env->gpr[i], &sc->gpr[i]);

    __get_user(env->pc, &sc->pc);
    __get_user(env->spr[CSR_RSP], &sc->rsp);

    for (int i = 0; i < TACHYUM_NUM_REGISTERS; i++)
        for (int velem = 0; velem < SIZEOF_ARRAY(env->vfpr[0].d); velem++)
            __get_user(env->vfpr[i].d[velem], &sc->vfpr[i * SIZEOF_ARRAY(env->vfpr[0].d) + velem]);

    /* predicate registers exclude p0 register */
    char *paddr[PREG_SZ] = {
        NULL,
        (char *)&sc->predicate.pred_regs[1], (char *)&sc->predicate.pred_regs[2],
        (char *)&sc->predicate.pred_regs[3], (char *)&sc->predicate.pred_regs[4],
        (char *)&sc->predicate.pred_regs[5], (char *)&sc->predicate.pred_regs[6],
        (char *)&sc->predicate.pred_regs[7]
    };

    for (int i = 1; i < PREG_SZ; i++) {
        char *env_addr = (char *)&env->predr[i];
        /* __get_user() can handle up to 64 bits */
        for (int j = 0; j < sizeof (PRED_T); j += sizeof (abi_long))
            __get_user(*(abi_long *)(env_addr + j), (abi_long *)(paddr[i] + j));
    }

    __get_user(env->spr[CSR_FCSR], &sc->fcsr);
    /* Reconstitute host softfloat state (rounding mode, flags, masks) from
     * the restored FCSR, mirroring the normal FCSR CSR-write path
     * (fcsr_write() in op_helper.c). Without this env->fp_status stays
     * inconsistent with the guest FCSR and FP results after sigreturn can
     * be wrong. */
    tachyum_cpu_set_fcsr(env, env->spr[CSR_FCSR]);
}

static void restore_ucontext(CPUTACHYUMState *env, struct target_ucontext *uc)
{
    sigset_t blocked;
    target_sigset_t target_set;
    int i;

    target_sigemptyset(&target_set);
    for (i = 0; i < TARGET_NSIG_WORDS; i++)
        __get_user(target_set.sig[i], &(uc->uc_sigmask[i]));

    target_to_host_sigset_internal(&blocked, &target_set);
    set_sigmask(&blocked);
    restore_sigcontext(env, &uc->uc_mcontext);
}

long do_rt_sigreturn(CPUTACHYUMState *env)
{
    struct target_rt_sigframe *frame;
    abi_ulong frame_addr;

    frame_addr = env->gpr[TACHYUM_SP_REG];
    trace_user_do_sigreturn(env, frame_addr);
    if (!lock_user_struct(VERIFY_READ, frame, frame_addr, 1))
        goto badframe;

    restore_ucontext(env, &frame->uc);

    target_restore_altstack(&frame->uc.uc_stack, env);

    unlock_user_struct(frame, frame_addr, 0);
    return -QEMU_ESIGRETURN;

badframe:
    unlock_user_struct(frame, frame_addr, 0);
    force_sig(TARGET_SIGSEGV);
    return 0;
}

void setup_sigtramp(abi_ulong sigtramp_page)
{
    uint32_t *tramp = lock_user(VERIFY_WRITE, sigtramp_page, 8, 0);
    assert(tramp != NULL);

    install_sigtramp(tramp, TARGET_NR_rt_sigreturn);

    default_rt_sigreturn = sigtramp_page;
    unlock_user(tramp, sigtramp_page, 8);
}
