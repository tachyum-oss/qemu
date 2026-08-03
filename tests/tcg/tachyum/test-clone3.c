/*
 * clone3(2) conformance test for linux-user (issue #383).
 *
 * linux-user's clone3() used to read the guest's struct clone_args as a host
 * pointer, skip every validation the kernel performs, and hand do_fork() the
 * `stack` field unchanged.  That last one is the visible one: clone3() points
 * at the *lowest* byte of the stack region and states the size separately,
 * while clone(2) -- and therefore do_fork() -- wants the far end.  The kernel
 * converts between them in clone3_stack_valid(); without that the child starts
 * with SP below its own stack and dies on its first push.
 *
 * Checks the stack conversion with a real child, then walks the validation
 * matrix: struct sizing, the flag bits clone3() reclaimed from clone(2),
 * exit_signal rules, and the features we answer ENOSYS to so that a libc
 * probing clone3() falls back to clone(2).
 */

#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

/* struct clone_args, linux/sched.h -- every member is an __aligned_u64. */
struct clone_args_full {
    uint64_t flags, pidfd, child_tid, parent_tid, exit_signal;
    uint64_t stack, stack_size, tls, set_tid, set_tid_size, cgroup;
};

#define CLONE3_VM               0x00000100ULL
#define CLONE3_FS               0x00000200ULL
#define CLONE3_FILES            0x00000400ULL
#define CLONE3_SIGHAND          0x00000800ULL
#define CLONE3_THREAD           0x00010000ULL
#define CLONE3_SYSVSEM          0x00040000ULL
#define CLONE3_DETACHED         0x00400000ULL
#define CLONE3_CLEAR_SIGHAND    0x100000000ULL
#define CLONE3_INTO_CGROUP      0x200000000ULL

#define STACK_SZ (256 * 1024)

#define STR(x)  #x
#define XSTR(x) STR(x)

/*
 * long tst_clone3(args, size, fn, arg)
 *
 * The syscall number goes in SYSA7 = r31, its arguments in SYSA0-SYSA1 =
 * r24-r25 and its result comes back in IRET = r24, none of which depend on the
 * ABI.  Two things do.  Where the *incoming* arguments A0-A3 live: r24-r27
 * under lp64-flat, which is why they need no move to SYSA0-SYSA1 there, and the
 * window registers r8-r11 under lp64-rw.  And where a *return value* goes:
 * ORET, which is r24 again under lp64-flat but r8 under lp64-rw, so the syscall
 * result has to be moved there before ret -- the same move glibc's clone3.S
 * makes.  Outgoing O0 is r24 either way.
 *
 * The child must not return through a C frame -- its SP now points at a fresh
 * stack, so the saved state of the caller's frame is unreachable.  It enters
 * fn() directly and exits from there, the same shape as glibc's clone3.S.
 */
#ifdef __TACHYUM_ABI_LP64_RW__
#define TC3_TAKE_ARGS \
"       mov   r24, r8\n"            /* SYSA0 = args */                        \
"       mov   r25, r9\n"            /* SYSA1 = size */                        \
"       mov   r4, r10\n"            /* T2 = fn (temps survive kcall) */       \
"       mov   r6, r11\n"            /* T4 = arg */
#define TC3_SET_RETVAL \
"       mov   r8, r24\n"            /* ORET = IRET */
#else
#define TC3_TAKE_ARGS \
"       mov   r4, r26\n"            /* T2 = fn (temps survive kcall) */       \
"       mov   r6, r27\n"            /* T4 = arg */
#define TC3_SET_RETVAL ""           /* ORET is IRET */
#endif

__asm__(
"       .text\n"
"       .globl tst_clone3\n"
"       .type  tst_clone3, %function\n"
"tst_clone3:\n"
TC3_TAKE_ARGS
"       li    r31, " XSTR(__NR_clone3) "\n"     /* SYSA7 = syscall number */
"       kcall\n"
"       beq   r24, 0, .Lc3_child\n"
TC3_SET_RETVAL
"       ret\n"
"       .align 3\n"                 /* a CBR target needs 8-byte alignment */
".Lc3_child:\n"
"       mov   r24, r6\n"            /* O0 = arg */
"       jsrr  r4\n"                 /* fn(arg) */
"       .align 4\n"                 /* pad the JSRR out to its 16-byte group */
"       li    r31, " XSTR(__NR_exit) "\n"       /* SYSA7 = syscall number */
"       kcall\n"
"       .size tst_clone3, .-tst_clone3\n");

/* Defined by the asm block above, not by C. */
long tst_clone3(struct clone_args_full *args, unsigned long sz,
                int (*fn)(void *), void *arg);

static int failures;
static uint64_t stack_lo, stack_hi;

static void expect(const char *what, long got, long want)
{
    int ok = got == want;

    printf("%-44s got %-7ld exp %-7ld : %s\n", what, got, want,
           ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

/* Errno of a clone3() that is expected to fail before creating anything. */
static long clone3_errno(struct clone_args_full *a, unsigned long size)
{
    long r = syscall(__NR_clone3, a, size);

    if (r == 0) {
        /* Should not happen; leave without disturbing the parent's output. */
        syscall(__NR_exit, 0);
    }
    return r < 0 ? errno : 0;
}

static int child_check_sp(void *arg)
{
    uint64_t sp;

    __asm__ __volatile__("mov %0, sp" : "=r"(sp));
    _exit((sp > stack_lo && sp <= stack_hi) ? 7 : 8);
}

/* Waits for a child expected to exit(code); returns its exit status or -1. */
static long reap(long pid)
{
    int st = 0;

    if (pid < 0) {
        return -1;
    }
    if (waitpid(pid, &st, 0) < 0 || !WIFEXITED(st)) {
        return -1;
    }
    return WEXITSTATUS(st);
}

int main(void)
{
    char *stk = mmap(NULL, STACK_SZ, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    struct clone_args_full a;
    long pid;

    if (stk == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    stack_lo = (uint64_t)(uintptr_t)stk;
    stack_hi = stack_lo + STACK_SZ;

    /* The conversion: clone3() gives the low end, the child needs the top. */
    memset(&a, 0, sizeof(a));
    a.exit_signal = SIGCHLD;
    a.stack = stack_lo;
    a.stack_size = STACK_SZ;
    pid = tst_clone3(&a, sizeof(a), child_check_sp, NULL);
    expect("child sp inside its stack region", reap(pid), 7);

    /* Struct sizing, in both directions. */
    memset(&a, 0, sizeof(a));
    a.exit_signal = SIGCHLD;
    expect("size < CLONE_ARGS_SIZE_VER0 -> EINVAL",
           clone3_errno(&a, 63), EINVAL);
    expect("size > one page -> E2BIG", clone3_errno(&a, 65536), E2BIG);
    {
        struct { struct clone_args_full a; uint64_t tail; } ext;

        memset(&ext, 0, sizeof(ext));
        ext.a.exit_signal = SIGCHLD;
        ext.tail = 1;
        expect("non-zero unknown tail -> E2BIG",
               clone3_errno((struct clone_args_full *)&ext, sizeof(ext)),
               E2BIG);
        ext.tail = 0;
        pid = syscall(__NR_clone3, &ext, sizeof(ext));
        if (pid == 0) {
            _exit(9);
        }
        expect("zeroed unknown tail accepted", reap(pid), 9);
    }
    expect("unmapped args -> EFAULT",
           clone3_errno((struct clone_args_full *)(uintptr_t)0x10, sizeof(a)),
           EFAULT);

    /* stack and stack_size must agree. */
    memset(&a, 0, sizeof(a));
    a.exit_signal = SIGCHLD;
    a.stack_size = STACK_SZ;
    expect("stack==0 with a size -> EINVAL",
           clone3_errno(&a, sizeof(a)), EINVAL);
    a.stack = stack_lo;
    a.stack_size = 0;
    expect("stack with size==0 -> EINVAL", clone3_errno(&a, sizeof(a)), EINVAL);

    /* Bits clone3() took back from clone(2), now that they have own fields. */
    memset(&a, 0, sizeof(a));
    a.flags = SIGCHLD;
    expect("CSIGNAL bits in flags -> EINVAL",
           clone3_errno(&a, sizeof(a)), EINVAL);
    memset(&a, 0, sizeof(a));
    a.flags = CLONE3_DETACHED;
    a.exit_signal = SIGCHLD;
    expect("CLONE_DETACHED -> EINVAL", clone3_errno(&a, sizeof(a)), EINVAL);
    memset(&a, 0, sizeof(a));
    a.flags = 0x400000000ULL;
    a.exit_signal = SIGCHLD;
    expect("unknown flag bit -> EINVAL", clone3_errno(&a, sizeof(a)), EINVAL);

    /* exit_signal has its own field and its own rules. */
    memset(&a, 0, sizeof(a));
    a.exit_signal = 0x100;
    expect("exit_signal outside CSIGNAL -> EINVAL",
           clone3_errno(&a, sizeof(a)), EINVAL);
    memset(&a, 0, sizeof(a));
    a.flags = CLONE3_VM | CLONE3_FS | CLONE3_FILES | CLONE3_SIGHAND |
              CLONE3_THREAD | CLONE3_SYSVSEM;
    a.exit_signal = SIGCHLD;
    a.stack = stack_lo;
    a.stack_size = STACK_SZ;
    expect("CLONE_THREAD with an exit_signal -> EINVAL",
           clone3_errno(&a, sizeof(a)), EINVAL);

    /* Valid, but not emulatable: ENOSYS keeps libcs on the clone(2) path. */
    memset(&a, 0, sizeof(a));
    a.flags = CLONE3_CLEAR_SIGHAND;
    a.exit_signal = SIGCHLD;
    expect("CLONE_CLEAR_SIGHAND -> ENOSYS",
           clone3_errno(&a, sizeof(a)), ENOSYS);
    memset(&a, 0, sizeof(a));
    a.flags = CLONE3_INTO_CGROUP;
    a.exit_signal = SIGCHLD;
    expect("CLONE_INTO_CGROUP -> ENOSYS", clone3_errno(&a, sizeof(a)), ENOSYS);
    memset(&a, 0, sizeof(a));
    a.exit_signal = SIGCHLD;
    a.set_tid = (uint64_t)(uintptr_t)&pid;
    a.set_tid_size = 1;
    expect("set_tid -> ENOSYS", clone3_errno(&a, sizeof(a)), ENOSYS);

    if (failures) {
        printf("FAILED: %d checks\n", failures);
        return 1;
    }
    printf("OK\n");
    return 0;
}
