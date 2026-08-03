/*
 * safe-syscall.inc.S : host-specific assembly fragment
 * to handle signals occurring at the same time as system calls.
 * This is intended to be included by linux-user/safe-syscall.S
 *
 * Written by Matus Kysel <mkysel@tachyum.com>
 * Copyright (C) 2020 Tachyum, Inc.
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

	.global safe_syscall_base
	.global safe_syscall_start
	.global safe_syscall_end
	.type	safe_syscall_base, @function
	.type	safe_syscall_start, @function
	.type	safe_syscall_end, @function
	.align 4
	/*
	 * This is the entry point for making a system call. The calling
	 * convention here is that of a C varargs function with the
	 * first argument an 'int *' to the signal_pending flag, the
	 * second one the system call number (as a 'long'), and all further
	 * arguments being syscall arguments (also 'long').
	 * We return a long which is the syscall's return value, which
	 * may be negative-errno on failure. Conversion to the
	 * -1-and-errno-set convention is done by the calling wrapper.
	 */
safe_syscall_base:
	.cfi_startproc
	/*
	 * The syscall calling convention is nearly the same as C:
	 * we enter with arg0 == *signal_pending
	 *               arg1 == syscall number
	 *               arg2 ... arg7 == syscall arguments
	 *               and return the result in arg0
	 * and the syscall instruction needs
	 *               arg7 == syscall number
	 *               arg0 ... arg5 == syscall arguments
	 *               and returns the result in arg0
	 * Shuffle everything around appropriately.
	 */
	mov	r2, r24		/* signal_pending pointer */
	mov	r3, r25		/* syscall number */
	mov	r24, r26	/* syscall arguments */
	mov	r25, r27
	mov	r26, r28
	mov	r27, r29
	mov	r28, r30
	mov	r29, r31
	mov	r31, r3

	/*
	 * This next sequence of code works in conjunction with the
	 * rewind_if_safe_syscall_function(). If a signal is taken
	 * and the interrupted PC is anywhere between 'safe_syscall_start'
	 * and 'safe_syscall_end' then we rewind it to 'safe_syscall_start'.
	 * The code sequence must therefore be able to cope with this, and
	 * the syscall instruction must be the final one in the sequence.
	 */
safe_syscall_start:
	/* If signal_pending is non-zero, don't do the call */
	ldw	r3, [r2]
	bne	w3, 0, 0f
	kcall

safe_syscall_end:
	/* code path for having successfully executed the syscall */
	ret

.align 4
0:
	/* code path when we didn't execute the syscall */
	li	r24, QEMU_ERESTARTSYS
	ret
	.cfi_endproc

	.size	safe_syscall_base, .-safe_syscall_base

