/*
 * host-signal.h: signal info dependent on the host architecture
 *
 * Copyright (c) 2022 Tachyum
 */

#ifndef TACHYUM_HOST_SIGNAL_H
#define TACHYUM_HOST_SIGNAL_H

/* The third argument to a SA_SIGINFO handler is ucontext_t. */
typedef ucontext_t host_sigcontext;

static inline uintptr_t host_signal_pc(host_sigcontext *uc)
{
    return uc->uc_mcontext.pc;
}

static inline void host_signal_set_pc(host_sigcontext *uc, uintptr_t pc)
{
    uc->uc_mcontext.pc = pc;
}

static inline void *host_signal_mask(host_sigcontext *uc)
{
    return &uc->uc_sigmask;
}

static inline bool host_signal_write(siginfo_t *info, host_sigcontext *uc)
{
    // TODO find out the way how to detect store instructions
#if 0
    uint32_t insn = *(uint32_t *)host_signal_pc(uc);
    return (insn & 0xff000000) == 0x1f000000
        || (insn & 0xff000000) == 0x1e000000
        || (insn & 0xff000000) == 0x18000000;
#endif
    // For now, we pretend that everything is write if the problem is SEGV_ACCERR
    // it allows us to run self-modifying code as jvm
    return info->si_signo  == SIGSEGV && info->si_code == SEGV_ACCERR;
}

#endif
