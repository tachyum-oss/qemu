/*
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation, or (at your option) any
 * later version. See the COPYING file in the top-level directory.
 */

#ifndef TACHYUM_TARGET_ELF_H
#define TACHYUM_TARGET_ELF_H

#define ELF_MACHINE             EM_TACHYUM
#define ELF_CLASS               ELFCLASS64

#define HAVE_ELF_CORE_DUMP      1
#define HAVE_VDSO_IMAGE_INFO    1

#define VDSO_HEADER             "vdso.c.inc"

/* struct user_pt_regs from linux arch/tachyum/include/uapi/asm/ptrace.h */
typedef struct target_elf_gregset_t {
    abi_ulong gpr[32];
    abi_ulong pc;
    abi_ulong rsp;
    /* Kernel-private, always dumped as zero. */
    abi_ulong sigaltstack_use_flag;
    abi_ulong rwra;
} target_elf_gregset_t;

#endif
