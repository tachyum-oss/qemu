/*
 * Tachyum cpu parameters for qemu.
 *
 * Copyright (c) 2018 Tachyum, Igor Lesik ilesik@tachyum.com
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

#ifndef TACHYUM_CPU_PARAM_H
#define TACHYUM_CPU_PARAM_H 1

/* QEMU addressing/paging config */
#define TARGET_PAGE_BITS 12 /* 4 KiB Pages */
#define TARGET_PHYS_ADDR_SPACE_BITS 50
#ifdef CONFIG_USER_ONLY
#define TARGET_VIRT_ADDR_SPACE_BITS 47 // as x86_64 host has
#else
#define TARGET_VIRT_ADDR_SPACE_BITS 39
#endif

/*
 * NB_MMU_MODES and TCG_GUEST_DEFAULT_MO used to be per-target defines.  10.1
 * turned the former into a single global ceiling in hw/core/cpu.h (16 then,
 * 22 since 10.2) and moved the latter into TCGCPUOps::guest_default_memory_order;
 * both names are now in include/exec/poison.h, so nothing may redefine them
 * here.  Our own index range is the MMUIDX_* enum in cpu.h.
 */

/* insn_start carries only the PC */
#define TARGET_INSN_START_EXTRA_WORDS 0

#endif
