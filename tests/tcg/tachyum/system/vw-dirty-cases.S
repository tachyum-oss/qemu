/*
 * Patchable stubs, trap handler and register primitives for vw-dirty.
 *
 * vw_run() patches the instruction word (and its XIMM prefix, when the
 * instruction has one) into a stub and calls it.  A stub that faults is
 * resumed at its own 'ret' by the handler below, so an unimplemented or
 * illegal instruction is reported rather than derailing the run.
 *
 * Every entry point here is .balign 16: the *linker* rejects a jsr whose
 * target is not 16-byte aligned, and a jsr's return address is the start of
 * the next 16-byte group, so the instruction after one has to be padded out
 * to a group boundary as well.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "abi.h"

/* target/tachyum/cpu_registers.h */
#define HYPV_LVL	1	/* enum TachyumPrivLvl */

/* xRESET.ACTION, as in boot.S */
#define xRESET_POWER_OFF	1

/*
 * Bit vw_run() ORs into its return value when the instruction trapped.  It
 * has to say "trapped" separately from the vector, because V_DIRTY is vector
 * 0 and would otherwise be indistinguishable from "ran to completion".  Keep
 * in step with VW_TRAPPED in vw-dirty.c.
 */
#define VW_TRAPPED_BIT	8	/* bit number for 'bis', i.e. 0x100 */

/* UVCR.VL = 3 -- 128-byte (1024-bit) vectors, the widest the port implements */
#define UVCR_VL_1024	3

/* p4 is set to this many active bytes.  128 would be the full width, but
 * PMASKI takes imm8 % PLEN_BITS, so 128 wraps to an *empty* mask (issue
 * #377); 127 is the largest value that means "essentially all lanes". */
#define PRED_ALL_BYTES	127

/*
 * Offsets into the record at the bottom of this file.  The assembler cannot
 * fold a difference of two global symbols into a memory offset, so everything
 * here is reached through one 'la' of vw_trap_vector plus these constants --
 * keep them in step with the .dword order down there.
 */
#define VW_TRAP_VECTOR	0
#define VW_TRAP_COUNT	8
#define VW_TRAP_ISR	16
#define VW_RESUME_PC	24
#define VW_SAVE_R3	32
#define VW_SAVE_RA	40

	.text

/*
 * The stubs.  Each is its own 16-byte group so that an XIMM prefix and the
 * instruction it prefixes are never split across a group boundary.
 *
 * The patched word is deliberately the *first* instruction of its translation
 * block, which is what issue #420 was about.  A large part of this sweep is
 * instructions target/tachyum/translate.c cannot translate -- find_insn()
 * returns nothing, or tachyum_translate_func[] has no entry for the opcode --
 * and it used to raise the illegal-instruction exception without advancing
 * pc_next.  That left tb->size == pc_next - pc_first == 0 and killed qemu on
 * upstream's 'assert(tb->size != 0)' instead of the guest taking the fault, so
 * the stubs carried a leading guard nop purely to make the block non-empty.
 *
 * translate.c advances pc_next on that path now and the guard is gone.  This
 * sweep is what keeps it gone: every untranslatable opcode in the case matrix
 * -- 758 of them -- enters translation at a block head, so a regression aborts
 * the run outright rather than merely miscounting.
 *
 * Dropping the guard moved the patched word 4 bytes earlier, which moved the
 * fault count from 762 to 758.  That is the PC-relative instructions, not the
 * translator: pldpc, fld8pc, fld8pcne_l and vlda16_v_pc ignore the operand
 * registers and address memory as PC + displacement, so shifting the stub
 * shifts where they land and changes which of them fall outside a mapped page.
 * Any future change to this layout will move them again.
 */
	.balign 16
	.globl vw_stub_plain
	.type vw_stub_plain, @function
vw_stub_plain:
	nop				/* patched with the instruction word */
	.globl vw_stub_plain_ret
vw_stub_plain_ret:
	ret
	.size vw_stub_plain, . - vw_stub_plain

	.balign 16
	.globl vw_stub_ximm
	.type vw_stub_ximm, @function
vw_stub_ximm:
	nop				/* patched with the XIMM prefix word */
	nop				/* patched with the instruction word */
	.globl vw_stub_ximm_ret
vw_stub_ximm_ret:
	ret
	.size vw_stub_ximm, . - vw_stub_ximm

/*
 * void vw_setup(void)
 *
 * Installs the handler below over boot.S's (nothing after this test needs
 * boot.S's back), fixes the vector width, and gives the synthesized
 * instructions well-defined vector/predicate sources.  The *integer* sources
 * r4/r6 cannot be set here -- they would not survive the return to C -- so
 * vw_run() sets them instead, immediately before it calls the stub.
 */
	.balign 16
	.globl vw_setup
	.type vw_setup, @function
vw_setup:
	la	r2, :xpcrel36:vw_ivt_entry
	mts	hivt, r2
	/*
	 * Handlers run at HYPV.  HYPV_LVL is 1, not 2: a wrong CPL here lands
	 * every interruption at KERN, where the h* SPR accesses below raise
	 * V_GENERAL and the run turns into an exception loop.
	 */
	li	r2, HYPV_LVL
	mts	hdcsr, r2

	li	r2, UVCR_VL_1024
	mts	uvcr, r2

	vxor	b4, p0, b4, b4
	vxor	b6, p0, b6, b6
	pmask	p4, PRED_ALL_BYTES

	ret
	.size vw_setup, . - vw_setup

/*
 * void vw_set_pred(unsigned width) -- p2 = mask of 'width' active bytes.
 *
 * The register form, not PMASKI: it takes the count from a GPR and so is free
 * of the imm8 % PLEN_BITS wrap that makes 'pmask p2, 128' produce an empty
 * mask.  width 0 still gives the deliberately-empty mask.
 */
	.balign 16
	.globl vw_set_pred
	.type vw_set_pred, @function
vw_set_pred:
	pmask	p2, ABI_ARG0_W
	ret
	.size vw_set_pred, . - vw_set_pred

/*
 * unsigned long vw_read_csr(void) / void vw_write_csr(unsigned long v)
 *
 * CSR carries the current privilege level as well as VW, so callers must
 * read-modify-write it rather than store a bare constant.
 */
	.balign 16
	.globl vw_read_csr
	.type vw_read_csr, @function
vw_read_csr:
	mfs	ABI_RET0, csr
	ret
	.size vw_read_csr, . - vw_read_csr

	.balign 16
	.globl vw_write_csr
	.type vw_write_csr, @function
vw_write_csr:
	mts	csr, ABI_ARG0
	ret
	.size vw_write_csr, . - vw_write_csr

/*
 * unsigned vw_run(unsigned ximm, unsigned insn) -- run one instruction.
 *
 * Returns 0 if the instruction completed, or VW_TRAPPED | vector if it raised
 * an interruption.  The VW_TRAPPED bit is not decoration: V_DIRTY is vector 0,
 * so the raw HISR byte alone cannot distinguish "trapped at vector 0" from
 * "did not trap".  The caller masks it off before printing.  A ximm of 0
 * selects the single-word stub.
 *
 * r4/r6 -- the A and B operands of every synthesized instruction -- are loaded
 * last, after the arguments have been consumed and immediately before the
 * jsrr; any earlier and the stub reads whatever the C compiler last left
 * there.  The handler below is careful not to touch them either, so a resumed
 * case does not read a wild address.  Both are outside the register window, so
 * they also survive the jsrr under the -rw ABIs.
 */
	.balign 16
	.globl vw_run
	.type vw_run, @function
vw_run:
	la	r2, :xpcrel36:vw_trap_vector
	stl	[r2 + VW_SAVE_RA], r15
	stl	[r2 + VW_TRAP_VECTOR], 0
	stl	[r2 + VW_TRAP_COUNT], 0
	stl	[r2 + VW_TRAP_ISR], 0
	stl	[r2 + VW_RESUME_PC], 0

	beq	ABI_ARG0, 0, .Lvw_plain

	/*
	 * The patched slots start at offset 0, and these stores are all the
	 * invalidation the stub needs.
	 *
	 * QEMU spots self-modifying code by the address written, comparing it
	 * against [tb->pc, tb->pc + tb->size) of every block on the page.  Every
	 * block this stub can leave behind starts at offset 0 and spans the
	 * patched words -- including the one a failed translation leaves, now
	 * that translate.c advances pc_next on the illegal path.  Before #420 was
	 * fixed that block was 4 bytes of guard nop, patching at offset 4 or 8
	 * wrote outside every live block, nothing was invalidated, and the stub
	 * re-executed a cached "raise illegal instruction" translation whatever
	 * had just been patched in.  A single untranslatable opcode poisoned the
	 * stub for the rest of the run: measured, 27102 of 27742 plain-stub cases
	 * came back as spurious V_GENERAL faults, including instructions that
	 * pass when run on their own.
	 *
	 * That failure mode is silent -- a plausible and wholly wrong fault
	 * count, not a crash -- so this test is only meaningful compared against
	 * its .ref, never against "it produced numbers".
	 */
	la	r3, :xpcrel36:vw_stub_ximm
	stw	[r3], ABI_ARG0
	stw	[r3 + 4], ABI_ARG1
	la	r5, :xpcrel36:vw_stub_ximm_ret
	jmp	.Lvw_go
.balign 8
.Lvw_plain:
	la	r3, :xpcrel36:vw_stub_plain
	stw	[r3], ABI_ARG1
	la	r5, :xpcrel36:vw_stub_plain_ret
.balign 8
.Lvw_go:
	stl	[r2 + VW_RESUME_PC], r5

	/* Operand registers last -- see the comment above. */
	la	r4, :xpcrel36:vw_scratch
	mov	r6, r4

	jsrr	r3
.balign 16
	la	r2, :xpcrel36:vw_trap_vector
	/*
	 * Drop the resume point again straight away.  Leaving it set would let
	 * a trap taken later, outside any stub, resume at a stale stub 'ret'
	 * and derail into arbitrary C instead of being diagnosed.
	 */
	stl	[r2 + VW_RESUME_PC], 0
	ldl	r15, [r2 + VW_SAVE_RA]

	/* Report a trap from the count, not from the vector byte. */
	ldl	r3, [r2 + VW_TRAP_COUNT]
	li	ABI_RET0, 0
	beq	r3, 0, .Lvw_ret
	ldl	ABI_RET0, [r2 + VW_TRAP_VECTOR]
	bis	ABI_RET0, ABI_RET0, VW_TRAPPED_BIT
.balign 8
.Lvw_ret:
	ret
	.size vw_run, . - vw_run

/*
 * Interruption handler.  Replaces boot.S's for the duration of this test.
 *
 * HGCR.IVT is 0 out of reset, which selects the compact IVT layout: every
 * vector enters here, and HIVT must be 4K-aligned or the CPU model refuses
 * the interruption outright.  Hence the .balign 4096 on both sides -- the
 * leading one aligns this handler, the trailing one pads the fragment so
 * boot.S's .ivt fragment, whichever side of ours the linker puts it, stays
 * 4K-aligned too.
 *
 * Only r2 and r3 are used, both restored, so the interrupted context comes
 * back intact -- it has to, because the instruction resumed is the stub's
 * 'ret' and that returns straight into C.  r2 is parked in an SPR and r3 in
 * a memory slot, boot.S's idiom.
 */
	.section .ivt, "ax"
	.balign 4096
	.globl vw_ivt_entry
	.type vw_ivt_entry, @function
vw_ivt_entry:
	mtsb	htmp0, r2
	la	r2, :xpcrel36:vw_trap_vector
	stl	[r2 + VW_SAVE_R3], r3

	mfs	r3, hisr
	stl	[r2 + VW_TRAP_ISR], r3
	and	r3, r3, 0xff
	stl	[r2 + VW_TRAP_VECTOR], r3
	ldl	r3, [r2 + VW_TRAP_COUNT]
	add	r3, r3, 1
	stl	[r2 + VW_TRAP_COUNT], r3

	/* Resume at the stub's own 'ret' rather than at the faulting insn. */
	ldl	r3, [r2 + VW_RESUME_PC]
	beq	r3, 0, .Lvw_wild
	mts	hip, r3

	ldl	r3, [r2 + VW_SAVE_R3]
	mfsb	r2, htmp0
	rfi

/*
 * No resume point: the interruption came from somewhere other than a stub, so
 * there is nothing sensible to return to and resuming at a stale address
 * would derail into arbitrary C.  Say which vector it was and halt -- at the
 * scale of the full sweep, "diagnosable" is worth these few instructions.
 *
 * Registers are scratch from here on; the machine is going down.
 */
.balign 8
.Lvw_wild:
	la	r24, :xpcrel36:vw_wild_msg
.balign 8
.Lvw_wild_str:
	ldb	r26, [r24]
	beq	r26, 0, .Lvw_wild_hex
	mtsb	kuart0, r26
	add	r24, r24, 1
	jmp	.Lvw_wild_str
.balign 8
.Lvw_wild_hex:
	ldl	r3, [r2 + VW_TRAP_VECTOR]
	la	r24, :xpcrel36:vw_hexdigits
	shr	r26, r3, 4
	and	r26, r26, 15
	add	r26, r26, r24
	ldb	r26, [r26]
	mtsb	kuart0, r26
	and	r26, r3, 15
	add	r26, r26, r24
	ldb	r26, [r26]
	mtsb	kuart0, r26
	li	r26, 10			/* '\n' */
	mtsb	kuart0, r26

	li	r2, xRESET_POWER_OFF
	mtsb	kreset, r2
.balign 8
.Lvw_wild_hang:
	jmp	.Lvw_wild_hang
	.size vw_ivt_entry, . - vw_ivt_entry
	.balign 4096

	.section .rodata
vw_wild_msg:
	.asciz "vw-dirty: FATAL trap outside a stub, vector 0x"
vw_hexdigits:
	.ascii "0123456789abcdef"

/*
 * Trap record.  vw_ivt_entry and vw_run address all of it through one 'la' of
 * vw_trap_vector plus the VW_* offsets above, so the order here is
 * load-bearing.
 */
	.data
	.balign 8
	.globl vw_trap_vector
vw_trap_vector:
	.dword 0
	.globl vw_trap_count
vw_trap_count:
	.dword 0
	.globl vw_trap_isr
vw_trap_isr:
	.dword 0
__vw_resume_pc:
	.dword 0
__vw_save_r3:
	.dword 0
__vw_save_ra:
	.dword 0

/*
 * Scratch the memory-referencing instructions point at.  r4 and r6 both aim
 * here, so a load/store/gather/scatter built from the A and B operands lands
 * in bss rather than somewhere fatal.  Page-aligned and generously sized: the
 * widest vector memory op moves 128 bytes and the indexed forms scale their
 * index, so give them room on both sides.
 */
	.bss
	.balign 4096
vw_scratch_low:
	.space 16384
	.globl vw_scratch
vw_scratch:
	.space 49152
	.size vw_scratch, . - vw_scratch
