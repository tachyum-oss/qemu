/*
 *  qemu user cpu loop
 *
 *  Copyright (c) 2003-2008 Fabrice Bellard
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
#include "user/cpu_loop.h"
#include "signal-common.h"
#include "cpu.h"

void cpu_loop(CPUTACHYUMState *env)
{
    CPUState *cs = env_cpu(env);
    int trapnr, sigcode;
    target_ulong ret;

    for (;;) {
        cpu_exec_start(cs);
        trapnr = cpu_exec(cs);
        cpu_exec_end(cs);
        qemu_process_cpu_events(cs);

        // XXX - The trapnr value is a mix of EXCP_xxx constants, V_xxx constants,
        //       and gdbstep; is there a better way to do this?
        switch (trapnr) {
        case EXCP_INTERRUPT:
            /* just indicate that signals should be handled asap */
            break;
        case EXCP_ATOMIC:
            cpu_exec_step_atomic(cs);
            break;
        case V_KHCALL:
            env->pc += tachyum_insn_size;
            ret = do_syscall(env,
                                 env->gpr[TACHYUM_SYSCALL_REG],
                                 env->gpr[TACHYUM_SYSCALL_ARG0_REG],
                                 env->gpr[TACHYUM_SYSCALL_ARG0_REG+1],
                                 env->gpr[TACHYUM_SYSCALL_ARG0_REG+2],
                                 env->gpr[TACHYUM_SYSCALL_ARG0_REG+3],
                                 env->gpr[TACHYUM_SYSCALL_ARG0_REG+4],
                                 env->gpr[TACHYUM_SYSCALL_ARG0_REG+5],
                                 0, 0);
            if (ret == -QEMU_ERESTARTSYS) {
                env->pc -= tachyum_insn_size;
            } else if (ret != -QEMU_ESIGRETURN) {
                env->gpr[TACHYUM_RETVAL_REG] = ret;
            }
            if (cs->singlestep_enabled) {
                goto gdbstep;
            }
            break;
        case V_GENERAL:
            unsigned order = FIELD_EX64(tachyum_get_except_isr(env), xISR, ORDER);

            if (order >= T_TRAP0 && order <= T_TRAP31)
                force_sig_fault(TARGET_SIGABRT, order-T_TRAP0, env->pc);
            else
                force_sig_fault(TARGET_SIGILL, TARGET_ILL_ILLOPC, env->pc);
            break;
        case V_UNALGN:
            /*
             * Reachable from an indirect branch to a target that is not 4-byte
             * aligned (issue #450) -- the target raises this itself, at the
             * branch, so unlike a memory fault it does arrive here.  The fault
             * address is the rejected target, not the branch, which is what a
             * SIGBUS handler wants to see.
             */
            force_sig_fault(TARGET_SIGBUS, TARGET_BUS_ADRALN,
                            tachyum_get_except_ifa(env));
            break;
        /*
         * No V_PAGE case: nothing in user-mode raises it.  Memory faults never
         * reach the target here -- the generic code calls
         * cpu_loop_exit_sigsegv()/cpu_loop_exit_sigbus() straight from the
         * access, which delivers SIGSEGV/SIGBUS with the faulting address
         * already in si_addr.  To give those signals target-specific si_code or
         * to record except_ifa, wire TCGCPUOps::record_sigsegv/record_sigbus
         * rather than reinstating a case here.
         */
        case V_DIVIDE_ERROR:
            sigcode = TARGET_FPE_INTDIV;
            force_sig_fault(TARGET_SIGFPE, sigcode, env->pc);
            break;
        case V_FP_FAULT:
            if (env->fp_status.float_exception_flags & float_flag_invalid)
                sigcode = TARGET_FPE_FLTINV;
            else if (env->fp_status.float_exception_flags & float_flag_divbyzero)
                sigcode = TARGET_FPE_FLTDIV;
            else if (env->fp_status.float_exception_flags & float_flag_overflow)
                sigcode = TARGET_FPE_FLTOVF;
            else if (env->fp_status.float_exception_flags & float_flag_underflow)
                sigcode = TARGET_FPE_FLTUND;
            else if (env->fp_status.float_exception_flags & float_flag_inexact)
                sigcode = TARGET_FPE_FLTRES;
            else if (env->fp_status.float_exception_flags & float_flag_input_denormal_used)
                sigcode = TARGET_FPE_FLTUND;
            else
                sigcode = TARGET_FPE_FLTUNK;
            force_sig_fault(TARGET_SIGFPE, sigcode, env->pc);
            break;
        case V_BREAK:
        case EXCP_DEBUG:
        gdbstep:
            force_sig_fault(TARGET_SIGTRAP, TARGET_TRAP_BRKPT, env->pc);
            break;
        default:
            EXCP_DUMP(env, "\nqemu: unhandled CPU exception %#x - aborting\n",
                     trapnr);
            cpu_dump_state(cs, stderr, 0);
            exit(EXIT_FAILURE);
        }

        process_pending_signals(env);
    }
}

void init_main_thread(CPUState *cs, struct image_info *info)
{
    CPUTACHYUMState *env = cpu_env(cs);

    env->pc = info->entry;
    env->gpr[TACHYUM_SP_REG] = info->start_stack;
    /*
     * The register-window spill stack starts at the low end of the initial
     * thread's stack region and grows up towards SP.
     */
    env->spr[CSR_RSP] = info->stack_limit;

    env->elf_flags = info->elf_flags;
}
