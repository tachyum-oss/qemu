/*
 * Architected single-step (CSR.SS) over the register-indirect branches.
 *
 * Each case arms single-step and then executes exactly one branch.  Arming is
 * an MTS, which always ends the translation block, so the branch starts a
 * fresh block that the translator sizes to a single instruction -- exactly one
 * V_SSTEP trap fires, and it fires for the branch.  The handler in boot.S
 * records HIP and resumes with single-step off, so control lands on the branch
 * target with the trapped PC recorded in ss_trap_pc.
 *
 * The address each branch was supposed to reach is a global symbol here, and
 * the C side compares ss_trap_pc against it.  A case must not report its own
 * target: the code at a landing site would then name whichever site control
 * actually reached, so a branch that went somewhere else entirely still agrees
 * with itself.  That is not hypothetical -- it hid a real RET0 defect (#429)
 * behind a passing run.
 *
 * Calling-branch cases go through a leaf that returns, rather than falling
 * through a label of their own.  Under the -rw ABIs a JSR pushes the caller's
 * register window onto CSR.RSP and a RET pops it, so a case that jumped over
 * its own JSR's return point would leave that window on the stack forever --
 * and would take its final RET's target from the stale window rather than from
 * r15.  Landing on a leaf that immediately returns keeps every push matched
 * with a pop, which is correct under both ABIs.  RET0 needs none of that: it
 * branches to r15 and leaves the register stack alone (#429).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define xCSR_SS_BIT	6

/*
 * Arm architected single-step for the very next instruction.  This must be
 * the last thing before the branch under test.
 */
	.macro	ARM_SS
	mfs	r2, csr
	bis	r2, r2, xCSR_SS_BIT
	mts	csr, r2
	.endm

	.text

/*
 * jsrr rA -- call through a register.
 */
	.balign 16
	.globl ss_case_jsrr
	.type ss_case_jsrr, @function
ss_case_jsrr:
	mov	r5, r15			/* jsr* clobbers the return address */
	la	r3, :xpcrel36:ss_jsrr_leaf
	ARM_SS
	jsrr	r3
.balign 16
	mov	r15, r5
	ret
	.size ss_case_jsrr, . - ss_case_jsrr

	.balign 16
	.globl ss_jsrr_leaf
	.type ss_jsrr_leaf, @function
ss_jsrr_leaf:
	ret
	.size ss_jsrr_leaf, . - ss_jsrr_leaf

/*
 * jsrl [rA + ofs] -- call through a memory location.
 */
	.balign 16
	.globl ss_case_jsrm
	.type ss_case_jsrm, @function
ss_case_jsrm:
	mov	r5, r15
	la	r3, :xpcrel36:ss_branch_table
	ARM_SS
	jsrl	[r3 + 8]
.balign 16
	mov	r15, r5
	ret
	.size ss_case_jsrm, . - ss_case_jsrm

	.balign 16
	.globl ss_jsrm_leaf
	.type ss_jsrm_leaf, @function
ss_jsrm_leaf:
	ret
	.size ss_jsrm_leaf, . - ss_jsrm_leaf

/*
 * jsrl [rA*8 + ofs] -- call through a scaled table index.  The scale is
 * implicit in the encoding, so rA holds the table address shifted down by 3
 * and the offset picks the entry.
 */
	.balign 16
	.globl ss_case_jsrxi
	.type ss_case_jsrxi, @function
ss_case_jsrxi:
	mov	r5, r15
	la	r3, :xpcrel36:ss_branch_table
	shr	r3, r3, 3
	ARM_SS
	jsrl	[r3*8 + 16]
.balign 16
	mov	r15, r5
	ret
	.size ss_case_jsrxi, . - ss_case_jsrxi

	.balign 16
	.globl ss_jsrxi_leaf
	.type ss_jsrxi_leaf, @function
ss_jsrxi_leaf:
	ret
	.size ss_jsrxi_leaf, . - ss_jsrxi_leaf

/*
 * jmpr rA -- branch through a register.  The jump forms touch no window, so
 * they can land on a label inside the case and return from there.
 */
	.balign 16
	.globl ss_case_jmpr
	.type ss_case_jmpr, @function
ss_case_jmpr:
	la	r3, :xpcrel36:ss_jmpr_target
	ARM_SS
	jmpr	r3
.balign 8
	.globl ss_jmpr_target
ss_jmpr_target:
	ret
	.size ss_case_jmpr, . - ss_case_jmpr

/*
 * jmpl [rA + ofs] -- branch through a memory location.
 */
	.balign 16
	.globl ss_case_jmpm
	.type ss_case_jmpm, @function
ss_case_jmpm:
	la	r3, :xpcrel36:ss_branch_table
	ARM_SS
	jmpl	[r3 + 24]
.balign 8
	.globl ss_jmpm_target
ss_jmpm_target:
	ret
	.size ss_case_jmpm, . - ss_case_jmpm

/*
 * jmpl [rA*8 + ofs] -- branch through a scaled table index.
 */
	.balign 16
	.globl ss_case_jmpxi
	.type ss_case_jmpxi, @function
ss_case_jmpxi:
	la	r3, :xpcrel36:ss_branch_table
	shr	r3, r3, 3
	ARM_SS
	jmpl	[r3*8 + 32]
.balign 8
	.globl ss_jmpxi_target
ss_jmpxi_target:
	ret
	.size ss_case_jmpxi, . - ss_case_jmpxi

/*
 * ret -- return through the link register.  The single-stepped RET is the one
 * in the leaf, so its target is the leaf's own return address: the group that
 * follows the JSR below.
 */
	.balign 16
	.globl ss_case_ret
	.type ss_case_ret, @function
ss_case_ret:
	mov	r5, r15
	jsr	ss_ret_leaf
.balign 16
	.globl ss_ret_target
ss_ret_target:
	mov	r15, r5
	ret
	.size ss_case_ret, . - ss_case_ret

	.balign 16
	.globl ss_ret_leaf
	.type ss_ret_leaf, @function
ss_ret_leaf:
	ARM_SS
	ret
	.size ss_ret_leaf, . - ss_ret_leaf

/*
 * ret0 -- branch to r15, leaving the register stack alone.
 *
 * No leaf: RET0 touches no window under either ABI, so the case can load r15
 * with its own landing site and go there directly.  r5 parks the real return
 * address for the flat ABIs, where r15 does hold it; under -rw it lives in the
 * window main's JSR pushed, and the RET below pops it back.
 */
	.balign 16
	.globl ss_case_ret0
	.type ss_case_ret0, @function
ss_case_ret0:
	mov	r5, r15
	la	r15, :xpcrel36:ss_ret0_target
	ARM_SS
	ret0
.balign 16
	.globl ss_ret0_target
ss_ret0_target:
	mov	r15, r5
	ret
	.size ss_case_ret0, . - ss_case_ret0

/*
 * Branch targets for the memory-indirect forms.  Entry n sits at offset 8*n,
 * which is what the [rA + ofs] and [rA*8 + ofs] operands above select.
 */
	.data
	.balign 8
	.globl ss_branch_table
ss_branch_table:
	.dword 0			/* 0: unused */
	.dword ss_jsrm_leaf		/* 8 */
	.dword ss_jsrxi_leaf		/* 16 */
	.dword ss_jmpm_target		/* 24 */
	.dword ss_jmpxi_target		/* 32 */
	.size ss_branch_table, . - ss_branch_table
