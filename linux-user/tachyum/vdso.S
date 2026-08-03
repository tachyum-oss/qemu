/*
 * Tachyum linux replacement vdso.
 *
 * The syscall stubs and the exported symbol set mirror the kernel's
 * arch/tachyum/kernel/vdso.  Everything here is flat-ABI: the syscall
 * argument registers SYSA0-SYSA5 (r24-r29) and the syscall/function
 * return register (r24) coincide with the flat calling convention, so
 * each stub is a plain syscall pass-through.  Register-window guests
 * do not get this vdso at all -- see vdso_image_info() in elfload.c.
 *
 * Copyright (c) 2026 Tachyum, Inc.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <asm/unistd.h>
#include "vdso-asmoffset.h"

	.text

.macro	endf name
	.globl	\name
	.type	\name, @function
	.size	\name, . - \name
.endm

.macro	raw_syscall nr
	li	r31, \nr
	kcall
.endm

.macro	vdso_syscall name, nr
	.balign	16
\name:
	raw_syscall \nr
	ret
endf	\name
.endm

	.cfi_startproc

vdso_syscall __vdso_gettimeofday, __NR_gettimeofday
vdso_syscall __vdso_clock_gettime, __NR_clock_gettime
vdso_syscall __vdso_clock_getres, __NR_clock_getres
vdso_syscall __vdso_getcpu, __NR_getcpu

	.cfi_endproc

/*
 * The rt_sigreturn trampoline.  The two instructions assemble to the
 * same bytes glibc's sigrestorer.S and signal.c's install_sigtramp()
 * emit (0x387c008b, 0x000000d0), which is the pattern libgcc's
 * tachyum_fallback_frame_state() recognizes.
 *
 * Unlike the fallback (which only fires when no FDE covers the pc), the
 * unwind info here is found first, so it must describe the signal frame
 * fully.  The layout below mirrors libgcc's fallback and signal.c's
 * struct target_rt_sigframe: on entry sp points at the sigframe, and the
 * mcontext within it holds gprs at +0, pc at +0x100, the vector file at
 * +0x120 (fixed 1024-bit slots) and the predicate file at +0x1140.
 *
 * DWARF register numbers (gcc config/tachyum/tachyum.h): r0-r31 = 0-31
 * with r0 = sp, v0-v31 = 32-63, p0-p7 = 64-71, and the alternative
 * return column for signal frames (the interrupted pc) is 76
 * (DWARF_ALT_FRAME_RETURN_COLUMN = FIRST_PSEUDO_REGISTER).
 *
 * The unwind info starts one instruction group before the trampoline,
 * because the unwinder will assume we are returning after a call site.
 */

	.cfi_startproc simple
	.cfi_signal_frame

	.cfi_def_cfa	0, offsetof_uc_mcontext		/* sp + off = &mcontext */

	.cfi_return_column 76
	.cfi_offset	76, offsetof_mc_pc		/* pc */

	.cfi_offset	0, 0 * 8			/* r0 (sp) */
	.cfi_offset	1, 1 * 8
	.cfi_offset	2, 2 * 8
	.cfi_offset	3, 3 * 8
	.cfi_offset	4, 4 * 8
	.cfi_offset	5, 5 * 8
	.cfi_offset	6, 6 * 8
	.cfi_offset	7, 7 * 8
	.cfi_offset	8, 8 * 8
	.cfi_offset	9, 9 * 8
	.cfi_offset	10, 10 * 8
	.cfi_offset	11, 11 * 8
	.cfi_offset	12, 12 * 8
	.cfi_offset	13, 13 * 8
	.cfi_offset	14, 14 * 8
	.cfi_offset	15, 15 * 8			/* r15 (ra) */
	.cfi_offset	16, 16 * 8
	.cfi_offset	17, 17 * 8
	.cfi_offset	18, 18 * 8
	.cfi_offset	19, 19 * 8
	.cfi_offset	20, 20 * 8
	.cfi_offset	21, 21 * 8
	.cfi_offset	22, 22 * 8
	.cfi_offset	23, 23 * 8
	.cfi_offset	24, 24 * 8
	.cfi_offset	25, 25 * 8
	.cfi_offset	26, 26 * 8
	.cfi_offset	27, 27 * 8
	.cfi_offset	28, 28 * 8
	.cfi_offset	29, 29 * 8
	.cfi_offset	30, 30 * 8
	.cfi_offset	31, 31 * 8			/* r31 */

	.cfi_offset	32, offsetof_mc_vfpr + 0 * sizeof_vreg	/* v0 */
	.cfi_offset	33, offsetof_mc_vfpr + 1 * sizeof_vreg
	.cfi_offset	34, offsetof_mc_vfpr + 2 * sizeof_vreg
	.cfi_offset	35, offsetof_mc_vfpr + 3 * sizeof_vreg
	.cfi_offset	36, offsetof_mc_vfpr + 4 * sizeof_vreg
	.cfi_offset	37, offsetof_mc_vfpr + 5 * sizeof_vreg
	.cfi_offset	38, offsetof_mc_vfpr + 6 * sizeof_vreg
	.cfi_offset	39, offsetof_mc_vfpr + 7 * sizeof_vreg
	.cfi_offset	40, offsetof_mc_vfpr + 8 * sizeof_vreg
	.cfi_offset	41, offsetof_mc_vfpr + 9 * sizeof_vreg
	.cfi_offset	42, offsetof_mc_vfpr + 10 * sizeof_vreg
	.cfi_offset	43, offsetof_mc_vfpr + 11 * sizeof_vreg
	.cfi_offset	44, offsetof_mc_vfpr + 12 * sizeof_vreg
	.cfi_offset	45, offsetof_mc_vfpr + 13 * sizeof_vreg
	.cfi_offset	46, offsetof_mc_vfpr + 14 * sizeof_vreg
	.cfi_offset	47, offsetof_mc_vfpr + 15 * sizeof_vreg
	.cfi_offset	48, offsetof_mc_vfpr + 16 * sizeof_vreg
	.cfi_offset	49, offsetof_mc_vfpr + 17 * sizeof_vreg
	.cfi_offset	50, offsetof_mc_vfpr + 18 * sizeof_vreg
	.cfi_offset	51, offsetof_mc_vfpr + 19 * sizeof_vreg
	.cfi_offset	52, offsetof_mc_vfpr + 20 * sizeof_vreg
	.cfi_offset	53, offsetof_mc_vfpr + 21 * sizeof_vreg
	.cfi_offset	54, offsetof_mc_vfpr + 22 * sizeof_vreg
	.cfi_offset	55, offsetof_mc_vfpr + 23 * sizeof_vreg
	.cfi_offset	56, offsetof_mc_vfpr + 24 * sizeof_vreg
	.cfi_offset	57, offsetof_mc_vfpr + 25 * sizeof_vreg
	.cfi_offset	58, offsetof_mc_vfpr + 26 * sizeof_vreg
	.cfi_offset	59, offsetof_mc_vfpr + 27 * sizeof_vreg
	.cfi_offset	60, offsetof_mc_vfpr + 28 * sizeof_vreg
	.cfi_offset	61, offsetof_mc_vfpr + 29 * sizeof_vreg
	.cfi_offset	62, offsetof_mc_vfpr + 30 * sizeof_vreg
	.cfi_offset	63, offsetof_mc_vfpr + 31 * sizeof_vreg	/* v31 */

	/* p0 is hardwired all-true and its mcontext slot is padding. */
	.cfi_offset	65, offsetof_mc_predicate + 1 * sizeof_predreg	/* p1 */
	.cfi_offset	66, offsetof_mc_predicate + 2 * sizeof_predreg
	.cfi_offset	67, offsetof_mc_predicate + 3 * sizeof_predreg
	.cfi_offset	68, offsetof_mc_predicate + 4 * sizeof_predreg
	.cfi_offset	69, offsetof_mc_predicate + 5 * sizeof_predreg
	.cfi_offset	70, offsetof_mc_predicate + 6 * sizeof_predreg
	.cfi_offset	71, offsetof_mc_predicate + 7 * sizeof_predreg	/* p7 */

	.balign	16
	nop
	nop
	nop
	nop

__vdso_rt_sigreturn:
sigreturn_region_start:
	raw_syscall __NR_rt_sigreturn
sigreturn_region_end:
endf	__vdso_rt_sigreturn

	.cfi_endproc
