/*
 * Tachyum masked-store fault-atomicity test -- issue #368.
 *
 * The ISA has no partial-completion semantics: a vector store that faults
 * part-way through must leave guest memory exactly as it was, not with the
 * lanes ahead of the faulting one already written.  A masked store cannot get
 * that for free the way a scalar one does -- it touches many locations, and the
 * faulting instruction is restarted from the top, so a lane written before the
 * fault is written twice while its neighbours are never written at all.  The
 * implementation has to validate every location it will write *before* it
 * writes any of them.
 *
 * The test arms the second of two pages PROT_NONE and places the store so that
 * its first lanes land in the first page and its last lanes in the armed one.
 * The SIGSEGV handler jumps out rather than unprotecting and returning -- a
 * restart would complete the store and erase the evidence -- and the part of
 * the first page the store covers is then checked to be untouched.  Anything
 * written there is a lane that was committed before the fault.
 *
 * Covered:
 *   vst   contiguous          -- already all-or-nothing, kept as the control
 *   vstd  compacting          -- issue #368
 *   vsts  strided             -- issue #368
 *   mst   matrix, 2D region   -- issue #368, plain and transposed
 *
 * Only the predicated modes are covered, and deliberately so.  Under p0 (and
 * m0, a single element) the store is expanded inline by the translator with no
 * pre-probe, for every member of the family; a replay then rewrites the same
 * values to the same addresses, so a partial run is not observable from the
 * guest's own memory.  mst is the exception -- its probe covers the p0 region
 * too, since it is a helper call either way -- so p0 is checked there.
 *
 * Operand syntax (from the binutils PROTO_ tables):
 *   vst   [Rb], Pp, Wd            PROTO_ROPW
 *   vstd  [Rb], Pp, Wd            PROTO_ROPW  -- compacting store
 *   vsts  [Rb, Ra], Pp, Wd        PROTO_RRPW  -- Ra = stride, in elements
 *   mst16 [Rb, Ra], Pp, Wd        PROTO_RRPB  -- Ra = row pitch, in bytes
 *   vltz  Pd, Pp, Ba              PROTO_PPB   -- one predicate bit per byte
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* Widest vector = 1024 bits = 128 bytes. */
#define VBYTES 128

/* "this location was not written" */
#define FILL 0xAA

/* Row pitch handed to mst: rows sit back to back, so the region is contiguous. */
#define MST_PITCH 16

static int failures;

/*
 * p1 is built from the sign bits of pat[] through the byte view of vltz.  Every
 * byte is negative, so every lane of every element view is active: the store
 * writes the whole of the region it nominally spans, which is what puts the
 * most lanes ahead of the faulting one.
 */
static _Alignas(VBYTES) int8_t  pat[VBYTES];
static _Alignas(VBYTES) uint8_t src[VBYTES];

#define VCLOBBER "v0", "v3", "p1", "memory"

/*
 * Each stub sets p1 up, loads the source vector and runs one store against
 * `base`.  b0 is the byte view of the same register the w-view stores read.
 */
#define GEN_VST_CASE(name, body)                                        \
    static void name(void *base)                                        \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "vld  b3, p0, [%[pat]]\n\t"                                 \
            "vltz p1, p0, b3\n\t"                                       \
            "vld  b0, p0, [%[src]]\n\t"                                 \
            body                                                        \
            : : [base] "r"(base), [src] "r"(src), [pat] "r"(pat)        \
            : "r30", VCLOBBER);                                         \
    }

GEN_VST_CASE(vst_p1,  "vst  [%[base]], p1, w0\n\t")
GEN_VST_CASE(vst_m1,  "vst  [%[base]], m1, w0\n\t")
GEN_VST_CASE(vstd_p1, "vstd [%[base]], p1, w0\n\t")
GEN_VST_CASE(vstd_m1, "vstd [%[base]], m1, w0\n\t")
GEN_VST_CASE(vsts_p1, "li r30, 2\n\tvsts %[base], r30, p1, w0\n\t")
GEN_VST_CASE(vsts_m1, "li r30, 2\n\tvsts %[base], r30, m1, w0\n\t")

#define GEN_MST_CASE(name, mnem, pred)                                  \
    static void name(void *base)                                        \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "vld  b3, p0, [%[pat]]\n\t"                                 \
            "vltz p1, p0, b3\n\t"                                       \
            "vld  b0, p0, [%[src]]\n\t"                                 \
            mnem " [%[base], %[g]], " pred ", w0\n\t"                   \
            : : [base] "r"(base), [src] "r"(src), [pat] "r"(pat),       \
                [g] "r"((unsigned long)MST_PITCH)                       \
            : VCLOBBER);                                                \
    }

GEN_MST_CASE(mst_p0,  "mst16",  "p0")
GEN_MST_CASE(mst_p1,  "mst16",  "p1")
GEN_MST_CASE(mst_m1,  "mst16",  "m1")
GEN_MST_CASE(mstt_p0, "mst16t", "p0")
GEN_MST_CASE(mstt_p1, "mst16t", "p1")
GEN_MST_CASE(mstt_m1, "mst16t", "m1")

/*
 * How far the base is placed below the armed page, i.e. how much of the store
 * lands in mapped memory before the first lane that faults.
 *
 *   CONTIG   vst/vstd write vec_size bytes from the base; half and half
 *   STRIDED  vsts with a stride of 2 elements spans twice that, so one whole
 *            vector's worth of bytes still leaves half the lanes past the guard
 *   MATRIX   mst16 at a pitch of 16 covers rows*16 == vec_size contiguous bytes
 */
enum shape { CONTIG, STRIDED, MATRIX };

static const struct stcase {
    const char *name;
    void (*run)(void *base);
    enum shape shape;
} cases[] = {
    { "vst  p1", vst_p1,   CONTIG  },
    { "vst  m1", vst_m1,   CONTIG  },
    { "vstd p1", vstd_p1,  CONTIG  },
    { "vstd m1", vstd_m1,  CONTIG  },
    { "vsts p1", vsts_p1,  STRIDED },
    { "vsts m1", vsts_m1,  STRIDED },
    { "mst16  p0", mst_p0,  MATRIX },
    { "mst16  p1", mst_p1,  MATRIX },
    { "mst16  m1", mst_m1,  MATRIX },
    { "mst16t p0", mstt_p0, MATRIX },
    { "mst16t p1", mstt_p1, MATRIX },
    { "mst16t m1", mstt_m1, MATRIX },
};

/* Runtime vector width in bytes: vld/vst move exactly env->vec_size bytes. */
static unsigned vec_bytes(void)
{
    _Alignas(VBYTES) unsigned char ones[VBYTES], buf[VBYTES];
    unsigned n = 0;

    memset(ones, 0xff, sizeof ones);
    memset(buf, 0, sizeof buf);
    __asm__ __volatile__(
        "vld b0, p0, [%[src]]\n\t"
        "vst [%[dst]], p0, b0\n\t"
        : : [dst] "r"(buf), [src] "r"(ones) : "memory", "v0");
    while (n < VBYTES && buf[n]) {
        n++;
    }
    return n;
}

static size_t page_size;
static unsigned char *region;   /* two pages; the second one gets armed */
static unsigned char *guard;
static sigjmp_buf escape;
static volatile int faulted;

/*
 * Jump out rather than unprotect-and-return: returning restarts the store, it
 * completes, and the memory it left behind on the faulting run is overwritten
 * -- exactly the evidence this test is after.
 */
static void segv_handler(int sig, siginfo_t *si, void *uc)
{
    (void)sig;
    (void)si;
    (void)uc;
    faulted = 1;
    siglongjmp(escape, 1);
}

static void fail(const char *name, const char *why)
{
    printf("FAIL %-11s : %s\n", name, why);
    failures++;
}

/*
 * One case, run twice.
 *
 * Unarmed, based well inside the mapped page: the store must actually write
 * something, or the armed run below would pass for the wrong reason.
 *
 * Armed, based `pre` bytes below the guard page: the store must fault, and
 * every byte of [base, guard) -- the part of its region that is mapped, and so
 * the part a lane-by-lane implementation would have written before faulting --
 * must still hold FILL.
 */
static void run_case(const struct stcase *C, unsigned vb)
{
    unsigned pre = C->shape == STRIDED ? vb : vb / 2;
    unsigned char *base;

    memset(region, FILL, page_size);
    base = region;
    faulted = 0;
    if (sigsetjmp(escape, 1) == 0) {
        C->run(base);
    }
    if (faulted) {
        fail(C->name, "faulted with the guard page unarmed");
        return;
    }
    for (unsigned i = 0; ; i++) {
        if (i == pre) {
            fail(C->name, "wrote nothing -- the case stores no lane at all");
            return;
        }
        if (region[i] != FILL) {
            break;
        }
    }

    memset(region, FILL, 2 * page_size);
    base = guard - pre;
    faulted = 0;
    if (mprotect(guard, page_size, PROT_NONE) < 0) {
        perror("mprotect");
        failures++;
        return;
    }
    if (sigsetjmp(escape, 1) == 0) {
        C->run(base);
    }
    if (mprotect(guard, page_size, PROT_READ | PROT_WRITE) < 0) {
        perror("mprotect");
        failures++;
        return;
    }
    if (!faulted) {
        fail(C->name, "no fault -- the store did not reach the armed page");
        return;
    }
    for (unsigned i = 0; i < pre; i++) {
        if (base[i] != FILL) {
            printf("FAIL %-11s : byte %u of %u was stored before the fault "
                   "(0x%02x)\n", C->name, i, pre, base[i]);
            failures++;
            return;
        }
    }
    printf("ok   %-11s : faulted with %u mapped bytes left untouched\n",
           C->name, pre);
}

int main(void)
{
    const unsigned vb = vec_bytes();
    struct sigaction sa;

    page_size = sysconf(_SC_PAGESIZE);
    printf("vector width: %u bytes, page size: %zu bytes\n", vb, page_size);

    memset(pat, 0xff, sizeof pat);      /* every lane active */
    for (unsigned i = 0; i < VBYTES; i++) {
        src[i] = (uint8_t)(i + 1);      /* never FILL, never 0 */
    }

    region = mmap(NULL, 2 * page_size, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (region == MAP_FAILED) {
        perror("mmap");
        return 2;
    }
    guard = region + page_size;

    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = segv_handler;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    if (sigaction(SIGSEGV, &sa, NULL) < 0) {
        perror("sigaction");
        return 2;
    }

    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        /*
         * The matrix instructions are defined only at UVCR.VL = 3 and fault as
         * illegal below it, so they are skipped on a narrower build.
         */
        if (cases[i].shape == MATRIX && vb != VBYTES) {
            printf("skip %-11s : matrix ops need a 1024-bit vector\n",
                   cases[i].name);
            continue;
        }
        run_case(&cases[i], vb);
    }

    if (failures) {
        printf("FAILED: %d case(s)\n", failures);
        return 1;
    }
    printf("OK\n");
    return 0;
}
