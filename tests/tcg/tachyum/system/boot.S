/*
 * Minimal bare-metal boot code for Tachyum system-mode TCG tests.
 *
 * qemu-system-tachyum's virt machine loads a plain ELF given with -kernel and
 * its reset ROM jumps straight to the entry point, at the machine's boot
 * privilege level (HYPV by default) with the MMU off.  So all this has to do
 * is give C code a stack, install an interruption handler, and provide the
 * console/exit primitives the minilib expects.
 *
 * The interruption handler is deliberately shared by every vector: HGCR.IVT is
 * 0 out of reset, which selects the compact IVT layout where all vectors enter
 * at HIVT itself.  It records the trap for the test to inspect and clears
 * CSR.SS in the backup CSR so the RFI resumes with architected single-step
 * off -- otherwise a test that arms single-step would trap for every
 * instruction from then on.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* target/tachyum/cpu_registers.h */
#define HYPV_LVL		1	/* enum TachyumPrivLvl */
#define xCSR_SS_BIT		6	/* FIELD(xCSR, SS) */
#define xCSR_WE_BIT		8	/* FIELD(xCSR, WE) */

/* xRESET.ACTION */
#define xRESET_POWER_OFF	1

/*
 * Which register a hand-written callee reads its first argument from.  Neither
 * register windowing nor its spill area exists out of reset -- CSR.WE is 0 and
 * CSR.RSP comes out of the SPR garbage-fill -- so an -rw image has to set both
 * up in __start below, before its first call, or the first JSR stores a window
 * to a random address and the guest dies long before it reaches the UART.
 */
#include "abi.h"

/*
 * Offsets into the trap record at the bottom of this file.  The assembler
 * cannot fold a difference of two global symbols, so the handler addresses the
 * record through one 'la' of ss_trap_pc plus these constants -- keep them in
 * step with the .dword order down there.
 */
#define SS_TRAP_PC	0
#define SS_TRAP_ISR	8
#define SS_TRAP_COUNT	16
#define SS_TRAP_SAVE	24

	.section .text.boot, "ax"
	.globl __start
	.type __start, @function
__start:
	/* All interruptions enter at HIVT; handlers run at HYPV, SS off. */
	la	r2, :xpcrel36:__ivt_entry
	mts	hivt, r2
	li	r2, HYPV_LVL
	mts	hdcsr, r2

	/* The ELF carries no .bss image, so zero it before touching C data. */
	la	r2, :xpcrel36:__bss_start
	la	r3, :xpcrel36:__bss_end
	bge	r2, r3, 2f
.balign 8
1:
	stl	[r2], 0
	add	r2, r2, 8
	blt	r2, r3, 1b
.balign 8
2:
	la	sp, :xpcrel36:__stack_top

#ifdef ABI_RW
	/*
	 * Point CSR.RSP at the window spill area and turn windowing on.  The
	 * register stack grows up, away from sp; the linker script keeps the
	 * two apart.  MTS ends the translation block, so the JSR below is
	 * already translated with windowing enabled.
	 */
	la	r2, :xpcrel36:__rwin_base
	mts	rsp, r2
	mfs	r2, csr
	bis	r2, r2, xCSR_WE_BIT
	mts	csr, r2
#endif

	jsr	main
.balign 16
	/* main's status is already in the return register _exit takes */
	jsr	_exit
.balign 16

	.size __start, . - __start

/*
 * void __sys_outc(char c) -- the console the minilib prints through.
 *
 * The tile UART is driven straight from an SPR, so this needs no MMIO setup;
 * it does require the machine to be started with 'tileuart=on'.
 */
	.text
	.balign 16
	.globl __sys_outc
	.type __sys_outc, @function
__sys_outc:
	mtsb	kuart0, ABI_ARG0
	ret
	.size __sys_outc, . - __sys_outc

/*
 * void _exit(int code) -- powers the machine off.
 *
 * QEMU exits 0 for a guest-requested power off whatever 'code' is, so tests
 * report their verdict through the console rather than through this.
 */
	.balign 16
	.globl _exit
	.type _exit, @function
_exit:
	li	r2, xRESET_POWER_OFF
	mtsb	kreset, r2
.balign 8
1:	jmp	1b
	.size _exit, . - _exit

/*
 * Interruption handler.  Runs at HYPV with the CSR loaded from HDCSR, so it
 * is not itself single-stepped.  Only r2 and r3 are used, both restored, so
 * the interrupted context is left untouched.
 */
	.section .ivt, "ax"
	.globl __ivt_entry
	.type __ivt_entry, @function
__ivt_entry:
	mtsb	htmp0, r2
	la	r2, :xpcrel36:ss_trap_pc
	stl	[r2 + SS_TRAP_SAVE], r3

	/* HIP holds the PC the interruption was taken at. */
	mfs	r3, hip
	stl	[r2 + SS_TRAP_PC], r3
	mfs	r3, hisr
	stl	[r2 + SS_TRAP_ISR], r3
	ldl	r3, [r2 + SS_TRAP_COUNT]
	add	r3, r3, 1
	stl	[r2 + SS_TRAP_COUNT], r3

	/* Resume with single-step off. */
	mfs	r3, hcsr
	bic	r3, r3, xCSR_SS_BIT
	mts	hcsr, r3

	ldl	r3, [r2 + SS_TRAP_SAVE]
	mfsb	r2, htmp0
	rfi
	.size __ivt_entry, . - __ivt_entry

/*
 * Trap record.  __ivt_entry addresses all four through one 'la' of ss_trap_pc
 * plus the SS_TRAP_* offsets above, so the order here is load-bearing.
 */
	.data
	.balign 8
	.globl ss_trap_pc
ss_trap_pc:
	.dword 0
	.globl ss_trap_isr
ss_trap_isr:
	.dword 0
	.globl ss_trap_count
ss_trap_count:
	.dword 0
__ss_trap_save:
	.dword 0
