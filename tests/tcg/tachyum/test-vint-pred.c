/*
 * Tachyum integer-vector predication-mode sweep.
 *
 * Every integer vector op writes its destination register under one of three
 * predication modes:
 *
 *   p1..p7   zeroing  -- inactive lanes are written with 0
 *   m1..m7   merging  -- inactive lanes keep the destination's old value
 *   m0       single   -- element 0 is written, the remaining lanes are zeroed
 *                        (register destinations zero, unlike m0 stores)
 *
 * The helpers implementing these ops spell that rule out in ~25 slightly
 * different generator macros (vrf-int.h.inc).  This test pins the visible
 * behavior of one representative op per generator shape before those bodies
 * are unified, without needing a per-op C value model: the *unpredicated* run
 * of the same op on the same inputs supplies the per-lane values, and the
 * predication rule above is applied to that reference in C.  What is being
 * tested is therefore exactly the part unification can break -- lane
 * selection, merge-vs-zero, m0, and the committed width -- not the arithmetic,
 * which existing per-op tests already cover.
 *
 * The predicate is built with `vltz p1, p0, w3` from an alternating-sign
 * word vector, so odd 4-byte lanes are active.  A word compare sets all four
 * predicate bits of an active element, and an op checks the bit at its
 * element's *first* byte, so the same p1 serves destinations of any element
 * size; the C model mirrors that through a byte-granular mask array.
 *
 * Operand syntax (from the binutils PROTO_ tables):
 *   vadd/vavg/vshf/vzip/vziph  Wd, Pp, Wa, Wb      PROTO_WPWW
 *   vmadd/vmadds (accumulating) Wd, Pp, Wa, Wb     PROTO_WPWW_b  (Wd += ...)
 *   vabs/vrbit/vconfl          Wd, Pp, Wa          PROTO_WPW
 *   vshl (by imm / by reg)     Wd, Pp, Wa, u6|Rb   PROTO_WPWU6 / WPWR
 *   vandm                      Wd, Pp, Wa, u6      PROTO_WPWU6
 *   vshle (by imm / by reg)    Wd, Pp, Wa, u8|Rb   PROTO_WPWU8 / WPWR
 *   vpck                       Hd, Pp, Wa, Wb      PROTO_HPWW
 *   vunpk                      Wd, Pp, Ha          PROTO_WPH
 *
 * The width sweep (mts uvcr) matters: at VLEN 1024 a commit bounded by the
 * compile-time register size and one bounded by env->vec_size agree, so only
 * a narrower width can tell them apart.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128              /* widest vector */
#define FILL   0xC5             /* "old destination" byte pattern */

/* UVCR.VL: 3 = 1024b, 2 = 512b, 1 = 256b; 0 and 4..5 are reserved. */
#define VL_MAX 3

static uint8_t a_in[VBYTES]   __attribute__((aligned(128)));
static uint8_t b_in[VBYTES]   __attribute__((aligned(128)));
static uint8_t old_in[VBYTES] __attribute__((aligned(128)));
static int32_t sign[VBYTES / 4] __attribute__((aligned(128)));
static uint8_t out[VBYTES]    __attribute__((aligned(128)));
static uint8_t ref[VBYTES]    __attribute__((aligned(128)));

static int failures;
static unsigned long checks;

/*
 * v0 = seeded destination, v1/v2 = sources, v3/p1 = predicate scratch,
 * r30 = the shift count for the by-register forms.  The vector width is
 * retuned inside the block and restored before returning so the compiler's
 * own vector code never runs at a narrow width.
 */
#define VCLOBBER "v0", "v1", "v2", "v3", "p1", "r30", "memory"

#define PRELUDE                                 \
    "mts  uvcr, %[vl]\n\t"                      \
    "vld  b0, p0, [%[old]]\n\t"                 \
    "vld  b1, p0, [%[a]]\n\t"                   \
    "vld  b2, p0, [%[b]]\n\t"                   \
    "vld  b3, p0, [%[sign]]\n\t"                \
    "vltz p1, p0, w3\n\t"                       \
    "li   r30, 5\n\t"

#define EPILOGUE                                \
    "vst  [%[out]], p0, b0\n\t"                 \
    "mts  uvcr, %[full]\n\t"

#define GEN_ONE(name, mode, pre, post)                                  \
    static void name##_##mode(int vl)                                   \
    {                                                                   \
        __asm__ __volatile__(PRELUDE                                    \
            pre #mode post "\n\t"                                       \
            EPILOGUE                                                    \
            : : [out] "r"(out), [old] "r"(old_in),                      \
                [a] "r"(a_in), [b] "r"(b_in), [sign] "r"(sign),         \
                [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)    \
            : VCLOBBER);                                                \
    }

#define GEN_OP(name, pre, post)                                         \
    GEN_ONE(name, p0, pre, post)                                        \
    GEN_ONE(name, p1, pre, post)                                        \
    GEN_ONE(name, m1, pre, post)                                        \
    GEN_ONE(name, m0, pre, post)

GEN_OP(vadd,    "vadd w0, ",   ", w1, w2")
GEN_OP(vabs,    "vabs w0, ",   ", w1")
GEN_OP(vshli,   "vshl w0, ",   ", w1, 5")
GEN_OP(vshlr,   "vshl w0, ",   ", w1, r30")
GEN_OP(vandm,   "vandm w0, ",  ", w1, 11")
GEN_OP(vmadd,   "vmadd w0, ",  ", w1, w2")
GEN_OP(vmadds,  "vmadds w0, ", ", w1, w2")
GEN_OP(vmaddu,  "vmaddu w0, ", ", w1, w2")
GEN_OP(vavg,    "vavg w0, ",   ", w1, w2")
GEN_OP(vrbit,   "vrbit w0, ",  ", w1")
GEN_OP(vshf,    "vshf w0, ",   ", w1, w2")
GEN_OP(vpck,    "vpck h0, ",   ", w1, w2")
GEN_OP(vunpk,   "vunpk w0, ",  ", h1")
GEN_OP(vzip,    "vzip w0, ",   ", w1, w2")
GEN_OP(vziph,   "vziph w0, ",  ", w1, w2")
GEN_OP(vconfl,  "vconfl w0, ", ", w1")
GEN_OP(vshler,  "vshle w0, ",  ", w1, r30")
GEN_OP(vshlei,  "vshle w0, ",  ", w1, 3")

/*
 * vsel does not fit the table's model: its predicate is a per-lane *selector*
 * (active lane <- RA, inactive <- RB), not an output mask, and the encoding
 * only takes plain pN designators -- the assembler rejects `vsel w0, m1, ...`
 * with "Prototype not found".  Checked separately: under p0 every lane is
 * selected, so the result is RA everywhere -- the arm QEMU used to get
 * backwards (issue #409, confirmed against gdbsim).
 *
 * All four element views are swept, because vsel is where the predicate is
 * expanded into a lane mask by generated code rather than by a helper (issue
 * #419) and that expansion is per element size: it spreads the byte-granular
 * predicate at byte granularity and then narrows to the element's first byte,
 * so an off-by-one in the narrowing shows up on one view and not the others.
 */
#define GEN_SEL(name, view)                                                 \
    GEN_ONE(name, p0, "vsel " #view "0, ", ", " #view "1, " #view "2")      \
    GEN_ONE(name, p1, "vsel " #view "0, ", ", " #view "1, " #view "2")

GEN_SEL(vselb, b)
GEN_SEL(vselh, h)
GEN_SEL(vselw, w)
GEN_SEL(vsell, l)

typedef void (*op_fn)(int vl);

/*
 * vlmax_only: vziph's high-half sources are indexed from the *compile-time*
 * register size, so at a narrower width it reads register tail bytes whose
 * content is not part of this test's contract (any vectorized libc routine
 * between two runs can change them).  Whether that indexing should follow
 * env->vec_size instead is a #408-class question, deliberately not pinned
 * here.
 */
static const struct op_case {
    const char *name;
    op_fn p0, p1, m1, m0;
    unsigned esz;               /* destination element size in bytes */
    int vlmax_only;
} cases[] = {
#define CASE(n, esz) { #n, n##_p0, n##_p1, n##_m1, n##_m0, esz, 0 }
#define CASE_VLMAX(n, esz) { #n, n##_p0, n##_p1, n##_m1, n##_m0, esz, 1 }
    CASE(vadd,   4), CASE(vabs,   4), CASE(vshli,  4), CASE(vshlr,  4),
    CASE(vandm,  4), CASE(vmadd,  4), CASE(vmadds, 4), CASE(vmaddu, 4),
    CASE(vavg,   4),
    CASE(vrbit,  4), CASE(vshf,   4), CASE(vpck,   2), CASE(vunpk,  4),
    CASE(vzip,   4), CASE_VLMAX(vziph, 4), CASE(vconfl, 4),
    CASE(vshler, 4), CASE(vshlei, 4),
#undef CASE
#undef CASE_VLMAX
};
#define NCASES (sizeof cases / sizeof cases[0])

static const struct sel_case {
    const char *name;
    op_fn p0, p1;
    unsigned esz;
} sel_cases[] = {
    { "vsel b", vselb_p0, vselb_p1, 1 },
    { "vsel h", vselh_p0, vselh_p1, 2 },
    { "vsel w", vselw_p0, vselw_p1, 4 },
    { "vsel l", vsell_p0, vsell_p1, 8 },
};
#define NSELCASES (sizeof sel_cases / sizeof sel_cases[0])

/*
 * Live bytes at width vl, probed with an unpredicated store rather than
 * computed from the VL encoding, so the test works at any compile-time VLEN.
 */
static unsigned live_bytes(int vl)
{
    unsigned n = 0;

    memset(out, FILL, sizeof out);
    __asm__ __volatile__(
        "mts uvcr, %[vl]\n\t"
        "vld b1, p0, [%[a]]\n\t"
        "vst [%[out]], p0, b1\n\t"
        "mts uvcr, %[full]\n\t"
        : : [out] "r"(out), [a] "r"(a_in),
            [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)
        : VCLOBBER);
    /* a_in never contains FILL, so the first FILL byte is the first unwritten one. */
    while (n < VBYTES && out[n] != FILL) {
        n++;
    }
    return n;
}

static uint64_t elem_get(const uint8_t *p, unsigned idx, unsigned esz)
{
    uint64_t v = 0;

    memcpy(&v, p + idx * esz, esz);
    return v;
}

static void check_mode(const struct op_case *tc, const char *mode, int vl,
                       const uint8_t *mbyte, unsigned nbytes,
                       int merging, int single)
{
    unsigned nelem = nbytes / tc->esz;

    for (unsigned i = 0; i < nelem; i++) {
        int active = single ? (i == 0) : mbyte[i * tc->esz];
        uint64_t want = active ? elem_get(ref, i, tc->esz)
                      : merging ? elem_get(old_in, i, tc->esz)
                      : 0;
        uint64_t got = elem_get(out, i, tc->esz);

        checks++;
        if (got != want) {
            failures++;
            printf("FAIL [VL=%d] %-7s %s elem %u : got %" PRIx64
                   " want %" PRIx64 "\n", vl, tc->name, mode, i, got, want);
            break;
        }
    }
}

static void run_checks(int vl)
{
    unsigned nbytes = live_bytes(vl);
    uint8_t mbyte[VBYTES];

    printf("VL=%d: %u bytes\n", vl, nbytes);

    /* vltz on the w view: all 4 bytes of an active word lane are set. */
    for (unsigned i = 0; i < VBYTES; i++) {
        mbyte[i] = sign[i / 4] < 0;
    }

    for (unsigned c = 0; c < NCASES; c++) {
        const struct op_case *tc = &cases[c];

        memset(out, 0, sizeof out);
        tc->p0(vl);
        memcpy(ref, out, sizeof ref);

        memset(out, 0, sizeof out);
        tc->p1(vl);
        check_mode(tc, "p1", vl, mbyte, nbytes, 0, 0);

        memset(out, 0, sizeof out);
        tc->m1(vl);
        check_mode(tc, "m1", vl, mbyte, nbytes, 1, 0);

        memset(out, 0, sizeof out);
        tc->m0(vl);
        check_mode(tc, "m0", vl, mbyte, nbytes, 0, 1);
    }

    /* ---- vsel: active lane <- RA, inactive <- RB; p0 selects all ---- */
    for (unsigned c = 0; c < NSELCASES; c++) {
        const struct sel_case *tc = &sel_cases[c];

        for (int mode = 0; mode < 2; mode++) {
            unsigned nelem = nbytes / tc->esz;

            memset(out, 0, sizeof out);
            if (mode == 0) {
                tc->p0(vl);
            } else {
                tc->p1(vl);
            }
            for (unsigned i = 0; i < nelem; i++) {
                int active = mode == 0 ? 1 : mbyte[i * tc->esz];
                uint64_t want = elem_get(active ? a_in : b_in, i, tc->esz);
                uint64_t got = elem_get(out, i, tc->esz);

                checks++;
                if (got != want) {
                    failures++;
                    printf("FAIL [VL=%d] %-7s %s elem %u : got %" PRIx64
                           " want %" PRIx64 "\n", vl, tc->name,
                           mode ? "p1" : "p0", i, got, want);
                    break;
                }
            }
        }
    }
}

int main(void)
{
    for (unsigned i = 0; i < VBYTES; i++) {
        /* Mixed values, extremes included, no zero bytes (live_bytes probe). */
        static const uint8_t pat[8] = {
            0x01, 0x7f, 0x80, 0xff, 0x23, 0xd0, 0x55, 0x9a
        };

        a_in[i] = pat[i % 8] ^ (i * 3);
        if (a_in[i] == FILL) {
            a_in[i] ^= 0x0f;
        }
        b_in[i] = pat[(i + 3) % 8] + i;
        old_in[i] = FILL;
    }
    for (unsigned i = 0; i < VBYTES / 4; i++) {
        sign[i] = (i % 2) ? -1 : 1;     /* odd word lanes active */
    }

    for (int vl = VL_MAX; vl >= 1; vl--) {
        run_checks(vl);
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
