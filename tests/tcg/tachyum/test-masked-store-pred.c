/*
 * Tachyum masked vector store predication-mode regression test (issue #400).
 *
 * A masked vector store has three predication modes, not two:
 *
 *   p1..p7   zeroing  -- an inactive lane's memory location is written with 0
 *   m1..m7   merging  -- an inactive lane's memory location is left alone
 *   m0       single   -- element 0 is stored and *nothing else is touched*
 *
 * m0 is the one that bites: it names "predicate slot 0" but reading the mask
 * through predr[m0 & 7] lands on p0 (all-ones), and is_merge_mode(m0) is false,
 * so a helper that only distinguishes merge-vs-zero either stores every lane or
 * zeroes every lane but the first.  For vsctr that is not a local clobber -- the
 * address of each lane comes from an index vector, so a stray zero-write lands
 * anywhere in the address space.
 *
 * Every expectation below was cross-checked against gdbsim
 * (tachyum-linux-gnu-run), which implements the same instructions
 * independently.  The one remaining divergence is noted at vstd's m0 case.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   vst   [Rb], Pp, Wd            PROTO_ROPW
 *   vste  [Rb], Pp, Wd            PROTO_ROPW  -- byte-swapped store
 *   vsts  [Rb, Ra], Pp, Wd        PROTO_RRPW  -- Ra = stride, in elements
 *   vstd  [Rb], Pp, Wd            PROTO_ROPW  -- compacting store
 *   vsctr [Rb, Wa], Pp, Wd        PROTO_RWPW  -- Wa = per-lane byte offsets
 *   vgthr Wd, Pp, Rb, Wa          PROTO_WPRW
 *
 * Vectors are moved through the byte view (b<n>) with vld/vst; p0 is all-true
 * at process start under qemu-user, so no pmask setup is needed.  The predicate
 * p1 is built with vltz from a vector of alternating signs, giving "odd lanes
 * active".
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Widest vector is VLEN 1024 = 128 bytes = 32 u32 lanes. */
#define LANES 32

#define FILL 0xAAAAAAAAu     /* pre-fill: "this location was not written" */

/*
 * UVCR.VL: 3 = 1024b, 2 = 512b, 1 = 256b.  VL 0 and 4..5 are reserved and a
 * guest write of one faults, so 3..1 is the whole implemented range.
 */
#define VL_MAX 3

static uint32_t data[LANES];   /* value vector    */
static int32_t  sign[LANES];   /* p1 <- vltz sign */
static uint32_t offs[LANES];   /* vsctr/vgthr index vector */
static uint32_t buf[LANES * 2];
static uint32_t out[LANES];

static int failures;

/*
 * Every block below scribbles on v0..v3 and p1, so those are declared clobbered
 * -- and each one runs the instruction under test at the requested vector width
 * and puts the width back before returning.
 *
 * The width has to be restored: UVCR is a user-level SPR, so the guest may
 * retune it whenever it likes, but the *compiler's* vector code (and any
 * vectorised libc routine) was generated against the compile-time VLEN and
 * silently computes the wrong thing at a narrower width.  Confining the change
 * to the asm block keeps every line of C in this file running at full width.
 */
#define VCLOBBER "v0", "v1", "v2", "v3", "p1", "memory"

#define PRELUDE                                 \
    "mts  uvcr, %[vl]\n\t"                      \
    "vld  b2, p0, [%[data]]\n\t"                \
    "vld  b3, p0, [%[sign]]\n\t"                \
    "vltz p1, p0, w3\n\t"

#define EPILOGUE                                \
    "mts  uvcr, %[full]\n\t"

#define IN_COMMON                                                       \
        [data] "r"(data), [sign] "r"(sign),                             \
        [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)

#define GEN_VST(mode, pred)                                             \
    static void vst_##mode(int vl)                                      \
    {                                                                   \
        __asm__ __volatile__(PRELUDE                                    \
            "vst [%[buf]], " pred ", w2\n\t"                            \
            EPILOGUE                                                    \
            : : [buf] "r"(buf), IN_COMMON : VCLOBBER);                  \
    }

/*
 * vste is vst with each element byte-swapped.  It matters here because its m0
 * arm is not the helper's: GEN_VST_BY_ELEM special-cases m0 in translate.c and
 * emits a single do_vec_st(), the one hand-written instance of the rule in the
 * whole store family.
 */
#define GEN_VSTE(mode, pred)                                            \
    static void vste_##mode(int vl)                                     \
    {                                                                   \
        __asm__ __volatile__(PRELUDE                                    \
            "vste [%[buf]], " pred ", w2\n\t"                           \
            EPILOGUE                                                    \
            : : [buf] "r"(buf), IN_COMMON : VCLOBBER);                  \
    }

#define GEN_VSTD(mode, pred)                                            \
    static void vstd_##mode(int vl)                                     \
    {                                                                   \
        __asm__ __volatile__(PRELUDE                                    \
            "vstd [%[buf]], " pred ", w2\n\t"                           \
            EPILOGUE                                                    \
            : : [buf] "r"(buf), IN_COMMON : VCLOBBER);                  \
    }

/* stride 2 elements, so lane i lands at buf[2 * i] */
#define GEN_VSTS(mode, pred)                                            \
    static void vsts_##mode(int vl)                                     \
    {                                                                   \
        __asm__ __volatile__(PRELUDE                                    \
            "li   r30, 2\n\t"                                           \
            "vsts %[buf], r30, " pred ", w2\n\t"                        \
            EPILOGUE                                                    \
            : : [buf] "r"(buf), IN_COMMON : "r30", VCLOBBER);           \
    }

#define GEN_VSCTR(mode, pred)                                           \
    static void vsctr_##mode(int vl)                                    \
    {                                                                   \
        __asm__ __volatile__(PRELUDE                                    \
            "vld   b1, p0, [%[offs]]\n\t"                               \
            "vsctr %[buf], w1, " pred ", w2\n\t"                        \
            EPILOGUE                                                    \
            : : [buf] "r"(buf), [offs] "r"(offs), IN_COMMON             \
            : VCLOBBER);                                                \
    }

/* dst is seeded with data[] so merging mode has something to preserve */
#define GEN_VGTHR(mode, pred)                                           \
    static void vgthr_##mode(int vl)                                    \
    {                                                                   \
        __asm__ __volatile__(PRELUDE                                    \
            "vld   b1, p0, [%[offs]]\n\t"                               \
            "vld   b0, p0, [%[data]]\n\t"                               \
            "vgthr w0, " pred ", %[buf], w1\n\t"                        \
            "vst   [%[out]], p0, b0\n\t"                                \
            EPILOGUE                                                    \
            : : [out] "r"(out), [buf] "r"(buf), [offs] "r"(offs),       \
                IN_COMMON                                               \
            : VCLOBBER);                                                \
    }

GEN_VST(p1, "p1")   GEN_VST(m0, "m0")   GEN_VST(m1, "m1")
GEN_VSTE(p1, "p1")  GEN_VSTE(m0, "m0")  GEN_VSTE(m1, "m1")
GEN_VSTD(p1, "p1")  GEN_VSTD(m0, "m0")  GEN_VSTD(m1, "m1")
GEN_VSTS(p1, "p1")  GEN_VSTS(m0, "m0")  GEN_VSTS(m1, "m1")
GEN_VSCTR(p1, "p1") GEN_VSCTR(m0, "m0") GEN_VSCTR(m1, "m1")
GEN_VGTHR(p1, "p1") GEN_VGTHR(m0, "m0") GEN_VGTHR(m1, "m1")

static void check(const char *what, int vl, const uint32_t *got,
                  const uint32_t *want, unsigned n)
{
    if (!memcmp(got, want, n * sizeof *got)) {
        return;
    }
    failures++;
    printf("FAIL [VL=%d] %s\n", vl, what);
    for (unsigned i = 0; i < n; i++) {
        if (got[i] != want[i]) {
            printf("     [%2u] got %08x want %08x\n", i, got[i], want[i]);
        }
    }
}

/*
 * How many lanes exist at vector width vl.  An unpredicated vst writes exactly
 * the live vector, so the number of locations it disturbs is the lane count --
 * no CSR read needed, and the test then works at any VLEN.
 */
static unsigned live_lanes(int vl)
{
    unsigned n = 0;

    for (unsigned i = 0; i < LANES; i++) {
        buf[i] = FILL;
    }
    __asm__ __volatile__(
        "mts uvcr, %[vl]\n\t"
        "vld b2, p0, [%[data]]\n\t"
        "vst [%[buf]], p0, w2\n\t"
        "mts uvcr, %[full]\n\t"
        : : [buf] "r"(buf), [data] "r"(data),
            [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)
        : VCLOBBER);
    while (n < LANES && buf[n] != FILL) {
        n++;
    }
    return n;
}

/*
 * Run the whole battery at vector width vl.  The width matters: a masked
 * store's zero-fill must stop at env->vec_size, not at the compile-time
 * register size, or a sub-maximal-VLEN store zeroes guest memory past the end
 * of the vector.
 */
static void run_checks(int vl)
{
    uint32_t want[LANES * 2];   /* vsts's stride-2 checks span 2 * n slots */
    unsigned n = live_lanes(vl);

    printf("VL=%d: %u u32 lanes\n", vl, n);

#define RESET()                                         \
    do {                                                \
        for (unsigned i = 0; i < LANES * 2; i++) {      \
            buf[i] = FILL;                              \
        }                                               \
        memset(out, 0, sizeof out);                     \
    } while (0)

    /* ---- vst: contiguous, one location per lane ---- */
    RESET(); vst_p1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[i] = (i % 2) ? data[i] : 0;
    }
    check("vst p1 (zeroing writes 0 to inactive lanes)", vl, buf, want, n);

    RESET(); vst_m1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[i] = (i % 2) ? data[i] : FILL;
    }
    check("vst m1 (merging leaves inactive lanes alone)", vl, buf, want, n);

    RESET(); vst_m0(vl);
    want[0] = data[0];
    for (unsigned i = 1; i < n; i++) {
        want[i] = FILL;
    }
    check("vst m0 (single element, no other lane touched)", vl, buf, want, n);

    /* ---- vste: vst with every element byte-swapped ---- */
    RESET(); vste_p1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[i] = (i % 2) ? __builtin_bswap32(data[i]) : 0;
    }
    check("vste p1 (zeroing writes 0 to inactive lanes)", vl, buf, want, n);

    RESET(); vste_m1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[i] = (i % 2) ? __builtin_bswap32(data[i]) : FILL;
    }
    check("vste m1 (merging leaves inactive lanes alone)", vl, buf, want, n);

    RESET(); vste_m0(vl);
    want[0] = __builtin_bswap32(data[0]);
    for (unsigned i = 1; i < n; i++) {
        want[i] = FILL;
    }
    check("vste m0 (single element, no other lane touched)", vl, buf, want, n);

    /* ---- vsctr: same rules, but each lane's address comes from offs[] ---- */
    RESET(); vsctr_p1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[i] = (i % 2) ? data[i] : 0;
    }
    check("vsctr p1 (zeroing writes 0 at inactive lanes' addresses)",
          vl, buf, want, n);

    RESET(); vsctr_m1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[i] = (i % 2) ? data[i] : FILL;
    }
    check("vsctr m1 (merging leaves inactive lanes alone)", vl, buf, want, n);

    /*
     * The #400 regression: m0 used to fall into the zeroing arm and write 0 at
     * base + offs[i] for every lane past the first.
     */
    RESET(); vsctr_m0(vl);
    want[0] = data[0];
    for (unsigned i = 1; i < n; i++) {
        want[i] = FILL;
    }
    check("vsctr m0 (single element, no other address touched)",
          vl, buf, want, n);

    /* ---- vsts: stride 2 elements ---- */
    RESET(); vsts_p1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[2 * i] = (i % 2) ? data[i] : 0;
        want[2 * i + 1] = FILL;
    }
    check("vsts p1 (zeroing writes 0 at inactive lanes' addresses)",
          vl, buf, want, 2 * n);

    RESET(); vsts_m1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[2 * i] = (i % 2) ? data[i] : FILL;
        want[2 * i + 1] = FILL;
    }
    check("vsts m1 (merging leaves inactive lanes alone)", vl, buf, want, 2 * n);

    RESET(); vsts_m0(vl);
    want[0] = data[0];
    for (unsigned i = 1; i < 2 * n; i++) {
        want[i] = FILL;
    }
    check("vsts m0 (single element, no other address touched)",
          vl, buf, want, 2 * n);

    /* ---- vstd: compacting; active lanes are packed at the base ---- */
    RESET(); vstd_p1(vl);
    {
        unsigned d = 0;

        for (unsigned i = 0; i < n; i++) {
            if (i % 2) {
                want[d++] = data[i];
            }
        }
        while (d < n) {
            want[d++] = 0;      /* zeroing mode fills the rest of the vector */
        }
    }
    check("vstd p1 (compacts active lanes, zero-fills the tail)",
          vl, buf, want, n);

    RESET(); vstd_m1(vl);
    {
        unsigned d = 0;

        for (unsigned i = 0; i < n; i++) {
            if (i % 2) {
                want[d++] = data[i];
            }
        }
        while (d < n) {
            want[d++] = FILL;   /* merging leaves the tail alone */
        }
    }
    check("vstd m1 (compacts active lanes, leaves the tail alone)",
          vl, buf, want, n);

    /*
     * m0 = single element here too, matching vst/vste/vsts/vsctr above.
     *
     * This is the case issue #406 was opened to adjudicate, and the ISA answer
     * came back on qemu's side: m0 on a vector store is a truly scalar store --
     * element 0 and nothing else touched -- unlike m0 on a load or an ALU op,
     * where the inactive lanes of the *destination register* are zeroed.  vstd
     * is not an exception to that just because its zeroing mode happens to have
     * a defined tail; m0 is neither zeroing nor merging.
     *
     * gdbsim still zero-fills the tail here, so this one case fails under
     * tachyum-linux-gnu-run.  That is a gdbsim bug, tracked as
     * binutils-gdb#553, not an expectation to flip.
     */
    RESET(); vstd_m0(vl);
    want[0] = data[0];
    for (unsigned i = 1; i < n; i++) {
        want[i] = FILL;
    }
    check("vstd m0 (single element, no other location touched)",
          vl, buf, want, n);

    /*
     * ---- vgthr: the inactive arm writes the *destination register*, not
     * memory, so m0 does zero the remaining lanes.  Both simulators agree.
     */
    RESET();
    for (unsigned i = 0; i < LANES; i++) {
        buf[i] = 0xE0 + i;
    }

    memset(out, 0, sizeof out);
    vgthr_p1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[i] = (i % 2) ? buf[i] : 0;
    }
    check("vgthr p1 (zeroing clears inactive destination lanes)",
          vl, out, want, n);

    memset(out, 0, sizeof out);
    vgthr_m1(vl);
    for (unsigned i = 0; i < n; i++) {
        want[i] = (i % 2) ? buf[i] : data[i];   /* dst was seeded with data */
    }
    check("vgthr m1 (merging keeps inactive destination lanes)",
          vl, out, want, n);

    memset(out, 0, sizeof out);
    vgthr_m0(vl);
    want[0] = buf[0];
    for (unsigned i = 1; i < n; i++) {
        want[i] = 0;
    }
    check("vgthr m0 (single element, remaining destination lanes zeroed)",
          vl, out, want, n);
#undef RESET
}

int main(void)
{
    for (unsigned i = 0; i < LANES; i++) {
        data[i] = 0xD0 + i;
        sign[i] = (i % 2) ? -1 : 1;   /* p1 = odd lanes active */
        offs[i] = i * sizeof(uint32_t);
    }

    /*
     * Sweep the implemented vector widths.  A full-width-only run cannot tell
     * a helper that bounds its loop by env->vec_size from one that bounds it by
     * the compile-time register size -- at VLEN 1024 they are the same number.
     */
    for (int vl = VL_MAX; vl >= 1; vl--) {
        run_checks(vl);
    }

    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all masked-store predication-mode checks passed\n");
    return 0;
}
