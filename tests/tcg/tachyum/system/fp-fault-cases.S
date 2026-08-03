/*
 * Cases and interruption handler for the FP fault test.
 *
 * The point of this file is that the handler observes machine state *at the
 * moment of the fault*, before anything unwinds it.  An FP exception is a
 * fault, not a trap: the faulting instruction does not complete, so its
 * destination register must still hold what it held before, and the reported
 * PC must be the instruction itself so that it can be restarted.  Neither is
 * observable after the fact -- once control returns to the case, the restarted
 * instruction has written the destination for real -- so the handler snapshots
 * the destination register and the FP status before it does anything else.
 *
 * Resumption is by disarming the trap enables and returning to the same PC.
 * That is what makes the restart itself part of the test: if the reported PC
 * were the instruction after the faulting one (or anywhere else), the case
 * would either skip its own instruction or die, rather than complete.
 *
 * Every case uses the same registers so the handler can be shared:
 *
 *   v1   destination, preloaded with the sentinel -- what the handler checks
 *   v2   first source, loaded from fp_a
 *   v3   second source, loaded from fp_b
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "abi.h"

/* xRESET.ACTION */
#define xRESET_POWER_OFF	1

/* FCSR trap-enable bit numbers -- FIELD(FCSR, {VE,DE,ZE,OE,UE,IE}). */
#define FCSR_VE_BIT		0
#define FCSR_IE_BIT		5

/*
 * Offsets into the trap record below.  As in boot.S, the assembler cannot fold
 * a difference of two global symbols, so the handler reaches the whole record
 * through one 'la' of fp_trap_pc plus these -- keep them in step with the
 * .dword order at the bottom.
 */
#define FT_PC		0
#define FT_ISR		8
#define FT_ESR		16
#define FT_FCSR		24
#define FT_COUNT	32
#define FT_SAVE3	40
#define FT_SAVE4	48
#define FT_PD_LO	56
#define FT_PD_HI	64

/*
 * Beyond this many faults the run is assumed to be looping -- a handler that
 * fails to disarm the enables would otherwise re-take the same fault forever
 * and hang CI rather than fail it.  Powering off truncates the console, which
 * the .ref diff reports as a failure.
 */
#define FT_MAX_FAULTS	8

	.text

/*
 * void fp_install_handler(void) -- point HIVT at the handler below.
 *
 * boot.S installs its own handler, which records less and does not disarm the
 * FP enables; this replaces it for the duration of the test.  HGCR.IVT is 0
 * out of reset, so every vector enters at HIVT itself.
 */
	.balign 16
	.globl fp_install_handler
	.type fp_install_handler, @function
fp_install_handler:
	la	r2, :xpcrel36:fp_ivt_entry
	mts	hivt, r2
	ret
	.size fp_install_handler, . - fp_install_handler

/*
 * Interruption handler.
 *
 * Runs at HYPV with the CSR loaded from HDCSR.  Only r2, r3 and r4 are used,
 * all restored, and the vector registers are read but never written, so the
 * interrupted context is left exactly as the fault found it.
 *
 * It lives in its own 4K-aligned section because xIVT keeps only the aligned
 * bits: installed from .text it would quietly vector to __start.  See
 * kernel.ld.
 */
	.section .ivt.alt, "ax"
	.balign 16
	.globl fp_ivt_entry
	.type fp_ivt_entry, @function
fp_ivt_entry:
	mtsb	htmp0, r2
	la	r2, :xpcrel36:fp_trap_pc
	stl	[r2 + FT_SAVE3], r3
	stl	[r2 + FT_SAVE4], r4

	/*
	 * Record the fault before touching anything that could change it.
	 * HIP is the PC the interruption was taken at; FCSR is read here, ahead
	 * of the disarm below, because the sticky flags it carries at this
	 * instant are half of what the test is checking.
	 */
	mfs	r3, hip
	stl	[r2 + FT_PC], r3
	mfs	r3, hisr
	stl	[r2 + FT_ISR], r3
	mfs	r3, hesr
	stl	[r2 + FT_ESR], r3
	mfs	r3, fcsr
	stl	[r2 + FT_FCSR], r3

	ldl	r3, [r2 + FT_COUNT]
	add	r3, r3, 1
	stl	[r2 + FT_COUNT], r3

	/* Runaway guard -- see FT_MAX_FAULTS. */
	li	r4, FT_MAX_FAULTS
	blt	r3, r4, 1f
	li	r4, xRESET_POWER_OFF
	mtsb	kreset, r4
.balign 8
1:
	/* The destination registers, as the fault left them. */
	la	r4, :xpcrel36:fp_trap_vd
	vst	[r4], p0, b1

	/*
	 * p2 for the predicate-producing compares.  A predicate has no store
	 * of its own, so it comes out a word at a time through PXTR.
	 */
	pxtr	r4, p2, 0
	stl	[r2 + FT_PD_LO], r4
	pxtr	r4, p2, 1
	stl	[r2 + FT_PD_HI], r4

	/*
	 * Disarm every FP trap enable so the restarted instruction completes.
	 * Read-modify-write keeps the sticky flags, which the case checks
	 * afterwards; FCSR's enables are a contiguous VE..IE run.
	 */
	mfs	r3, fcsr
	bic	r3, r3, FCSR_VE_BIT
	bic	r3, r3, FCSR_VE_BIT + 1
	bic	r3, r3, FCSR_VE_BIT + 2
	bic	r3, r3, FCSR_VE_BIT + 3
	bic	r3, r3, FCSR_VE_BIT + 4
	bic	r3, r3, FCSR_IE_BIT
	mts	fcsr, r3

	ldl	r4, [r2 + FT_SAVE4]
	ldl	r3, [r2 + FT_SAVE3]
	mfsb	r2, htmp0
	rfi
	.size fp_ivt_entry, . - fp_ivt_entry

	.text

/*
 * void fp_case_<name>(unsigned long fcsr)
 *
 * Seed the destination with the sentinel, load the operands, arm FCSR, and
 * execute exactly one FP instruction.  MTS ends the translation block, so the
 * instruction under test always starts a fresh one.
 *
 * fp_insn_<name> is the address the fault has to report.  It is a label here
 * rather than something the case computes for itself: a case that reported its
 * own faulting PC would agree with itself wherever the fault was actually
 * taken.
 */
	.macro	FP_CASE name, insn:vararg
	.balign 16
	.globl fp_case_\name
	.type fp_case_\name, @function
fp_case_\name:
	la	r2, :xpcrel36:fp_sentinel
	vld	b1, p0, [r2]
	la	r2, :xpcrel36:fp_a
	vld	b2, p0, [r2]
	la	r2, :xpcrel36:fp_b
	vld	b3, p0, [r2]
	mts	fcsr, ABI_ARG0
	.balign 16
	.globl fp_insn_\name
fp_insn_\name:
	\insn
	la	r2, :xpcrel36:fp_result
	vst	[r2], p0, b1
	ret
	.size fp_case_\name, . - fp_case_\name
	.endm

/*
 * Vector cases.  These are the ones #432 is about: the helper writes
 * env->vfpr[dst] lane by lane and only then considers the exception, so at
 * fault time the destination already holds results.
 */
	FP_CASE	vdiv_inv,  vdiv f1, p0, f2, f3
	FP_CASE	vdiv_dz,   vdiv f1, p0, f2, f3
	FP_CASE	vsqrt_inv, vsqrt f1, p0, f2
	FP_CASE	vmul_inv,  vmul f1, p0, f2, f3

/*
 * Scalar case.  The scalar helpers return a value that generated code stores
 * after the call, so a fault -- which never returns -- already leaves the
 * destination alone.  Included as a regression guard: whatever #432 does to
 * the vector path must not cost the scalar path the property it already has.
 */
	FP_CASE	fdiv_inv,  fdiv f1, f2, f3

/*
 * Scalar/vector pairs for the two ops whose scalar helper used to answer its
 * NaN and infinity arms with a bare return, ahead of CHECK() (issue #431).
 * fadif and fasum are the same operation at element 0 as vadif and vasum, so
 * each pair has to fault identically; before the fold only the vector half of
 * each did.  Both arms of the longhand are covered: an sNaN operand, and the
 * infinities that cancel -- opposite signs for fasum, which sums rather than
 * differences.
 */
	FP_CASE	fadif_snan, fadif f1, f2, f3
	FP_CASE	vadif_snan, vadif f1, p0, f2, f3
	FP_CASE	fadif_inf,  fadif f1, f2, f3
	FP_CASE	vadif_inf,  vadif f1, p0, f2, f3
	FP_CASE	fasum_snan, fasum f1, f2, f3
	FP_CASE	vasum_snan, vasum f1, p0, f2, f3
	FP_CASE	fasum_inf,  fasum f1, f2, f3
	FP_CASE	vasum_inf,  vasum f1, p0, f2, f3

/*
 * void fp_pcase_<name>(unsigned long fcsr)
 *
 * The predicate-destination variant, for the compares of issue #433.  Same
 * shape as FP_CASE, but the sentinel goes into p2 rather than v1 and the
 * result comes back out through PXTR -- a predicate register is not something
 * VST can write.
 *
 * These faulted nowhere at all before #433: the predicate-producing compares
 * share their bodies with the integer compares and so never called
 * maybe_raise_fpe().
 */
	.macro	FP_PCASE name, insn:vararg
	.balign 16
	.globl fp_case_\name
	.type fp_case_\name, @function
fp_case_\name:
	la	r2, :xpcrel36:fp_pd_seed
	ldl	r3, [r2]
	pins	p2, r3, 0
	ldl	r3, [r2 + 8]
	pins	p2, r3, 1
	la	r2, :xpcrel36:fp_a
	vld	b2, p0, [r2]
	la	r2, :xpcrel36:fp_b
	vld	b3, p0, [r2]
	mts	fcsr, ABI_ARG0
	.balign 16
	.globl fp_insn_\name
fp_insn_\name:
	\insn
	la	r2, :xpcrel36:fp_pd_result
	pxtr	r3, p2, 0
	stl	[r2], r3
	pxtr	r3, p2, 1
	stl	[r2 + 8], r3
	ret
	.size fp_case_\name, . - fp_case_\name
	.endm

/*
 * A signaling NaN operand, so the case does not depend on whether the plain
 * 'vlt' mnemonic selects the signaling or the quiet comparison -- an sNaN
 * raises invalid in both.
 */
	FP_PCASE vlt_inv,  vlt p2, p0, f2, f3

/*
 * Trap record.  fp_ivt_entry addresses all of it through one 'la' of
 * fp_trap_pc plus the FT_* offsets above, so the order here is load-bearing.
 */
	.data
	.balign 8
	.globl fp_trap_pc
fp_trap_pc:
	.dword 0
	.globl fp_trap_isr
fp_trap_isr:
	.dword 0
	.globl fp_trap_esr
fp_trap_esr:
	.dword 0
	.globl fp_trap_fcsr
fp_trap_fcsr:
	.dword 0
	.globl fp_trap_count
fp_trap_count:
	.dword 0
__fp_trap_save3:
	.dword 0
__fp_trap_save4:
	.dword 0
	.globl fp_trap_pd_lo
fp_trap_pd_lo:
	.dword 0
	.globl fp_trap_pd_hi
fp_trap_pd_hi:
	.dword 0
