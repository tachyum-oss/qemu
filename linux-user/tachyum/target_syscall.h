#ifndef LINUX_USER_TACHYUM_TARGET_SYSCALL_H
#define LINUX_USER_TACHYUM_TARGET_SYSCALL_H

/* Must match UTS_MACHINE in the kernel's arch/tachyum/Makefile. */
#define UNAME_MACHINE "tachyum"

#define UNAME_MINIMUM_RELEASE "3.8.0"

#define TARGET_MCL_CURRENT 1
#define TARGET_MCL_FUTURE  2
#define TARGET_MCL_ONFAULT 4

/*
 * Legacy clone(2) takes its arguments as
 *
 *     clone(flags, newsp, ptidptr, tls, ctidptr)
 *
 * -- tls ahead of ctidptr, which is what CONFIG_CLONE_BACKWARDS means in
 * linux/kernel/fork.c.  The kernel asks for it in arch/tachyum/Kconfig
 * ("select CLONE_BACKWARDS") and glibc's clone.S passes them to match.
 *
 * This is not a dropped "2".  CLONE_BACKWARDS2 does not merely swap the tail:
 * it also takes newsp ahead of flags, so defining it here would make us read
 * the guest's stack pointer as the flags word and fail every legacy clone()
 * with EINVAL.  That mistake is quiet -- glibc reaches for clone3() first,
 * which passes a named struct with no positional ordering, so threading keeps
 * working and check-tcg stays green while direct clone() callers break.  See
 * issue #393.
 */
#define TARGET_CLONE_BACKWARDS

#endif
