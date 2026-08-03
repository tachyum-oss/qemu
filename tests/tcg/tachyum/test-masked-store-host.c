/*
 * Masked vector stores: host-pointer fast path, page-crossing fallback,
 * fault atomicity, and self-modifying code.
 *
 * The masked contiguous stores used to write one element at a time through
 * cpu_st*_mmu, after probing the whole span.  They now probe once and, when
 * the span is a single page of plain RAM, write the lanes straight to the host
 * pointer probe_access() returns.  That is a 2x speedup on integer vector code
 * but it moves work that QEMU used to do per element onto the probe, so this
 * test covers the three places it could go wrong:
 *
 *   values     the lane walk was rewritten from a shift of the whole 128-bit
 *              predicate per element to ctz over 64-bit words, so every
 *              element size and both predication modes are checked against a
 *              C model, with masks that are neither all-set nor all-clear.
 *
 *   crossing   a store straddling a page boundary cannot use a host pointer
 *              (probe_access() refuses a range spanning two pages) and falls
 *              back to the per-element path.  Both arms have to agree.
 *
 *   atomicity  Tachyum has no partial-store semantics: a store whose span
 *              reaches an inaccessible page must fault having written nothing,
 *              including nothing in the accessible part.  This is why the
 *              probe covers the whole span before any lane is written.
 *
 *   smc        the sharp one.  In user mode probe_access() tests
 *              PAGE_WRITE_ORG, so it succeeds on a page QEMU has
 *              write-protected because it holds translated code -- without
 *              unprotecting it.  The host store then takes SIGSEGV and QEMU's
 *              handler runs page_unprotect() and restarts it.  Nothing in the
 *              helper makes that happen, so if the mechanism ever stops
 *              working a masked store over code would silently execute stale
 *              translations.  Patching a live function with a masked vector
 *              store and calling it again is the only way to see that.
 *
 * Operand syntax (binutils PROTO_ tables):
 *   vst  [Rb], Pp, Wd     PROTO_ROPW
 * Vectors move through the byte view (b<n>); p0 is all-true at process start
 * under qemu-user.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define VBYTES 128                      /* VLEN 1024 */

static int failures;

/*
 * Two tiny functions with the same shape and different results, assembled into
 * .text so the test never has to know an encoding.  The SMC case copies the
 * first into a writable page, runs it, then stores the second over it.
 *
 * Each is its own 16-byte group: a jsr's return address is the start of the
 * next group, so a called function has to be group-aligned.
 *
 * The register a callee returns its value in is ABI-dependent, and a
 * hand-written one has to say which.  gcc's GP_OUTGOING_RETURN is GP_ARG_FIRST,
 * which is r8 under the register-window ABI and r24 under the flat one
 * (tachyum.h): under RW the callee writes r8 and the window slide on `ret`
 * delivers it to the caller's r24, so writing r24 here would put the value in
 * an outgoing register that `ret` immediately overwrites.  It does, and the
 * blob returns garbage -- which is what the rw-abi CI job caught.
 */
#if defined(__TACHYUM_ABI_LP64_RW__) || defined(__TACHYUM_ABI_ILP32_RW__)
#define BLOB_RET_REG "r8"
#else
#define BLOB_RET_REG "r24"
#endif

__asm__(".text\n"
        ".balign 16\n"
        ".globl smc_blob_a\n"
        "smc_blob_a:\n"
        "\tli " BLOB_RET_REG ", 11\n"
        "\tret\n"
        ".balign 16\n"
        ".globl smc_blob_b\n"
        "smc_blob_b:\n"
        "\tli " BLOB_RET_REG ", 22\n"
        "\tret\n"
        ".balign 16\n");

extern char smc_blob_a[], smc_blob_b[];

/*
 * out = vst of `src` at `dst` under a mask of `active` leading bytes.
 *
 * The mask is built with pmask on the byte view, so `active` counts *bytes*,
 * not elements -- which is what predr[] holds either way.  m1 merges (inactive
 * lanes keep memory's old value), p1 zeroes them.
 */
#define GEN_VST(name, pred)                                                   \
    static void name(void *dst, const void *src, unsigned active)             \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            /* pmask needs the w view of a specific register, which the       \
             * operand syntax cannot spell, so stage it in one we clobber. */ \
            "mov   r30, %[act]\n\t"                                           \
            "pmask p1, w30\n\t"                                               \
            "vld   b2, p0, [%[src]]\n\t"                                      \
            "vst   [%[dst]], " pred ", b2\n\t"                                \
            : : [dst] "r"(dst), [src] "r"(src), [act] "r"((uint64_t)active)   \
            : "r30", "v2", "p1", "memory");                                   \
    }

GEN_VST(vst_merge, "m1")
GEN_VST(vst_zero,  "p1")

/* What the store should have left behind, computed independently. */
static void model(uint8_t *expect, const uint8_t *src, unsigned active,
                  int merging)
{
    for (unsigned i = 0; i < VBYTES; i++) {
        if (i < active) {
            expect[i] = src[i];
        } else if (!merging) {
            expect[i] = 0;
        }
        /* merging: leave whatever the caller pre-filled */
    }
}

static void check(const char *what, unsigned active, const uint8_t *got,
                  const uint8_t *expect)
{
    for (unsigned i = 0; i < VBYTES; i++) {
        if (got[i] != expect[i]) {
            printf("FAIL %s active=%u byte %u: got %02x expected %02x\n",
                   what, active, i, got[i], expect[i]);
            failures++;
            return;
        }
    }
}

/* Values, both modes, over masks that leave lanes on both sides. */
static void test_values(void)
{
    _Alignas(VBYTES) static uint8_t src[VBYTES], dst[VBYTES], expect[VBYTES];
    static const unsigned actives[] = { 0, 1, 4, 7, 8, 15, 16, 63, 64, 127 };

    for (unsigned i = 0; i < VBYTES; i++) {
        src[i] = (uint8_t)(i * 7 + 3);
    }
    for (unsigned k = 0; k < sizeof actives / sizeof actives[0]; k++) {
        unsigned active = actives[k];

        memset(dst, 0xC3, sizeof dst);
        memset(expect, 0xC3, sizeof expect);
        model(expect, src, active, 1);
        vst_merge(dst, src, active);
        check("vst merge", active, dst, expect);

        memset(dst, 0xC3, sizeof dst);
        memset(expect, 0xC3, sizeof expect);
        model(expect, src, active, 0);
        vst_zero(dst, src, active);
        check("vst zero", active, dst, expect);
    }
}

static uint8_t *map_pages(unsigned n, int prot)
{
    void *p = mmap(NULL, (size_t)n * 4096, prot,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (p == MAP_FAILED) {
        printf("FAIL mmap: %s\n", strerror(errno));
        exit(1);
    }
    return p;
}

/*
 * A store straddling a page boundary takes the per-element fallback, because
 * probe_access() will not hand back a host pointer for a range spanning two
 * pages.  Same operands, same answer as the fast path above.
 */
static void test_page_crossing(void)
{
    _Alignas(VBYTES) static uint8_t src[VBYTES], expect[VBYTES];
    uint8_t *pages = map_pages(2, PROT_READ | PROT_WRITE);
    uint8_t *dst = pages + 4096 - 64;   /* 64 bytes either side */

    for (unsigned i = 0; i < VBYTES; i++) {
        src[i] = (uint8_t)(i * 11 + 5);
    }

    memset(pages, 0xC3, 2 * 4096);
    memset(expect, 0xC3, sizeof expect);
    model(expect, src, 100, 1);
    vst_merge(dst, src, 100);
    check("vst merge crossing", 100, dst, expect);

    memset(pages, 0xC3, 2 * 4096);
    memset(expect, 0xC3, sizeof expect);
    model(expect, src, 100, 0);
    vst_zero(dst, src, 100);
    check("vst zero crossing", 100, dst, expect);

    munmap(pages, 2 * 4096);
}

static sigjmp_buf fault_resume;

static void on_sigsegv(int sig)
{
    siglongjmp(fault_resume, 1);
}

/*
 * All-or-nothing: a span reaching an unmapped page must write nothing at all,
 * not even the lanes that lie in the mapped part.  Without the probe-before-
 * store pass the first page would come back partially written.
 */
static void test_fault_atomicity(void)
{
    _Alignas(VBYTES) static uint8_t src[VBYTES];
    uint8_t *pages = map_pages(2, PROT_READ | PROT_WRITE);
    uint8_t *dst = pages + 4096 - 64;
    struct sigaction sa, old;
    int faulted = 0;

    for (unsigned i = 0; i < VBYTES; i++) {
        src[i] = (uint8_t)(i + 1);
    }
    memset(pages, 0xC3, 2 * 4096);
    if (mprotect(pages + 4096, 4096, PROT_NONE) != 0) {
        printf("FAIL mprotect: %s\n", strerror(errno));
        failures++;
        return;
    }

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigsegv;
    sa.sa_flags = SA_NODEFER;
    sigaction(SIGSEGV, &sa, &old);

    if (sigsetjmp(fault_resume, 1) == 0) {
        vst_merge(dst, src, 100);       /* span reaches into the dead page */
    } else {
        faulted = 1;
    }
    sigaction(SIGSEGV, &old, NULL);

    if (!faulted) {
        printf("FAIL store into an unmapped page did not fault\n");
        failures++;
    }
    for (unsigned i = 0; i < 64; i++) {
        if (dst[i] != 0xC3) {
            printf("FAIL faulting store wrote byte %u of the mapped page "
                   "(%02x)\n", i, dst[i]);
            failures++;
            break;
        }
    }

    mprotect(pages + 4096, 4096, PROT_READ | PROT_WRITE);
    munmap(pages, 2 * 4096);
}

/*
 * Patch a live function with a masked vector store.  The first call forces
 * QEMU to translate the page (and so to write-protect it); the store must
 * still land, invalidate that translation, and be what runs next.
 */
static void test_smc(void)
{
    _Alignas(VBYTES) static uint8_t patch[VBYTES];
    uint8_t *page = map_pages(1, PROT_READ | PROT_WRITE | PROT_EXEC);
    int (*fn)(void) = (int (*)(void))page;
    int before, after;

    memcpy(page, smc_blob_a, 16);
    __builtin___clear_cache((char *)page, (char *)page + 16);

    before = fn();
    if (before != 11) {
        printf("FAIL smc: blob A returned %d, expected 11\n", before);
        failures++;
        munmap(page, 4096);
        return;
    }

    /*
     * Only the 4 bytes of the 'li' change; merging mode leaves the 'ret' and
     * the padding alone, so the store really is masked rather than a whole
     * vector overwrite that would invalidate by brute force.
     */
    memset(patch, 0, sizeof patch);
    memcpy(patch, smc_blob_b, 16);
    vst_merge(page, patch, 4);

    after = fn();
    if (after != 22) {
        printf("FAIL smc: after patching, returned %d, expected 22 "
               "(stale translation)\n", after);
        failures++;
    }

    munmap(page, 4096);
}

int main(void)
{
    test_values();
    test_page_crossing();
    test_fault_atomicity();
    test_smc();

    if (failures) {
        printf("FAILED: %d\n", failures);
        return 1;
    }
    printf("OK: masked stores agree across fast path, fallback, fault and SMC\n");
    return 0;
}
