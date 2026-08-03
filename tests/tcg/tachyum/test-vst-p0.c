/*
 * Tachyum vst / vsta unpredicated (p0) full-vector store test (issue #439).
 *
 * translate_VST()'s p0 arm copies the register to memory in chunks: it used to
 * emit MO_64 ones (16 guest stores per VLEN-1024 vector), and now emits MO_128
 * ones (8), which is what the mirror-image load arms in translate_VLD() and
 * translate_VLDD() already did.  Widening a chunk moves two things that the
 * chunk size is not supposed to be able to move, so both are pinned here:
 *
 *   bytes      a p0 store writes exactly the live vector, in order, and
 *              nothing else -- whatever the chunk size, whatever element view
 *              the mnemonic names, and at any base the instruction accepts.
 *              The interesting bases are the ones that are element-aligned but
 *              *not* chunk-aligned: a chunk that demanded its own natural
 *              alignment would fault on them, and one that mis-scaled its
 *              per-chunk offset would land the bytes in the wrong place.
 *
 *   alignment  the requirement belongs to the base address, so the translator
 *              puts it on the first chunk only.  Drop it and vsta stops
 *              enforcing VEC_ALIGN; widen it to the chunk and vst starts
 *              rejecting bases it must accept.  Both directions are checked,
 *              and a rejected store must have written nothing at all -- the
 *              check has to happen before the first chunk commits.
 *
 * Element size cannot change a contiguous full-vector store, so all four views
 * are compared against the same byte copy; that equivalence is itself the
 * check.  m0 (element 0 only) rides along to keep the sibling arms of the same
 * switch honest.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   vst  [Rb], Pp, Wd    PROTO_ROPW    -- vsta is the VEC_ALIGN-enforcing form
 * Vectors move through the byte view (b<n>); p0 is all-true at process start
 * under qemu-user.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Widest vector is VLEN 1024 = 128 bytes. */
#define VBYTES 128

/* Alignment vsta/vlda enforce on the base, VEC_ALIGN = 256 / 8. */
#define VEC_ALIGN 32

/* Room for a 128-byte store at any offset up to 63, plus a FILL margin. */
#define BUF_BYTES 512

#define FILL 0xA5   /* pre-fill: "this location was not written" */

/*
 * UVCR.VL: 3 = 1024b, 2 = 512b, 1 = 256b.  VL 0 and 4..5 are reserved and a
 * guest write of one faults, so 3..1 is the whole implemented range.
 */
#define VL_MAX 3

static unsigned char src[VBYTES];
static _Alignas(VEC_ALIGN) unsigned char buf[BUF_BYTES];
static unsigned char want[BUF_BYTES];

static int failures;

/*
 * Every block scribbles on v0 and runs at the requested vector width, then puts
 * the width back.  The restore matters: the *compiler's* vector code was
 * generated against the compile-time VLEN and silently computes the wrong thing
 * at a narrower width, so the change must not outlive the asm block.
 */
#define VCLOBBER "v0", "memory"

#define WIDTH_IN \
    [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)

/*
 * Load the whole vector through the byte view, then store it back through
 * `view`.  The register holds the same bytes whichever element size the store
 * names, so every view must produce the same memory image.
 */
#define GEN_VST_P0(mn, sfx, view)                                       \
    static void mn##_p0_##sfx(int vl, void *to)                         \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts  uvcr, %[vl]\n\t"                                      \
            "vld  b0, p0, [%[src]]\n\t"                                 \
            #mn " [%[to]], p0, " view "0\n\t"                           \
            "mts  uvcr, %[full]\n\t"                                    \
            : : [to] "r"(to), [src] "r"(src), WIDTH_IN                  \
            : VCLOBBER);                                                \
    }

/* m0: element 0 only, at the width `view` names. */
#define GEN_VST_M0(sfx, view)                                           \
    static void vst_m0_##sfx(int vl, void *to)                          \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts uvcr, %[vl]\n\t"                                       \
            "vld b0, p0, [%[src]]\n\t"                                  \
            "vst [%[to]], m0, " view "0\n\t"                            \
            "mts uvcr, %[full]\n\t"                                     \
            : : [to] "r"(to), [src] "r"(src), WIDTH_IN                  \
            : VCLOBBER);                                                \
    }

GEN_VST_P0(vst, b, "b") GEN_VST_P0(vst, h, "h")
GEN_VST_P0(vst, w, "w") GEN_VST_P0(vst, l, "l")

GEN_VST_P0(vsta, b, "b") GEN_VST_P0(vsta, h, "h")
GEN_VST_P0(vsta, w, "w") GEN_VST_P0(vsta, l, "l")

GEN_VST_M0(b, "b") GEN_VST_M0(h, "h") GEN_VST_M0(w, "w") GEN_VST_M0(l, "l")

typedef void store_fn(int vl, void *to);

static void check(const char *what, int vl, const unsigned char *got,
                  const unsigned char *expected, unsigned n)
{
    unsigned shown = 0;

    if (!memcmp(got, expected, n)) {
        return;
    }
    failures++;
    printf("FAIL [VL=%d] %s\n", vl, what);
    for (unsigned i = 0; i < n && shown < 8; i++) {
        if (got[i] != expected[i]) {
            printf("     [%4u] got %02x want %02x\n", i, got[i], expected[i]);
            shown++;
        }
    }
}

/*
 * Bytes the live vector holds at width vl, read from UVCR rather than probed
 * with a store: this is a test *of* the store, so a store that wrote too few
 * bytes must not be allowed to shrink the expectation to match itself.
 */
static unsigned live_bytes(int vl)
{
    uint64_t uvcr;

    __asm__ __volatile__(
        "mts uvcr, %[vl]\n\t"
        "mfs %[out], uvcr\n\t"
        "mts uvcr, %[full]\n\t"
        : [out] "=r"(uvcr) : WIDTH_IN);

    if ((uvcr & 7) != (uint64_t)vl) {
        printf("FAIL UVCR.VL read back as %u, wrote %d\n",
               (unsigned)(uvcr & 7), vl);
        failures++;
        return 0;
    }
    return 16u << vl;       /* VL 1..3 -> 256b, 512b, 1024b */
}

/* A p0 store writes the live vector at `off` and leaves the rest of buf. */
static void run_p0(const char *what, int vl, unsigned vbytes, unsigned off,
                   store_fn *run)
{
    char label[96];

    memset(buf, FILL, sizeof buf);
    memset(want, FILL, sizeof want);
    memcpy(want + off, src, vbytes);

    run(vl, buf + off);

    snprintf(label, sizeof label, "%s to buf+%u", what, off);
    check(label, vl, buf, want, BUF_BYTES);
}

/* An m0 store writes element 0 only, at the view's width. */
static void run_m0(const char *what, int vl, unsigned esz, store_fn *run)
{
    char label[96];

    memset(buf, FILL, sizeof buf);
    memset(want, FILL, sizeof want);
    memcpy(want, src, esz);

    run(vl, buf);

    snprintf(label, sizeof label, "%s (element 0 only)", what);
    check(label, vl, buf, want, BUF_BYTES);
}

static sigjmp_buf fault_resume;

static void on_fault(int sig)
{
    siglongjmp(fault_resume, 1);
}

/*
 * A base the instruction must reject: the store has to fault, and it has to
 * fault having written nothing.  The alignment check rides on the first chunk,
 * so a chunk that committed before checking would leave the first 8 or 16 bytes
 * behind -- which is exactly what this catches.
 */
static void run_must_fault(const char *what, int vl, unsigned off,
                           store_fn *run)
{
    struct sigaction sa, old_bus, old_segv;
    int faulted = 0;

    memset(buf, FILL, sizeof buf);
    memset(want, FILL, sizeof want);

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_fault;
    sa.sa_flags = SA_NODEFER;
    sigaction(SIGBUS, &sa, &old_bus);
    sigaction(SIGSEGV, &sa, &old_segv);

    if (sigsetjmp(fault_resume, 1) == 0) {
        run(vl, buf + off);
    } else {
        faulted = 1;
    }

    sigaction(SIGBUS, &old_bus, NULL);
    sigaction(SIGSEGV, &old_segv, NULL);

    if (!faulted) {
        printf("FAIL [VL=%d] %s to buf+%u did not fault\n", vl, what, off);
        failures++;
    }
    check("misaligned store wrote to memory", vl, buf, want, BUF_BYTES);
}

/*
 * Offsets to store at, per element view.  Every one is a multiple of the
 * element size -- that is all vst requires of the base -- and the list
 * deliberately includes bases that are not multiples of 8 or of 16, so neither
 * the old nor the new chunk width is naturally aligned there.
 */
static const struct {
    const char *name;
    unsigned esz;
    store_fn *vst;
    store_fn *vsta;
    store_fn *vst_m0;
    unsigned offs[8];
    unsigned noffs;
} views[] = {
    { "b", 1, vst_p0_b, vsta_p0_b, vst_m0_b, { 0, 1, 3, 7, 8, 15, 16, 33 }, 8 },
    { "h", 2, vst_p0_h, vsta_p0_h, vst_m0_h, { 0, 2, 6, 8, 14, 16, 34 },    7 },
    { "w", 4, vst_p0_w, vsta_p0_w, vst_m0_w, { 0, 4, 8, 12, 16, 36 },       6 },
    { "l", 8, vst_p0_l, vsta_p0_l, vst_m0_l, { 0, 8, 16, 24, 40 },          5 },
};

#define NVIEWS (sizeof views / sizeof views[0])

static void run_checks(int vl)
{
    unsigned vbytes = live_bytes(vl);
    char label[64];

    if (!vbytes) {
        return;
    }
    printf("VL=%d: %u vector bytes\n", vl, vbytes);

    for (unsigned v = 0; v < NVIEWS; v++) {
        /* ---- vst: the base needs the element's natural alignment only ---- */
        for (unsigned i = 0; i < views[v].noffs; i++) {
            snprintf(label, sizeof label, "vst %s p0", views[v].name);
            run_p0(label, vl, vbytes, views[v].offs[i], views[v].vst);
        }

        /*
         * ---- vsta: VEC_ALIGN on the base.  buf is VEC_ALIGN-aligned, so
         * offset 0 and VEC_ALIGN are the legal bases in it, and every other
         * offset above must be rejected.
         */
        snprintf(label, sizeof label, "vsta %s p0", views[v].name);
        run_p0(label, vl, vbytes, 0, views[v].vsta);
        run_p0(label, vl, vbytes, VEC_ALIGN, views[v].vsta);
        run_must_fault(label, vl, 8, views[v].vsta);
        run_must_fault(label, vl, VEC_ALIGN / 2, views[v].vsta);

        /*
         * ---- vst below the element's alignment must be rejected too.  The b
         * view has no such base -- every address is 1-byte aligned.
         */
        if (views[v].esz > 1) {
            snprintf(label, sizeof label, "vst %s p0", views[v].name);
            run_must_fault(label, vl, views[v].esz - 1, views[v].vst);
        }

        /* ---- m0: element 0 only ---- */
        snprintf(label, sizeof label, "vst %s m0", views[v].name);
        run_m0(label, vl, views[v].esz, views[v].vst_m0);
    }
}

int main(void)
{
    for (unsigned i = 0; i < sizeof src; i++) {
        src[i] = (unsigned char)(0x11 * (i & 7) + i);
    }

    /*
     * Sweep the implemented vector widths.  A full-width-only run cannot tell a
     * loop bounded by env->vec_size from one bounded by the compile-time
     * register size -- at VLEN 1024 they are the same number.
     */
    for (int vl = VL_MAX; vl >= 1; vl--) {
        run_checks(vl);
    }

    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all vst/vsta p0 full-vector store checks passed\n");
    return 0;
}
