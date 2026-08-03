#ifndef HPPA_TARGET_SYSCALL_H
#define HPPA_TARGET_SYSCALL_H

#define UNAME_MACHINE "parisc"
#define UNAME_MINIMUM_RELEASE "2.6.32"
#define TARGET_CLONE_BACKWARDS
#define TARGET_MCL_CURRENT 1
#define TARGET_MCL_FUTURE  2
#define TARGET_MCL_ONFAULT 4

#define TARGET_DEFAULT_STACK_SIZE	80 * 1024 * 1024UL

/* parisc is the one target whose stack grows towards higher addresses. */
#define TARGET_STACK_GROWS_UP           1

#endif /* HPPA_TARGET_SYSCALL_H */
