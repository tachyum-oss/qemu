/*
 * Linker script for bare-metal Tachyum system-mode tests.
 *
 * The virt machine puts DRAM at 0 and reserves the first 2M for SMM
 * firmware, so the image starts just above that.  qemu-system-tachyum
 * loads the ELF with -kernel and its reset ROM jumps straight to the
 * entry point, so no header or load offset is needed.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

ENTRY(__start)

SECTIONS
{
    . = 0x200000;

    .text : {
        *(.text.boot)
        *(.text*)
    }

    /*
     * xIVT holds only the aligned bits -- 4K with xGCR.IVT clear, which is the
     * reset default and the compact layout every test here uses.  A handler
     * that is merely somewhere in .text therefore does not fail loudly when
     * installed: the write drops the low bits and interruptions vector to
     * __start instead, which reads as the guest looping rather than as a
     * misplaced handler.  Hence a section per handler.
     *
     * .ivt is boot.S's shared handler; .ivt.alt is for a test that needs its
     * own (fp-fault.c, which has to snapshot FP state and disarm the trap
     * enables before it can resume).
     */
    . = ALIGN(4096);
    .ivt : {
        *(.ivt)
    }

    . = ALIGN(4096);
    .ivt.alt : {
        *(.ivt.alt)
    }

    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }

    .bss : {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    }

    /*
     * Register-window spill area, used only by the -rw ABIs.  JSR pushes the
     * 16 window registers here and advances CSR.RSP, so unlike the data stack
     * below it grows upwards from its base.
     */
    . = ALIGN(64);
    __rwin_base = .;
    . = . + 0x10000;

    . = ALIGN(64);
    . = . + 0x10000;
    __stack_top = .;
}
