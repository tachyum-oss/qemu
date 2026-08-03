/*
 * Tachyum vector-FP host-SIMD fast path test: vadd / vsub / vmul on f32 and
 * f64 (issue #363).
 *
 * The fast path in target/tachyum/fp-fast.h computes a whole vector register
 * with host SIMD and skips softfloat entirely, provided no lane needs the
 * corner-case handling softfloat exists for.  It is wired only into the
 * unpredicated (p0) helper arm; the predicated arms still run the ordinary
 * per-element softfloat loop.
 *
 * That asymmetry is what this test exploits, the same way test-vfp-sign.c
 * exploits the gvec/helper split: the identical operation runs through p0 and
 * through an all-true p7, so the fast path and the softfloat path are compared
 * against each other **inside one binary**, with no second qemu to build.  A
 * mismatch in either the 128 result bytes or the FCSR sticky flags is a
 * failure, because the fast path is supposed to be indistinguishable.
 *
 * FCSR matters as much as the results here.  The fast path updates no flags at
 * all, so it has to decline any lane that would have raised one; comparing
 * FCSR against the softfloat run is what actually tests that.  Each case is
 * therefore run twice: once from a cleared FCSR, and once with the sticky
 * inexact bit (FCSR.I) pre-set, which is the state the fast path requires --
 * it inherits can_use_fpu()'s trick of only running when inexact is already
 * set, since a set flag cannot be set again.  The first run is the control: it
 * must agree too, and it exercises the path where the gate declines.
 *
 * Operands are raw bit patterns, not C floats, so that signalling NaNs and
 * denormals reach the instruction unmodified.  The pair list covers every
 * class the fast path's anomaly test is supposed to reject -- denormal
 * operands, denormal results, Inf, both NaN kinds, overflow, and multiply
 * underflowing to zero -- plus the ordinary cases it is supposed to accept,
 * including exact zero results, which it deliberately does accept.
 *
 * Each pair is run two ways: with every lane holding the pair, and with only
 * lane 0 holding it and the rest benign.  The second checks the all-or-nothing
 * rule -- one anomalous lane has to send the entire vector to softfloat, not
 * just that lane.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vadd Fd, Pp, Fa, Fb          PROTO_FPFF   (D view for f64)
 * Vector registers are loaded/stored through the byte view (b<n>).
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */

#define FCSR_I   (1UL << 17)            /* sticky inexact, FIELD(FCSR, I)  */
#define FCSR_FTZ (1UL << 10)            /* FIELD(FCSR, FTZ)                */
#define FCSR_DAZ (1UL << 11)            /* FIELD(FCSR, DAZ)                */
#define FCSR_RM_UP (1UL << 6)           /* FIELD(FCSR, RM) = round-up      */
#define FCSR_STICKY 0x3f000UL           /* V,D,Z,O,U,I: bits 12..17        */

/*
 * The FCSR states each case is run under.  Together they cover all four
 * conditions of the fast path's gate, so that a gate which wrongly engaged --
 * or a later change that dropped one of its tests -- shows up as a p0/p7
 * mismatch rather than as silence:
 *
 *   clear      no sticky inexact: the gate must decline.  Also the control
 *              that the harness agrees when both sides run softfloat.
 *   inexact    the state the fast path is built for; it should engage.
 *   round-up   engaging here would compute in the host's round-nearest.
 *   FTZ, DAZ   engaging here would skip the flush softfloat performs.
 */
static const struct {
    const char *name;
    unsigned long fcsr;
} modes[] = {
    { "clear",    0                      },
    { "inexact",  FCSR_I                 },
    { "round-up", FCSR_I | FCSR_RM_UP    },
    { "ftz",      FCSR_I | FCSR_FTZ      },
    { "daz",      FCSR_I | FCSR_DAZ      },
};
#define NMODES (sizeof modes / sizeof modes[0])

/*
 * p7 is built with pins rather than pmask: the byte view needs all 128
 * predicate bits and 'pmask pN, 128' wraps to an empty mask (issue #377).
 *
 * FCSR is armed after the operands are loaded and read back before the result
 * is stored, so only the instruction under test lies between the two.
 */
#define GEN_FP2(name, insn, view)                                             \
    static unsigned long name##_p0(void *out, const void *a, const void *b,   \
                                   unsigned long fcsr_in)                     \
    {                                                                         \
        unsigned long fcsr_out;                                               \
                                                                              \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[b]]\n\t"                                         \
            "mts  fcsr, %[fin]\n\t"                                           \
            #insn " " #view "0, p0, " #view "1, " #view "2\n\t"               \
            "mfs  %[fout], fcsr\n\t"                                          \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : [fout] "=&r"(fcsr_out)                                          \
            : [out] "r"(out), [a] "r"(a), [b] "r"(b), [fin] "r"(fcsr_in)      \
            : "memory", "v0", "v1", "v2");                                    \
        return fcsr_out;                                                      \
    }                                                                         \
    static unsigned long name##_p7(void *out, const void *a, const void *b,   \
                                   unsigned long fcsr_in)                     \
    {                                                                         \
        unsigned long ones = ~0UL, fcsr_out;                                  \
                                                                              \
        __asm__ __volatile__(                                                 \
            "pins p7, %[ones], 0\n\t"                                         \
            "pins p7, %[ones], 1\n\t"                                         \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[b]]\n\t"                                         \
            "mts  fcsr, %[fin]\n\t"                                           \
            #insn " " #view "0, p7, " #view "1, " #view "2\n\t"               \
            "mfs  %[fout], fcsr\n\t"                                          \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : [fout] "=&r"(fcsr_out)                                          \
            : [out] "r"(out), [a] "r"(a), [b] "r"(b), [fin] "r"(fcsr_in),     \
              [ones] "r"(ones)                                                \
            : "memory", "v0", "v1", "v2", "p7");                              \
        return fcsr_out;                                                      \
    }

GEN_FP2(vadd_f, vadd, f)
GEN_FP2(vadd_d, vadd, d)
GEN_FP2(vsub_f, vsub, f)
GEN_FP2(vsub_d, vsub, d)
GEN_FP2(vmul_f, vmul, f)
GEN_FP2(vmul_d, vmul, d)

typedef unsigned long (*fp2_fn)(void *, const void *, const void *,
                                unsigned long);

struct fp2_case {
    const char *name;
    fp2_fn p0;
    fp2_fn p7;
    unsigned esz;
};

static const struct fp2_case cases[] = {
    { "vadd.f", vadd_f_p0, vadd_f_p7, 4 },
    { "vadd.d", vadd_d_p0, vadd_d_p7, 8 },
    { "vsub.f", vsub_f_p0, vsub_f_p7, 4 },
    { "vsub.d", vsub_d_p0, vsub_d_p7, 8 },
    { "vmul.f", vmul_f_p0, vmul_f_p7, 4 },
    { "vmul.d", vmul_d_p0, vmul_d_p7, 8 },
};
#define NCASES (sizeof cases / sizeof cases[0])

/*
 * Operand pairs, chosen so that between the three ops every branch of the
 * anomaly test is taken.  The comment on each says what it is there to reach;
 * the op that reaches it is named where it is not all three.
 */
static const uint32_t pair_f32[][2] = {
    { 0x3f800000, 0x40000000 },  /* 1.0, 2.0     -- exact, fast path expected */
    { 0x3f800000, 0x322bcc77 },  /* 1.0, 1e-8    -- inexact result */
    { 0x40490fdb, 0x3fc00000 },  /* pi, 1.5      -- ordinary */
    { 0x3f800000, 0xbf800000 },  /* 1.0, -1.0    -- add: exact zero result */
    { 0x00000000, 0x00000000 },  /* +0, +0 */
    { 0x80000000, 0x80000000 },  /* -0, -0       -- result sign */
    { 0x00000000, 0x80000000 },  /* +0, -0       -- result sign */
    { 0x3f800000, 0x00000000 },  /* 1.0, +0      -- mul: exact zero result */
    { 0x00000001, 0x3f800000 },  /* denorm, 1.0  -- denormal operand */
    { 0x007fffff, 0x00000001 },  /* denorm, denorm */
    { 0x00800000, 0x00800000 },  /* min normal x2 -- mul: denormal result */
    { 0x00800001, 0x00800000 },  /* sub: denormal result */
    { 0x0c000000, 0x0c000000 },  /* mul: underflows all the way to zero */
    { 0x7f7fffff, 0x7f7fffff },  /* max, max     -- overflow to Inf */
    { 0x3f800000, 0x7f800000 },  /* 1.0, Inf */
    { 0x7f800000, 0x7f800000 },  /* Inf, Inf     -- sub: Inf - Inf = NaN */
    { 0x00000000, 0x7f800000 },  /* +0, Inf      -- mul: invalid */
    { 0x7fc00001, 0x3f800000 },  /* qNaN, 1.0    -- payload propagation */
    { 0x7f800001, 0x3f800000 },  /* sNaN, 1.0    -- invalid + quieting */
    { 0x7fc00001, 0x7fc00002 },  /* qNaN, qNaN   -- 2-operand NaN rule */
};

static const uint64_t pair_f64[][2] = {
    { 0x3ff0000000000000ULL, 0x4000000000000000ULL },  /* 1.0, 2.0 */
    { 0x3ff0000000000000ULL, 0x3c479ca10c924223ULL },  /* 1.0, 1e-17 */
    { 0x400921fb54442d18ULL, 0x3ff8000000000000ULL },  /* pi, 1.5 */
    { 0x3ff0000000000000ULL, 0xbff0000000000000ULL },  /* 1.0, -1.0 */
    { 0x0000000000000000ULL, 0x0000000000000000ULL },  /* +0, +0 */
    { 0x8000000000000000ULL, 0x8000000000000000ULL },  /* -0, -0 */
    { 0x0000000000000000ULL, 0x8000000000000000ULL },  /* +0, -0 */
    { 0x3ff0000000000000ULL, 0x0000000000000000ULL },  /* 1.0, +0 */
    { 0x0000000000000001ULL, 0x3ff0000000000000ULL },  /* denorm, 1.0 */
    { 0x000fffffffffffffULL, 0x0000000000000001ULL },  /* denorm, denorm */
    { 0x0010000000000000ULL, 0x0010000000000000ULL },  /* min normal x2 */
    { 0x0010000000000001ULL, 0x0010000000000000ULL },  /* denormal result */
    { 0x0180000000000000ULL, 0x0180000000000000ULL },  /* mul: -> zero */
    { 0x7fefffffffffffffULL, 0x7fefffffffffffffULL },  /* max, max */
    { 0x3ff0000000000000ULL, 0x7ff0000000000000ULL },  /* 1.0, Inf */
    { 0x7ff0000000000000ULL, 0x7ff0000000000000ULL },  /* Inf, Inf */
    { 0x0000000000000000ULL, 0x7ff0000000000000ULL },  /* +0, Inf */
    { 0x7ff8000000000001ULL, 0x3ff0000000000000ULL },  /* qNaN, 1.0 */
    { 0x7ff0000000000001ULL, 0x3ff0000000000000ULL },  /* sNaN, 1.0 */
    { 0x7ff8000000000001ULL, 0x7ff8000000000002ULL },  /* qNaN, qNaN */
};
#define NPAIR (sizeof pair_f32 / sizeof pair_f32[0])

/* Benign filler for the "only lane 0 is interesting" variant. */
#define FILL_F32_A 0x3fc00000u          /* 1.5  */
#define FILL_F32_B 0x40100000u          /* 2.25 */
#define FILL_F64_A 0x3ff8000000000000ULL
#define FILL_F64_B 0x4002000000000000ULL

static void get_pair(unsigned esz, unsigned i, uint64_t *a, uint64_t *b)
{
    if (esz == 4) {
        *a = pair_f32[i][0];
        *b = pair_f32[i][1];
    } else {
        *a = pair_f64[i][0];
        *b = pair_f64[i][1];
    }
}

static void get_fill(unsigned esz, uint64_t *a, uint64_t *b)
{
    if (esz == 4) {
        *a = FILL_F32_A;
        *b = FILL_F32_B;
    } else {
        *a = FILL_F64_A;
        *b = FILL_F64_B;
    }
}

int main(void)
{
    _Alignas(128) uint8_t va[VBYTES], vb[VBYTES];
    _Alignas(128) uint8_t o0[VBYTES], o7[VBYTES];
    unsigned long checks = 0;
    int failures = 0;
    unsigned c, i, k, lane0_only, seed;

    for (c = 0; c < NCASES; c++) {
        const struct fp2_case *tc = &cases[c];
        unsigned nelem = VBYTES / tc->esz;

        for (i = 0; i < NPAIR; i++) {
            uint64_t pa, pb, fa, fb;

            get_pair(tc->esz, i, &pa, &pb);
            get_fill(tc->esz, &fa, &fb);

            for (lane0_only = 0; lane0_only < 2; lane0_only++) {
                for (k = 0; k < nelem; k++) {
                    int hot = !lane0_only || k == 0;

                    memcpy(va + k * tc->esz, hot ? &pa : &fa, tc->esz);
                    memcpy(vb + k * tc->esz, hot ? &pb : &fb, tc->esz);
                }

                for (seed = 0; seed < NMODES; seed++) {
                    unsigned long fin = modes[seed].fcsr;
                    unsigned long f0, f7;

                    memset(o0, 0xAA, sizeof o0);
                    memset(o7, 0x55, sizeof o7);
                    f0 = tc->p0(o0, va, vb, fin) & FCSR_STICKY;
                    f7 = tc->p7(o7, va, vb, fin) & FCSR_STICKY;

                    checks++;
                    if (memcmp(o0, o7, sizeof o0) != 0 || f0 != f7) {
                        uint64_t g0 = 0, g7 = 0;
                        unsigned bad = 0;

                        while (bad < nelem &&
                               memcmp(o0 + bad * tc->esz, o7 + bad * tc->esz,
                                      tc->esz) == 0) {
                            bad++;
                        }
                        if (bad < nelem) {
                            memcpy(&g0, o0 + bad * tc->esz, tc->esz);
                            memcpy(&g7, o7 + bad * tc->esz, tc->esz);
                        }
                        failures++;
                        printf("FAIL %-7s pair %2u %s mode %-8s "
                               "a %016" PRIx64 " b %016" PRIx64 " : "
                               "elem %u fast %016" PRIx64 " soft %016" PRIx64
                               " fcsr %05lx/%05lx\n",
                               tc->name, i,
                               lane0_only ? "lane0" : "all  ",
                               modes[seed].name,
                               pa, pb, bad, g0, g7, f0, f7);
                    }
                }
            }
        }
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %lu checks\n", checks);
    return 0;
}
