/*
 * Offsets into the tachyum signal frame, shared between signal.c and the
 * vdso's unwind info.  Each constant is checked against the real structure
 * with QEMU_BUILD_BUG_ON in signal.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* offsetof(struct target_rt_sigframe, uc.uc_mcontext) */
#define offsetof_uc_mcontext    0x130

/* Offsets within struct target_sigcontext. */
#define offsetof_mc_pc          0x100
#define offsetof_mc_vfpr        0x120
#define offsetof_mc_predicate   0x1140

/*
 * The mcontext vector/predicate save slots are sized for the architectural
 * maximum (VLEN 1024), matching the kernel uapi sigcontext layout, whatever
 * the runtime vector width.
 */
#define sizeof_vreg             0x80
#define sizeof_predreg          0x10
