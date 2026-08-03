/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Tachyum failed store-conditional fault test -- issue #446.
 *
 * A store-conditional whose reservation does not match completes as a failure
 * (Rd = 1) without storing anything.  It still forms and checks the store's
 * address, though: the reservation itself is tracked by *physical* address, so
 * the translation has to happen before the comparison can be made at all, and a
 * fault in that translation cannot be conditional on the comparison's outcome.
 * The gdb simulator's stc/strc executor agrees -- it checks alignment and does
 * the store-intent page walk unconditionally, ahead of the lock check that
 * decides success -- and RISC-V models its own SC the same way ("for the
 * purposes of memory protection, a failed SC.W may be treated like a store").
 *
 * translate.c used to return Rd = 1 out of a brcond with no memory access on
 * that arm, so a failed stc to an unmapped, read-only or misaligned address was
 * silent.  This test drives each of those and expects the fault.
 *
 * The reservation is made to mismatch simply by not arming one: every stc
 * clears it, and the address a test uses is never the one a preceding lld read.
 *
 * The suite also pins the behaviour that must *not* change: a matched pair
 * still stores, and a mismatched stc to a perfectly good address still fails
 * quietly without touching memory.
 */

#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int failures;
static sigjmp_buf jump_buf;
static volatile int caught;

static void handler(int sig, siginfo_t *si, void *uc)
{
    caught = sig;
    siglongjmp(jump_buf, 1);
}

/*
 * One entry per store-conditional width.  Each carries the two mnemonics that
 * share the translator (stc, and the release form strc, which differ only in
 * the barrier) plus the natural alignment the ISA requires of it.
 */
typedef uint64_t (*stc_fn)(volatile void *addr, uint64_t val);

#define DEFINE_STC(name, mnemonic)                                          \
    static uint64_t name(volatile void *addr, uint64_t val)                 \
    {                                                                       \
        uint64_t res;                                                       \
        __asm__ __volatile__(mnemonic " %[res], [%[addr]], %[val]"          \
                             : [res] "=r"(res)                              \
                             : [addr] "r"(addr), [val] "r"(val)             \
                             : "memory");                                   \
        return res;                                                         \
    }

DEFINE_STC(stc_b, "stcb")
DEFINE_STC(stc_h, "stch")
DEFINE_STC(stc_w, "stcw")
DEFINE_STC(stc_l, "stcl")
DEFINE_STC(strc_b, "strcb")
DEFINE_STC(strc_h, "strch")
DEFINE_STC(strc_w, "strcw")
DEFINE_STC(strc_l, "strcl")

static uint64_t lld_l(volatile void *addr)
{
    uint64_t res;
    __asm__ __volatile__("lldl %[res], [%[addr]]"
                         : [res] "=r"(res) : [addr] "r"(addr) : "memory");
    return res;
}

static const struct {
    const char *name;
    stc_fn fn;
    unsigned size;
} variants[] = {
    { "stcb",  stc_b,  1 },
    { "stch",  stc_h,  2 },
    { "stcw",  stc_w,  4 },
    { "stcl",  stc_l,  8 },
    { "strcb", strc_b, 1 },
    { "strch", strc_h, 2 },
    { "strcw", strc_w, 4 },
    { "strcl", strc_l, 8 },
};

static void check(const char *what, const char *name, long got, long want)
{
    if (got != want) {
        printf("FAIL %s %s: got %ld, want %ld\n", name, what, got, want);
        failures++;
    }
}

/* Run one store-conditional, reporting the signal it took (0 for none). */
static int run(stc_fn fn, volatile void *addr, uint64_t val, uint64_t *res)
{
    uint64_t r = 0;

    caught = 0;
    if (sigsetjmp(jump_buf, 1) == 0) {
        r = fn(addr, val);
    }
    if (res) {
        *res = r;
    }
    return caught;
}

int main(void)
{
    long page_size = sysconf(_SC_PAGESIZE);
    struct sigaction sa;
    char *region;
    char *ok_page, *none_page, *ro_page;
    unsigned i;

    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);

    region = mmap(NULL, 3 * page_size, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (region == MAP_FAILED) {
        perror("mmap");
        return 2;
    }
    ok_page = region;
    none_page = region + page_size;
    ro_page = region + 2 * page_size;

    for (i = 0; i < sizeof(variants) / sizeof(variants[0]); i++) {
        const char *name = variants[i].name;
        stc_fn fn = variants[i].fn;
        unsigned size = variants[i].size;
        volatile uint64_t *slot = (volatile uint64_t *)ok_page;
        uint64_t res;

        /* A matched pair still succeeds and still stores. */
        *slot = 0;
        (void)lld_l(slot);
        check("matched signal", name, run(fn, slot, 0x5a, &res), 0);
        check("matched result", name, (long)res, 0);
        check("matched store", name, (long)*slot, 0x5a);

        /* A mismatched one to a good address still fails quietly. */
        *slot = 0x77;
        check("mismatched signal", name, run(fn, slot, 0x5a, &res), 0);
        check("mismatched result", name, (long)res, 1);
        check("mismatched store", name, (long)*slot, 0x77);

        /* Unmapped: the failed store-conditional must fault like a store. */
        if (mprotect(none_page, page_size, PROT_NONE)) {
            perror("mprotect PROT_NONE");
            return 2;
        }
        check("unmapped", name, run(fn, none_page, 0x5a, NULL), SIGSEGV);
        if (mprotect(none_page, page_size, PROT_READ | PROT_WRITE)) {
            perror("mprotect rw");
            return 2;
        }

        /* Read-only: likewise, the write permission is still enforced. */
        if (mprotect(ro_page, page_size, PROT_READ)) {
            perror("mprotect PROT_READ");
            return 2;
        }
        check("read-only", name, run(fn, ro_page, 0x5a, NULL), SIGSEGV);
        if (mprotect(ro_page, page_size, PROT_READ | PROT_WRITE)) {
            perror("mprotect rw");
            return 2;
        }

        /* Misaligned: byte-wide forms have no requirement to violate. */
        if (size > 1) {
            check("misaligned", name,
                  run(fn, ok_page + size - 1, 0x5a, NULL), SIGBUS);
        }
    }

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures != 0;
}
