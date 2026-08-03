/*
 * Signal-handler return-address conformance test for linux-user (issue #340).
 *
 * The kernel (arch/tachyum/kernel/signal.c setup_rt_frame()) picks the address
 * a signal handler returns to like this:
 *
 *     sa_restorer = VDSO_SYMBOL(vdso, rt_sigreturn);
 *     if (ksig->ka.sa.sa_flags & SA_RESTORER)
 *             sa_restorer = ksig->ka.sa.sa_restorer;
 *
 * i.e. the guest's sa_restorer only when SA_RESTORER says there is one, and
 * the kernel's own rt_sigreturn trampoline otherwise.  linux-user used to take
 * ka->sa_restorer unconditionally, so a handler installed through a bare
 * rt_sigaction(2) with no SA_RESTORER got RA = 0 and died on return -- while
 * the sigtramp page linux-user builds for exactly this case went unused.
 *
 * glibc always fills sa_restorer in (sigrestorer.S, via SET_SA_RESTORER in
 * sysdeps/unix/sysv/linux/tachyum/kernel_sigaction.h), which is why the
 * breakage only shows for callers that go to the raw syscall: Go, musl-built
 * binaries, and hand-rolled tests like this one.
 *
 * Each case runs in a child so that "handler returned to 0" surfaces as a
 * diagnosed SIGSEGV instead of taking the whole test down.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define STR(x)  #x
#define XSTR(x) STR(x)

#ifndef SA_RESTORER
#define SA_RESTORER 0x04000000
#endif

/*
 * The kernel's struct sigaction, i.e. what rt_sigaction(2) actually reads --
 * include/uapi/asm-generic/signal.h with __ARCH_HAS_SA_RESTORER, which
 * arch/tachyum/include/uapi/asm/signal.h defines.  Not glibc's struct
 * sigaction, whose members sit in a different order.
 */
struct kernel_sigaction {
    void      *k_sa_handler;
    unsigned long sa_flags;
    void      *sa_restorer;
    uint64_t   sa_mask;         /* _NSIG / 8 == 8 bytes */
};

/*
 * A restorer of our own, so the SA_RESTORER path is tested against something
 * other than glibc's.  Same two instructions glibc's sigrestorer.S and the
 * kernel's vdso rt_sigreturn.S assemble to: the syscall number goes in
 * SYSA7 = r31 under both ABIs, so this needs no ABI conditionals.  The two
 * illop words after the kcall pad the entry out to its 16-byte group, again
 * mirroring glibc (rt_sigreturn does not return, so they are never executed).
 */
__asm__(
"       .text\n"
"       .balign 16\n"
"       .globl tst_restorer\n"
"       .type  tst_restorer, %function\n"
"tst_restorer:\n"
"       li    r31, " XSTR(__NR_rt_sigreturn) "\n"
"       kcall\n"
"       illop\n"
"       illop\n"
"       .size tst_restorer, .-tst_restorer\n");

void tst_restorer(void);

static volatile sig_atomic_t handler_ran;

static void handler(int sig)
{
    handler_ran = 1;
}

/* Runs in the child: install `ka` for SIGUSR1, raise it, return through it. */
static int run_case(struct kernel_sigaction *ka)
{
    handler_ran = 0;

    if (syscall(__NR_rt_sigaction, SIGUSR1, ka, NULL, sizeof(ka->sa_mask))) {
        fprintf(stderr, "rt_sigaction: %s\n", strerror(errno));
        return 2;
    }

    /*
     * If the handler returns to a bogus RA we die here rather than below, so
     * reaching the check at all is already most of the test.
     */
    raise(SIGUSR1);

    return handler_ran ? 0 : 3;
}

static int failures;

/* Fork, run `ka`'s case in the child, and report how the child came back. */
static void expect_returns(const char *what, struct kernel_sigaction *ka)
{
    pid_t pid = fork();
    int status;

    if (pid == 0) {
        _exit(run_case(ka));
    }
    if (pid < 0) {
        printf("FAIL: %s: fork: %s\n", what, strerror(errno));
        failures++;
        return;
    }
    if (waitpid(pid, &status, 0) != pid) {
        printf("FAIL: %s: waitpid: %s\n", what, strerror(errno));
        failures++;
        return;
    }

    if (WIFSIGNALED(status)) {
        printf("FAIL: %s: killed by signal %d (%s) -- the handler returned to "
               "a bad address\n", what, WTERMSIG(status),
               strsignal(WTERMSIG(status)));
        failures++;
    } else if (!WIFEXITED(status)) {
        printf("FAIL: %s: child neither exited nor was signalled\n", what);
        failures++;
    } else if (WEXITSTATUS(status) == 3) {
        printf("FAIL: %s: returned from raise() without running the handler\n",
               what);
        failures++;
    } else if (WEXITSTATUS(status) != 0) {
        printf("FAIL: %s: child exited %d\n", what, WEXITSTATUS(status));
        failures++;
    } else {
        printf("ok: %s\n", what);
    }
}

int main(void)
{
    struct kernel_sigaction ka;

    /*
     * No SA_RESTORER: the handler must come back through the sigtramp page
     * linux-user builds.  sa_restorer is deliberately left as garbage -- the
     * kernel ignores the field entirely when the flag is clear, and a zero
     * there would let a still-broken linux-user look like it works on hosts
     * where address 0 happens to be mapped.
     */
    memset(&ka, 0, sizeof(ka));
    ka.k_sa_handler = handler;
    ka.sa_restorer = (void *)0xdeadbeefUL;
    expect_returns("handler with no SA_RESTORER returns via the sigtramp page",
                   &ka);

    /* SA_RESTORER: the guest's own restorer must still be honoured. */
    memset(&ka, 0, sizeof(ka));
    ka.k_sa_handler = handler;
    ka.sa_flags = SA_RESTORER;
    ka.sa_restorer = tst_restorer;
    expect_returns("handler with SA_RESTORER returns via sa_restorer", &ka);

    /* And the ordinary glibc path, which always supplies a restorer. */
    {
        struct sigaction sa;

        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = handler;
        if (sigaction(SIGUSR1, &sa, NULL)) {
            printf("FAIL: sigaction: %s\n", strerror(errno));
            failures++;
        } else {
            handler_ran = 0;
            raise(SIGUSR1);
            if (!handler_ran) {
                printf("FAIL: glibc sigaction(): handler did not run\n");
                failures++;
            } else {
                printf("ok: glibc sigaction() handler returns\n");
            }
        }
    }

    if (failures) {
        printf("test-sigreturn: %d failure(s)\n", failures);
        return 1;
    }

    printf("test-sigreturn: PASS\n");
    return 0;
}
