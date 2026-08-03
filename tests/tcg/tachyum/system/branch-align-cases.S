/*
 * Cases and interruption handler for the indirect-branch alignment test.
 *
 * Each case aims one indirect branch at a target with a low bit set and does
 * not survive it: the branch is meant to fault, so nothing after it in the case
 * is ever reached.  The way back out is the handler, which points HIP at
 * ba_recover and returns there instead of to the branch -- resuming at the
 * branch would simply re-take the same fault forever.
 *
 * That makes the handler the only place the fault is observable, which is the
 * point of doing this in system mode at all: linux-user can only report the
 * signal, not xISR, xIFA and xIP.
 *
 * ba_recover restores the return address from ba_saved_ra, which every case
 * stashes on entry.  It has to: jsrr writes its link register before the target
 * is checked, so by the time the fault is delivered the flat-ABI r15 is the
 * jsrr's own return address rather than the caller's.  (Under -rw the register
 * stack is unwound with the faulted push, so RET recovers r15 by itself and the
 * reload is a harmless no-op.)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "abi.h"

/* xRESET.ACTION */
#define xRESET_POWER_OFF	1

/*
 * Offsets into the trap record below.  As in boot.S, the assembler cannot fold
 * a difference of two global symbols, so the handler reaches the whole record
 * through one 'la' of ba_trap_pc plus these -- keep them in step with the
 * .dword order at the bottom.
 */
#define BT_PC		0
#define BT_ISR		8
#define BT_IFA		16
#define BT_COUNT	24
#define BT_SAVE3	32
#define BT_SAVE4	40

/*
 * Beyond this many faults the run is assumed to be looping -- a handler that
 * failed to redirect HIP would otherwise re-take the same fault forever and
 * hang CI rather than fail it.  Powering off truncates the console, which the
 * .ref diff reports as a failure.
 */
#define BT_MAX_FAULTS	8

	.text

/*
 * void ba_install_handler(void) -- point HIVT at the handler below.
 *
 * boot.S installs its own handler, which records less and resumes at the
 * faulting PC.  HGCR.IVT is 0 out of reset, so every vector enters at HIVT.
 */
	.balign 16
	.globl ba_install_handler
	.type ba_install_handler, @function
ba_install_handler:
	la	r2, :xpcrel36:ba_ivt_entry
	mts	hivt, r2
	ret
	.size ba_install_handler, . - ba_install_handler

/*
 * Interruption handler.
 *
 * Runs at HYPV with the CSR loaded from HDCSR.  Only r2, r3 and r4 are used,
 * all restored.  It lives in its own 4K-aligned section because xIVT keeps only
 * the aligned bits: installed from .text it would quietly vector to __start.
 * See kernel.ld.
 */
	.section .ivt.alt, "ax"
	.balign 16
	.globl ba_ivt_entry
	.type ba_ivt_entry, @function
ba_ivt_entry:
	mtsb	htmp0, r2
	la	r2, :xpcrel36:ba_trap_pc
	stl	[r2 + BT_SAVE3], r3
	stl	[r2 + BT_SAVE4], r4

	/*
	 * The whole architectural record of the fault: the PC it was taken at,
	 * the vector/order/rwx word, and the address that was rejected.
	 */
	mfs	r3, hip
	stl	[r2 + BT_PC], r3
	mfs	r3, hisr
	stl	[r2 + BT_ISR], r3
	mfs	r3, hifa
	stl	[r2 + BT_IFA], r3

	ldl	r3, [r2 + BT_COUNT]
	add	r3, r3, 1
	stl	[r2 + BT_COUNT], r3

	/* Runaway guard -- see BT_MAX_FAULTS. */
	li	r4, BT_MAX_FAULTS
	blt	r3, r4, 1f
	li	r4, xRESET_POWER_OFF
	mtsb	kreset, r4
.balign 8
1:
	/*
	 * Resume at ba_recover rather than at the branch.  HIP's low two bits
	 * are read-only zero in hardware, which is the same 4-byte rule this
	 * test is about, so the label being group-aligned is not incidental.
	 */
	la	r3, :xpcrel36:ba_recover
	mts	hip, r3

	ldl	r4, [r2 + BT_SAVE4]
	ldl	r3, [r2 + BT_SAVE3]
	mfsb	r2, htmp0
	rfi
	.size ba_ivt_entry, . - ba_ivt_entry

	.text

/*
 * Where every case ends up, courtesy of the handler.
 */
	.balign 16
	.globl ba_recover
	.type ba_recover, @function
ba_recover:
	la	r2, :xpcrel36:ba_saved_ra
	ldl	r15, [r2]
	ret
	.size ba_recover, . - ba_recover

/*
 * void ba_case_<name>(unsigned long arg)
 *
 * Stash the return address, take the argument, and execute exactly one
 * indirect branch.  The branch is placed first in its own 16-byte group -- a
 * linking form needs the group to itself anyway, and it gives jmprel an
 * aligned pc base -- and ba_insn_<name> is the PC the fault has to report.
 *
 * That label is what the C side compares against.  A case that reported its own
 * faulting PC would agree with itself wherever the fault was actually taken.
 *
 * The mnemonic and its operands are separate parameters because gas eats the
 * space between them when a whole instruction arrives as one vararg, which
 * turns 'jmpl [r4+0]' into the unknown mnemonic 'jmpl[r4+0]'.
 */
	.macro	BA_CASE name, mnem, ops:vararg
	.balign 16
	.globl ba_case_\name
	.type ba_case_\name, @function
ba_case_\name:
	la	r2, :xpcrel36:ba_saved_ra
	stl	[r2], r15
	mov	r4, ABI_ARG0
	.balign 16
	.globl ba_insn_\name
ba_insn_\name:
	\mnem	\ops
	.balign 16
	.size ba_case_\name, . - ba_case_\name
	.endm

/* Target straight out of a register, non-linking and linking. */
	BA_CASE	jmpr,   jmpr,   r4
	BA_CASE	jsrr,   jsrr,   r4

/* Target loaded from memory: r4 points at the word holding it. */
	BA_CASE	jmpm,   jmpl,   [r4+0]

/* Target is r4 plus the address of the jmprel itself. */
	BA_CASE	jmprel, jmprel, r4

/*
 * Target is the link register.  Only the ret0 form is a case here: plain RET
 * pops the register window first when CSR.WE is set, so under -rw it branches
 * to the r15 it restored from the spill area rather than to the one written
 * here.  The linux-user test covers RET, which is where compiled code lives --
 * CSR.WE is never set there.
 *
 * r15 is loaded in the branch's own group rather than by the shared prologue,
 * so that ba_insn_ret0 still names the branch itself.
 */
	.balign 16
	.globl ba_case_ret0
	.type ba_case_ret0, @function
ba_case_ret0:
	la	r2, :xpcrel36:ba_saved_ra
	stl	[r2], r15
	mov	r4, ABI_ARG0
	mov	r15, r4
	.balign 16
	.globl ba_insn_ret0
ba_insn_ret0:
	ret0
	.balign 16
	.size ba_case_ret0, . - ba_case_ret0

/*
 * Trap record.  ba_ivt_entry addresses all of it through one 'la' of
 * ba_trap_pc plus the BT_* offsets above, so the order here is load-bearing.
 */
	.data
	.balign 8
	.globl ba_trap_pc
ba_trap_pc:
	.dword 0
	.globl ba_trap_isr
ba_trap_isr:
	.dword 0
	.globl ba_trap_ifa
ba_trap_ifa:
	.dword 0
	.globl ba_trap_count
ba_trap_count:
	.dword 0
__ba_trap_save3:
	.dword 0
__ba_trap_save4:
	.dword 0
	.globl ba_saved_ra
ba_saved_ra:
	.dword 0
