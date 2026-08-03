/*
 * Support for writing ELF notes for Tachyum (Prodigy)
 *
 * Copyright (c) 2026 Tachyum, Inc.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2 or later, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "cpu.h"
#include "elf.h"
#include "system/dump.h"

/*
 * struct user_pt_regs from linux arch/tachyum/include/uapi/asm/ptrace.h,
 * which the kernel typedefs as elf_gregset_t.  gdb reads the same layout
 * out of the ".reg" note; see tachyum_linux_gregmap in gdb's
 * tachyum-linux-tdep.c (36 slots of 8 bytes).
 */
struct tachyum_user_regs {
    uint64_t regs[32];
    uint64_t pc;
    uint64_t rsp;
    uint64_t sigaltstack_use_flag;
    uint64_t rwra;
} QEMU_PACKED;

QEMU_BUILD_BUG_ON(sizeof(struct tachyum_user_regs) != 288);
QEMU_BUILD_BUG_ON(TACHYUM_NUM_REGISTERS != 32);

/* struct elf_prstatus from include/linux/elfcore.h, LP64 flavour */
struct tachyum_elf_prstatus {
    char pad1[32]; /* 32 == offsetof(struct elf_prstatus, pr_pid) */
    uint32_t pr_pid;
    char pad2[76]; /* 76 == offsetof(struct elf_prstatus, pr_reg) -
                            offsetof(struct elf_prstatus, pr_ppid) */
    struct tachyum_user_regs pr_reg;
    char pad3[8];
} QEMU_PACKED;

QEMU_BUILD_BUG_ON(sizeof(struct tachyum_elf_prstatus) != 408);

struct tachyum_note {
    Elf64_Nhdr hdr;
    char name[8]; /* align_up(sizeof("CORE"), 4) */
    struct tachyum_elf_prstatus prstatus;
} QEMU_PACKED;

#define TACHYUM_NOTE_HEADER_SIZE offsetof(struct tachyum_note, prstatus)
#define TACHYUM_PRSTATUS_NOTE_SIZE \
            (TACHYUM_NOTE_HEADER_SIZE + sizeof(struct tachyum_elf_prstatus))

static void tachyum_note_init(struct tachyum_note *note, DumpState *s,
                              const char *name, Elf64_Word namesz,
                              Elf64_Word type, Elf64_Word descsz)
{
    memset(note, 0, sizeof(*note));

    note->hdr.n_namesz = cpu_to_dump32(s, namesz);
    note->hdr.n_descsz = cpu_to_dump32(s, descsz);
    note->hdr.n_type = cpu_to_dump32(s, type);

    memcpy(note->name, name, namesz);
}

int tachyum_cpu_write_elf64_note(WriteCoreDumpFunction f, CPUState *cs,
                                 int cpuid, DumpState *s)
{
    struct tachyum_note note;
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    int ret, i;
    const char name[] = "CORE";

    tachyum_note_init(&note, s, name, sizeof(name),
                      NT_PRSTATUS, sizeof(note.prstatus));

    note.prstatus.pr_pid = cpu_to_dump32(s, cpuid);

    for (i = 0; i < TACHYUM_NUM_REGISTERS; i++) {
        note.prstatus.pr_reg.regs[i] = cpu_to_dump64(s, env->gpr[i]);
    }
    note.prstatus.pr_reg.pc = cpu_to_dump64(s, env->pc);
    note.prstatus.pr_reg.rsp = cpu_to_dump64(s, env->spr[CSR_RSP]);
    /* sigaltstack_use_flag and rwra are kernel-private; leave them zero. */

    ret = f(&note, TACHYUM_PRSTATUS_NOTE_SIZE, s);
    if (ret < 0) {
        return -1;
    }

    return ret;
}

int cpu_get_dump_info(ArchDumpInfo *info,
                      const GuestPhysBlockList *guest_phys_blocks)
{
    if (first_cpu == NULL) {
        return -1;
    }

    info->d_machine = EM_TACHYUM;
    info->d_class = ELFCLASS64;
    info->d_endian = ELFDATA2LSB;

    return 0;
}

ssize_t cpu_get_note_size(int class, int machine, int nr_cpus)
{
    return TACHYUM_PRSTATUS_NOTE_SIZE * nr_cpus;
}
