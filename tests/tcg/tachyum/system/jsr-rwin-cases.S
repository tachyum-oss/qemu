/*
 * Cases and interruption handler for the JSR register-window ordering test.
 *
 * Every case is a leaf that turns CSR.WE on, executes exactly one JSR whose
 * target comes from memory, and turns CSR.WE off again.  C code cannot host
 * this: the tests here are built for the flat ABI, so a windowed call from C
 * would forward r24..r31 into r8..r15 and the flat-compiled callee would read
 * the poison JSR leaves behind.  Windowing therefore lives entirely inside
 * these hand-written cases.
 *
 * The register contract is shared by all of them so the handler can be:
 *
 *   r15  the link register, and the one register the JSR itself writes.
 *        Seeded with a marker (or, for the *_ra cases, with the operand) so
 *        the handler can tell whether the faulting JSR wrote it.
 *   r16  a marker in the windowed range r8..r23, which the push clears.
 *   r24  a marker in the outgoing range r24..r31, which the push poisons.
 *   r6   the JSR's base operand -- deliberately misaligned, so the target
 *        load raises V_UNALGN.  MO_ALIGN on the target load is what makes a
 *        fault reachable at all with the MMU off.
 *   r4   the index operand for the [rA*8+rB] forms.
 *
 * r2, r3 and r4 are the handler's scratch and are restored; r5 and r6 are
 * scratch for the case prologue.  r15 and r16 are callee-saved in the flat C
 * ABI, so the prologue parks them and the epilogue puts them back.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "abi.h"

/* target/tachyum/cpu_registers.h */
#define xCSR_WE_BIT		8	/* FIELD(xCSR, WE) */

/* xRESET.ACTION */
#define xRESET_POWER_OFF	1

/*
 * Markers.  'li' reaches only an 18-bit signed immediate, so these are small
 * rather than the usual 0xdeadbeef-shaped constants; they only have to differ
 * from each other, from 0, and from the 0xdeadcafe the push writes.
 */
#define MARK15			0x1515
#define MARK16			0x1616
#define MARK24			0x2424
#define SLOT_POISON		0x5a5a	/* pre-fill of the spill slots */
#define JSR_IDX			3	/* jsr_table index the *_ra cases use */

/*
 * Offsets into the trap record at the bottom of this file.  As in boot.S the
 * assembler cannot fold a difference of two global symbols, so the handler
 * reaches the whole record through one 'la' of jsr_trap_pc plus these -- keep
 * them in step with the .dword order down there.
 */
#define JT_PC		0
#define JT_ISR		8
#define JT_IFA		16
#define JT_R15		24
#define JT_RSP		32
#define JT_R16		40
#define JT_R24		48
#define JT_SLOT0	56
#define JT_SLOT7	64
#define JT_COUNT	72
#define JT_SAVE3	80
#define JT_SAVE4	88
#define JT_MODE		96
#define JT_FIX		104

/* jsr_resume_mode */
#define JR_RESTART	0	/* repair the operand and retake the JSR */
#define JR_SKIP		1	/* step over the whole 16-byte JSR group */

/*
 * Beyond this many faults the run is assumed to be looping -- a case whose
 * repair does not actually clear the fault would otherwise retake it forever
 * and hang CI rather than fail it.  Powering off truncates the console, which
 * the .ref diff reports as a failure.
 */
#define JT_MAX_FAULTS	8

/* The r15 slot within a pushed window: registers r8..r23, so (15 - 8) * 8. */
#define RWIN_R15_SLOT	56

	.text

/*
 * void jsr_install_handler(void) -- point HIVT at the handler below.
 *
 * boot.S installs its own, which records less and cannot resume past a fault.
 * HGCR.IVT is 0 out of reset, so every vector enters at HIVT itself.
 */
	.balign 16
	.globl jsr_install_handler
	.type jsr_install_handler, @function
jsr_install_handler:
	la	r2, :xpcrel36:jsr_ivt_entry
	mts	hivt, r2
	ret
	.size jsr_install_handler, . - jsr_install_handler

/*
 * Interruption handler.
 *
 * The whole point is that it observes the machine at the instant of the fault,
 * before anything unwinds it: whether the JSR had already written the link
 * register, whether the window push had happened, and what effective address
 * the target load actually formed.  None of that survives to the case -- by
 * the time control is back there the JSR has either completed or been stepped
 * over.
 *
 * It lives in its own 4K-aligned section because xIVT keeps only the aligned
 * bits: installed from .text it would quietly vector to __start.  See
 * kernel.ld.
 */
	.section .ivt.alt, "ax"
	.balign 16
	.globl jsr_ivt_entry
	.type jsr_ivt_entry, @function
jsr_ivt_entry:
	mtsb	htmp0, r2
	la	r2, :xpcrel36:jsr_trap_pc
	stl	[r2 + JT_SAVE3], r3
	stl	[r2 + JT_SAVE4], r4

	/*
	 * HIP is the PC the interruption was taken at and HIFA the address the
	 * faulting access formed -- which is how the source-read order shows
	 * up: an index register read after the link write addresses through
	 * the return address instead of through the operand.
	 */
	mfs	r3, hip
	stl	[r2 + JT_PC], r3
	mfs	r3, hisr
	stl	[r2 + JT_ISR], r3
	mfs	r3, hifa
	stl	[r2 + JT_IFA], r3

	/* The interrupted context, exactly as the fault left it. */
	stl	[r2 + JT_R15], r15
	stl	[r2 + JT_R16], r16
	stl	[r2 + JT_R24], r24
	mfs	r4, rsp
	stl	[r2 + JT_RSP], r4

	/*
	 * The spill area.  CSR.RSP is restored by the rollback, so these two
	 * slots are the only trace a rolled-back push leaves behind: their
	 * stores are guest stores and nothing undoes them.  Reading them is
	 * what tells a push that happened before the target load from one that
	 * had not happened yet.
	 */
	ldl	r3, [r4]
	stl	[r2 + JT_SLOT0], r3
	ldl	r3, [r4 + RWIN_R15_SLOT]
	stl	[r2 + JT_SLOT7], r3

	ldl	r3, [r2 + JT_COUNT]
	add	r3, r3, 1
	stl	[r2 + JT_COUNT], r3

	/* Runaway guard -- see JT_MAX_FAULTS. */
	li	r4, JT_MAX_FAULTS
	blt	r3, r4, 1f
	li	r4, xRESET_POWER_OFF
	mtsb	kreset, r4
.balign 8
1:
	ldl	r3, [r2 + JT_MODE]
	li	r4, JR_SKIP
	bne	r3, r4, 2f
.balign 8
	/*
	 * Step over the whole 16-byte JSR group.  Used by the cases whose
	 * operand cannot be repaired into something that would land anywhere
	 * sane -- there the effective address recorded above is the answer and
	 * taking the branch would only add a second failure mode.
	 */
	mfs	r3, hip
	add	r3, r3, 16
	mts	hip, r3
	jmp	3f
.balign 8
2:
	/* Repair the operand so the retaken JSR completes. */
	ldl	r6, [r2 + JT_FIX]
.balign 8
3:
	ldl	r4, [r2 + JT_SAVE4]
	ldl	r3, [r2 + JT_SAVE3]
	mfsb	r2, htmp0
	rfi
	.size jsr_ivt_entry, . - jsr_ivt_entry

	.text

/*
 * The landing pad every case jumps to.  Under CSR.WE it is entered with a
 * window pushed, so it returns with RET, which pops it and branches to the
 * link register the JSR spilled -- i.e. to the case's epilogue.
 */
	.balign 16
	.globl jsr_pad
	.type jsr_pad, @function
jsr_pad:
	la	r2, :xpcrel36:jsr_pad_hits
	ldl	r3, [r2]
	add	r3, r3, 1
	stl	[r2], r3
	ret
	.size jsr_pad, . - jsr_pad

/*
 * Case prologue: park the callee-saved registers the case is about to use as
 * markers, seed the markers, and point CSR.RSP at a window spill area whose
 * two interesting slots are pre-filled with poison.
 *
 * Under the -rw ABIs the caller has already set CSR.WE and CSR.RSP (boot.S
 * does it in __start), and the area above the live CSR.RSP is free, so the
 * spill area is taken as-is; only a flat image has to point CSR.RSP anywhere.
 */
	.macro	JSR_PROLOGUE name
	.balign 16
	.globl jsr_case_\name
	.type jsr_case_\name, @function
jsr_case_\name:
	la	r5, :xpcrel36:jsr_saved_ra
	stl	[r5], r15
	stl	[r5 + 8], r16

	li	r15, MARK15
	li	r16, MARK16
	li	r24, MARK24

#ifndef ABI_RW
	la	r5, :xpcrel36:__rwin_base
	mts	rsp, r5
#endif
	mfs	r5, rsp
	la	r6, :xpcrel36:jsr_rsp_before
	stl	[r6], r5
	li	r6, SLOT_POISON
	stl	[r5], r6
	stl	[r5 + RWIN_R15_SLOT], r6
	.endm

/*
 * Turn windowing on.  MTS ends the translation block, so the JSR below is
 * translated with the window enable already set -- translate.c decides once
 * per block whether a JSR pushes at all.
 */
	.macro	JSR_ARM
#ifndef ABI_RW
	mfs	r5, csr
	bis	r5, r5, xCSR_WE_BIT
	mts	csr, r5
#endif
	.endm

/*
 * Case epilogue.  Control reaches it either from the pad's RET or from the
 * handler stepping over the group, so it must not assume either.
 *
 * The case's own return address did not survive: the JSR overwrote r15 with
 * its own link value before the push spilled it.  Hence the parking above.
 */
	.macro	JSR_EPILOGUE name
#ifndef ABI_RW
	mfs	r5, csr
	bic	r5, r5, xCSR_WE_BIT
	mts	csr, r5
#endif
	la	r5, :xpcrel36:jsr_saved_ra
	ldl	r16, [r5 + 8]
	ldl	r15, [r5]
	ret
	.size jsr_case_\name, . - jsr_case_\name
	.endm

/*
 * void jsr_case_jsrm(void) -- 'jsrl [rB+off]', the push-before-target group.
 * void jsr_case_jsrlr(void) -- 'jsrl [rA*8+rB]', the push-after-target group.
 *
 * Same shape, one opcode from each of the two orders the skeleton used to
 * distinguish.  The base operand is jsr_target with the low bit set, so the
 * 8-byte target load is misaligned and faults; the handler puts the aligned
 * address back and the JSR is retaken, which is what proves it was restartable
 * in the first place.
 */
	JSR_PROLOGUE jsrm
	la	r6, :xpcrel36:jsr_target
	add	r6, r6, 1
	JSR_ARM
	.balign 16
	.globl jsr_insn_jsrm
jsr_insn_jsrm:
	jsrl	[r6+0]
	nop
	nop
	nop
	.balign 16
	JSR_EPILOGUE jsrm

	JSR_PROLOGUE jsrlr
	li	r4, 0
	la	r6, :xpcrel36:jsr_target
	add	r6, r6, 1
	JSR_ARM
	.balign 16
	.globl jsr_insn_jsrlr
jsr_insn_jsrlr:
	jsrl	[r4*8+r6]
	nop
	nop
	nop
	.balign 16
	JSR_EPILOGUE jsrlr

/*
 * void jsr_case_jsrlr_ra(void) -- 'jsrl [r15*8+rB]', the source-read order.
 *
 * The index register is the link register, so the effective address says
 * outright which of the two the JSR did first: reading r15 before writing it
 * addresses jsr_table[JSR_IDX], reading it afterwards addresses through the
 * return address instead.  The base carries the low bit so the load faults
 * either way and HIFA can be read out; the handler steps over the group
 * rather than retaking it, since only one of the two addresses leads anywhere.
 *
 * void jsr_case_jsrm_ra(void) -- 'jsrl [r15+off]', the same question for the
 * other group, which has always read its sources first.  No fault: a base
 * taken from r15 before the link write is simply jsr_target, and the case
 * lands on the pad.
 */
	JSR_PROLOGUE jsrlr_ra
	li	r15, JSR_IDX
	la	r6, :xpcrel36:jsr_table
	add	r6, r6, 1
	JSR_ARM
	.balign 16
	.globl jsr_insn_jsrlr_ra
jsr_insn_jsrlr_ra:
	jsrl	[r15*8+r6]
	nop
	nop
	nop
	.balign 16
	JSR_EPILOGUE jsrlr_ra

	JSR_PROLOGUE jsrm_ra
	la	r15, :xpcrel36:jsr_target
	JSR_ARM
	.balign 16
	.globl jsr_insn_jsrm_ra
jsr_insn_jsrm_ra:
	jsrl	[r15+0]
	nop
	nop
	nop
	.balign 16
	JSR_EPILOGUE jsrm_ra

/*
 * Trap record.  jsr_ivt_entry addresses all of it through one 'la' of
 * jsr_trap_pc plus the JT_* offsets above, so the order here is load-bearing.
 */
	.data
	.balign 8
	.globl jsr_trap_pc
jsr_trap_pc:
	.dword 0
	.globl jsr_trap_isr
jsr_trap_isr:
	.dword 0
	.globl jsr_trap_ifa
jsr_trap_ifa:
	.dword 0
	.globl jsr_trap_r15
jsr_trap_r15:
	.dword 0
	.globl jsr_trap_rsp
jsr_trap_rsp:
	.dword 0
	.globl jsr_trap_r16
jsr_trap_r16:
	.dword 0
	.globl jsr_trap_r24
jsr_trap_r24:
	.dword 0
	.globl jsr_trap_slot0
jsr_trap_slot0:
	.dword 0
	.globl jsr_trap_slot7
jsr_trap_slot7:
	.dword 0
	.globl jsr_trap_count
jsr_trap_count:
	.dword 0
__jsr_trap_save3:
	.dword 0
__jsr_trap_save4:
	.dword 0
	.globl jsr_resume_mode
jsr_resume_mode:
	.dword 0
	.globl jsr_fix_r6
jsr_fix_r6:
	.dword 0

/* Not part of the record above -- the cases reach these by name. */
	.balign 8
jsr_saved_ra:
	.dword 0
	.dword 0			/* r16 */
	.globl jsr_rsp_before
jsr_rsp_before:
	.dword 0
	.globl jsr_pad_hits
jsr_pad_hits:
	.dword 0

/* The indirect targets themselves, filled in by the C side. */
	.globl jsr_target
jsr_target:
	.dword 0
	.globl jsr_table
jsr_table:
	.dword 0
	.dword 0
	.dword 0
	.dword 0
