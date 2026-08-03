/*
 * Cases and interruption handler for the memory-fault order test.
 *
 * Every case is the same shape: take an address in the argument register, and
 * execute exactly one memory access against it, alone in its own 16-byte group
 * so the handler can step over it by advancing xIP a group.  The address is
 * the only thing that varies, which is the point -- the same instruction has
 * to report a different fault depending on which address it is handed.
 *
 * The register contract:
 *
 *   r2  the address under test, copied out of the argument register.
 *   r3  the store data, and the handler's first scratch.
 *   r4  the load destination, and the handler's second scratch.
 *
 * r3 and r4 are saved and restored by the handler, so a case may hold nothing
 * across the access.  r2 goes through htmp0 the same way boot.S does.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "abi.h"

/* xRESET.ACTION */
#define xRESET_POWER_OFF	1

/* Store data.  'li' reaches an 18-bit signed immediate; any value will do. */
#define ST_VALUE		0x1234

/*
 * Offsets into the trap record at the bottom of this file.  As in boot.S the
 * assembler cannot fold a difference of two global symbols, so the handler
 * reaches the whole record through one 'la' of fo_trap_pc plus these -- keep
 * them in step with the .dword order down there.
 */
#define FO_PC		0
#define FO_ISR		8
#define FO_IFA		16
#define FO_COUNT	24
#define FO_SAVE3	32
#define FO_SAVE4	40

/*
 * Beyond this many faults in one run the handler is assumed to be looping --
 * a case whose skip did not actually clear the fault would otherwise retake it
 * forever and hang CI rather than fail it.  Powering off truncates the
 * console, which the .ref diff reports as a failure.
 */
#define FO_MAX_FAULTS	32

/* Instruction groups are 16 bytes, and each case's access has one to itself. */
#define GROUP_BYTES	16

	.text

/*
 * void fo_install_handler(void) -- point HIVT at the handler below.
 *
 * boot.S installs its own, which cannot resume past a fault.  HGCR.IVT is 0
 * out of reset, so every vector enters at HIVT itself.
 */
	.balign 16
	.globl fo_install_handler
	.type fo_install_handler, @function
fo_install_handler:
	la	r2, :xpcrel36:fo_ivt_entry
	mts	hivt, r2
	ret
	.size fo_install_handler, . - fo_install_handler

/*
 * Interruption handler.  Records what the fault reported and steps over the
 * access that caused it.
 *
 * Stepping rather than restarting is what lets a case fault at all: every
 * fault here is a property of the address, and nothing the handler could
 * repair would leave the case's own address under test intact.
 *
 * It lives in its own 4K-aligned section because xIVT keeps only the aligned
 * bits: installed from .text it would quietly vector to __start.  See
 * kernel.ld.
 */
	.section .ivt.alt, "ax"
	.balign 16
	.globl fo_ivt_entry
	.type fo_ivt_entry, @function
fo_ivt_entry:
	mtsb	htmp0, r2
	la	r2, :xpcrel36:fo_trap_pc
	stl	[r2 + FO_SAVE3], r3
	stl	[r2 + FO_SAVE4], r4

	/*
	 * HIP is the PC the interruption was taken at, HISR the vector and
	 * order plus the R/W/X bits, and HIFA the address the faulting access
	 * formed.  The whole verdict is in those three.
	 */
	mfs	r3, hip
	stl	[r2 + FO_PC], r3
	mfs	r3, hisr
	stl	[r2 + FO_ISR], r3
	mfs	r3, hifa
	stl	[r2 + FO_IFA], r3

	ldl	r3, [r2 + FO_COUNT]
	add	r3, r3, 1
	stl	[r2 + FO_COUNT], r3

	/* Runaway guard -- see FO_MAX_FAULTS. */
	li	r4, FO_MAX_FAULTS
	blt	r3, r4, 1f
	li	r4, xRESET_POWER_OFF
	mtsb	kreset, r4
.balign 8
1:
	mfs	r3, hip
	add	r3, r3, GROUP_BYTES
	mts	hip, r3

	ldl	r4, [r2 + FO_SAVE4]
	ldl	r3, [r2 + FO_SAVE3]
	mfsb	r2, htmp0
	rfi
	.size fo_ivt_entry, . - fo_ivt_entry

	.text

/*
 * void fo_case_<name>(unsigned long addr) -- run one access against addr.
 *
 * The access sits alone in a 16-byte group so that advancing xIP by one group
 * steps over it and nothing else.
 */
	.macro	FO_CASE name, mnem, ops:vararg
	.balign 16
	.globl fo_case_\name
	.type fo_case_\name, @function
fo_case_\name:
	add	r2, ABI_ARG0, 0
	li	r3, ST_VALUE
	.balign 16
	.globl fo_insn_\name
fo_insn_\name:
	\mnem	\ops
	.balign 16
	ret
	.size fo_case_\name, . - fo_case_\name
	.endm

/*
 * An 8-byte load and an 8-byte store.  Both carry the ISA's natural-alignment
 * requirement (TACHYUM_MEMOP_U64 = MO_UQ | MO_ALIGN in tachyum-memop.h), which
 * is what makes the alignment arm of tachyum_cpu_tlb_fill_align() reachable.
 */
	FO_CASE ld, ldl, r4, [r2]
	FO_CASE st, stl, [r2], r3

/*
 * Trap record.  fo_ivt_entry addresses all of it through one 'la' of
 * fo_trap_pc plus the FO_* offsets above, so the order here is load-bearing.
 */
	.data
	.balign 8
	.globl fo_trap_pc
fo_trap_pc:
	.dword 0
	.globl fo_trap_isr
fo_trap_isr:
	.dword 0
	.globl fo_trap_ifa
fo_trap_ifa:
	.dword 0
	.globl fo_trap_count
fo_trap_count:
	.dword 0
__fo_trap_save3:
	.dword 0
__fo_trap_save4:
	.dword 0
