/*
 * Thread stack layout test: SP and the register-window stack pointer (CSR_RSP).
 *
 * Tachyum keeps two stacks per thread inside one region: the ordinary data
 * stack, addressed by SP, growing down from the top of the region, and the
 * register-window spill stack, addressed by CSR_RSP, growing up from the low
 * end.  Positioning RSP therefore needs the size of the region, which only
 * clone3() supplies; legacy clone(2) passes just the stack top.
 *
 * arch/tachyum/kernel/process.c:copy_thread() consequently repositions RSP only
 * when args->stack_size is non-zero, and otherwise leaves it as inherited from
 * the parent.  linux-user used to compute `newsp - stack_size + 16`
 * unconditionally instead, so a clone(2)-created child got RSP = newsp + 16 --
 * pointing just *above* its own SP, where the first register-window push both
 * breaks the RSP < SP invariant and trips the guard in helper_save_regs_push()
 * (issue #339).
 *
 * Which of the two paths pthread_create() takes is a property of the libc, not
 * of this test: glibc defines HAVE_CLONE3_WRAPPER for the register-window ABI
 * only (sysdeps/unix/sysv/linux/tachyum/sysdep.h), so an lp64-rw build reaches
 * clone3() and an lp64-flat build reaches clone(2).  Rather than hard-code one,
 * the test states the invariant both must satisfy: whatever the child's RSP is,
 * it has to be usable -- below the child's own SP, and either repositioned into
 * the child's own region (clone3()) or left exactly as inherited (clone(2)).
 *
 * SP is checked against the same region, which is what catches the converse
 * mistake: clone3() states the *low* end of the region plus its size, and both
 * kernel and linux-user derive SP as stack + stack_size.  A caller that hands
 * clone3() an already-converted stack top gets that conversion applied twice
 * and lands SP a whole region above the thread's own stack -- far enough to
 * scribble on another thread's stack rather than fault (glibc did exactly this
 * in sysdeps/tachyum/nptl/allocatestack.c).
 */

#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#define NTHREADS 4

static inline uint64_t read_rsp(void)
{
    uint64_t v;
    __asm__ __volatile__("mfs %0, rsp" : "=r"(v));
    return v;
}

static inline uint64_t read_sp(void)
{
    uint64_t v;
    __asm__ __volatile__("mov %0, sp" : "=r"(v));
    return v;
}

static uint64_t main_rsp;
static int failures;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static void report(const char *who, const char *what, int ok, const char *hint)
{
    pthread_mutex_lock(&lock);
    printf("%-10s %-56s : %s\n", who, what, ok ? "PASS" : "FAIL");
    if (!ok) {
        printf("           !! %s\n", hint);
        failures++;
    }
    pthread_mutex_unlock(&lock);
}

/* The stack region glibc allocated for this thread, guard page excluded. */
static int own_stack(uint64_t *lo, uint64_t *hi)
{
    pthread_attr_t attr;
    void *base;
    size_t size;

    if (pthread_getattr_np(pthread_self(), &attr) != 0
        || pthread_attr_getstack(&attr, &base, &size) != 0) {
        return -1;
    }
    *lo = (uint64_t)(uintptr_t)base;
    *hi = *lo + size;
    return 0;
}

static void *worker(void *arg)
{
    char name[16], what[80];
    uint64_t rsp = read_rsp();
    uint64_t sp = read_sp();
    uint64_t lo, hi;
    int repositioned, inherited;

    snprintf(name, sizeof(name), "thread %d", (int)(intptr_t)arg);

    if (own_stack(&lo, &hi) != 0) {
        report(name, "pthread_getattr_np", 0, "cannot read own stack bounds");
        return NULL;
    }

    /*
     * SP must be inside this thread's own region.  It lands one region too
     * high if the stack passed to clone3() was already converted to the top.
     */
    snprintf(what, sizeof(what), "sp=0x%016llx in [0x%llx,0x%llx)",
             (unsigned long long)sp, (unsigned long long)lo,
             (unsigned long long)hi);
    report(name, what, sp >= lo && sp < hi,
           "the child's SP must lie in the stack region clone3() was given; "
           "SP = stack + stack_size, so a pre-converted stack top counts twice");

    /*
     * RSP is either repositioned into this region (clone3(), which states the
     * region size) or inherited unchanged (clone(2), which does not).  A
     * repositioned RSP grows up towards this thread's SP and so must sit below
     * it -- that is the #339 invariant.  An inherited one still addresses the
     * parent's region and so says nothing about this thread's SP; the kernel
     * leaves it that way, and only the flat ABI, which never spills a window,
     * can live with it.
     */
    repositioned = rsp >= lo && rsp < hi;
    inherited = rsp == main_rsp;
    snprintf(what, sizeof(what), "rsp=0x%016llx %s", (unsigned long long)rsp,
             repositioned ? (rsp < sp ? "in own region, below sp"
                                      : "in own region, ABOVE sp")
             : inherited ? "inherited from parent" : "stray");
    report(name, what, repositioned ? rsp < sp : inherited,
           "clone(2) supplies no stack size, so RSP must be left as inherited; "
           "clone3() does, so RSP must start at the low end of the child's "
           "own region -- and never above the child's SP");

    return NULL;
}

int main(void)
{
    pthread_t t[NTHREADS];
    char what[80];
    uint64_t sp = read_sp();
    int i;

    main_rsp = read_rsp();
    snprintf(what, sizeof(what), "rsp=0x%016llx below sp=0x%016llx",
             (unsigned long long)main_rsp, (unsigned long long)sp);
    report("main", what, main_rsp < sp,
           "the initial thread's register-window stack must start at the low "
           "end of its stack region and grow up towards SP");

    for (i = 0; i < NTHREADS; i++) {
        if (pthread_create(&t[i], NULL, worker, (void *)(intptr_t)i) != 0) {
            printf("FAILED: pthread_create\n");
            return 1;
        }
    }
    for (i = 0; i < NTHREADS; i++) {
        pthread_join(t[i], NULL);
    }

    if (failures) {
        printf("FAILED: %d/%d checks\n", failures, 2 * NTHREADS + 1);
        return 1;
    }
    printf("OK: %d/%d checks\n", 2 * NTHREADS + 1, 2 * NTHREADS + 1);
    return 0;
}
