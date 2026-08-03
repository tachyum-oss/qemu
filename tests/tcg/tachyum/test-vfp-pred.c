/*
 * Tachyum floating-point-vector predication-mode sweep.
 *
 * The FP counterpart of test-vint-pred, and built the same way: the
 * *unpredicated* run of an op on the same inputs supplies the per-lane
 * reference values, and the predication rule is applied to that reference in
 * C.  So no FP value model is needed -- what is pinned is lane selection,
 * merge-vs-zero, m0 and the committed width, not the arithmetic (per-op tests
 * such as test-xv-fma and test-vfp-sign cover that).
 *
 *   p1..p7   zeroing  -- inactive lanes are written with 0
 *   m1..m7   merging  -- inactive lanes keep the destination's old value
 *   m0       single   -- element 0 is written, the remaining lanes are zeroed
 *
 * Coverage is one representative op per generator shape in vrf-fp.h.inc, since
 * those bodies were split into per-mode helpers (_p0/_zero/_merge):
 *
 *   vadd/vsub/vmul/vdiv/vmin/vmax   GEN_VEC_FP_HELPER2      Fd, Pp, Fa, Fb
 *   vsqrt/vrecip                    GEN_VEC_FP_HELPER1      Fd, Pp, Fa
 *   vabs/vneg                       GEN_VEC_FP_HELPER1_NOEXCP (p0 is a gvec
 *                                   logic op, so only _zero/_merge are helpers)
 *   vcvt f->d                       GEN_VEC_FP_HELPER_ROUNDING_MODE  Dd, Pp, Fa
 *
 * The in-place widening convert at the end is the point of this test rather
 * than an afterthought: a widening convert whose destination *is* its source
 * has to stage through a scratch register, because writing the wide result in
 * place would clobber source elements not yet read.  The staged copy is then
 * written back whole, so a merging convert has to seed the scratch from the
 * destination first or it publishes stale scratch contents in every inactive
 * lane.  The single-helper bodies this replaced did not seed it.
 *
 * The width sweep (mts uvcr) matters for the same reason as in test-vint-pred:
 * at VLEN 1024 a commit bounded by the compile-time register size and one
 * bounded by env->vec_size agree, so only a narrower width separates them.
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
 * v0 = seeded destination, v1/v2 = sources, v3/p1 = predicate scratch.  The
 * vector width is retuned inside the block and restored before returning so
 * the compiler's own vector code never runs at a narrow width.
 */
#define VCLOBBER "v0", "v1", "v2", "v3", "p1", "memory"

#define PRELUDE                                 \
    "mts  uvcr, %[vl]\n\t"                      \
    "vld  b0, p0, [%[old]]\n\t"                 \
    "vld  b1, p0, [%[a]]\n\t"                   \
    "vld  b2, p0, [%[b]]\n\t"                   \
    "vld  b3, p0, [%[sign]]\n\t"                \
    "vltz p1, p0, w3\n\t"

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

/* GEN_VEC_FP_HELPER2 -- the largest family. */
GEN_OP(vadd,   "vadd f0, ",   ", f1, f2")
GEN_OP(vsub,   "vsub f0, ",   ", f1, f2")
GEN_OP(vmul,   "vmul f0, ",   ", f1, f2")
GEN_OP(vdiv,   "vdiv f0, ",   ", f1, f2")
GEN_OP(vmin,   "vmin f0, ",   ", f1, f2")
GEN_OP(vmax,   "vmax f0, ",   ", f1, f2")

/* GEN_VEC_FP_HELPER1 */
GEN_OP(vsqrt,  "vsqrt f0, ",  ", f1")
GEN_OP(vrecip, "vrecip f0, ", ", f1")

/* GEN_VEC_FP_HELPER1_NOEXCP -- p0 lowers to a gvec logic op, not a helper. */
GEN_OP(vabs,   "vabs f0, ",   ", f1")
GEN_OP(vneg,   "vneg f0, ",   ", f1")

/* GEN_VEC_FP_HELPER_ROUNDING_MODE, widening, destination distinct from source. */
GEN_OP(vcvtfd, "vcvt d0, ",   ", f1")

typedef void (*op_fn)(int vl);

static const struct op_case {
    const char *name;
    op_fn p0, p1, m1, m0;
    unsigned esz;               /* destination element size in bytes */
} cases[] = {
#define CASE(n, esz) { #n, n##_p0, n##_p1, n##_m1, n##_m0, esz }
    CASE(vadd, 4), CASE(vsub, 4), CASE(vmul, 4), CASE(vdiv, 4),
    CASE(vmin, 4), CASE(vmax, 4),
    CASE(vsqrt, 4), CASE(vrecip, 4),
    CASE(vabs, 4), CASE(vneg, 4),
    CASE(vcvtfd, 8),
#undef CASE
};
#define NCASES (sizeof cases / sizeof cases[0])

/*
 * In-place widening convert: destination register *is* the source, which is
 * what forces the staged commit.  Separate from the table because its merging
 * reference is the source register's own prior contents, not old_in.
 */
#define GEN_INPLACE(mode)                                               \
    static void vcvt_inplace_##mode(int vl)                             \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts  uvcr, %[vl]\n\t"                                      \
            "vld  b0, p0, [%[a]]\n\t"                                   \
            "vld  b3, p0, [%[sign]]\n\t"                                \
            "vltz p1, p0, w3\n\t"                                       \
            "vcvt d0, " #mode ", f0\n\t"                                \
            "vst  [%[out]], p0, b0\n\t"                                 \
            "mts  uvcr, %[full]\n\t"                                    \
            : : [out] "r"(out), [a] "r"(a_in), [sign] "r"(sign),        \
                [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)    \
            : VCLOBBER);                                                \
    }

GEN_INPLACE(p0)
GEN_INPLACE(p1)
GEN_INPLACE(m1)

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

    /*
     * ---- in-place widening convert ----
     * The merging run's inactive lanes must hold the destination's prior
     * contents.  Here the destination started out holding the source, so the
     * expected inactive value is a_in read as 8-byte elements -- NOT whatever
     * the staging register happened to contain.
     */
    {
        unsigned nelem = nbytes / 8;

        memset(out, 0, sizeof out);
        vcvt_inplace_p0(vl);
        memcpy(ref, out, sizeof ref);

        memset(out, 0, sizeof out);
        vcvt_inplace_p1(vl);
        for (unsigned i = 0; i < nelem; i++) {
            uint64_t want = mbyte[i * 8] ? elem_get(ref, i, 8) : 0;
            uint64_t got = elem_get(out, i, 8);

            checks++;
            if (got != want) {
                failures++;
                printf("FAIL [VL=%d] vcvt-ip p1 elem %u : got %" PRIx64
                       " want %" PRIx64 "\n", vl, i, got, want);
                break;
            }
        }

        memset(out, 0, sizeof out);
        vcvt_inplace_m1(vl);
        for (unsigned i = 0; i < nelem; i++) {
            uint64_t want = mbyte[i * 8] ? elem_get(ref, i, 8)
                                         : elem_get(a_in, i, 8);
            uint64_t got = elem_get(out, i, 8);

            checks++;
            if (got != want) {
                failures++;
                printf("FAIL [VL=%d] vcvt-ip m1 elem %u : got %" PRIx64
                       " want %" PRIx64 " (stale staging register?)\n",
                       vl, i, got, want);
                break;
            }
        }
    }
}

int main(void)
{
    for (unsigned i = 0; i < VBYTES / 4; i++) {
        /*
         * Small positive finite floats: vsqrt and vrecip are in the table, so
         * negatives and denormals would only add NaN/exception noise to a test
         * that is about lane selection.  Distinct per lane so a misplaced lane
         * is visible.
         */
        float f = 1.0f + (float)i * 0.25f;
        float g = 2.0f + (float)(i % 7) * 0.5f;

        memcpy(a_in + i * 4, &f, 4);
        memcpy(b_in + i * 4, &g, 4);
        sign[i] = (i % 2) ? -1 : 1;     /* odd word lanes active */
    }
    memset(old_in, FILL, sizeof old_in);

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
