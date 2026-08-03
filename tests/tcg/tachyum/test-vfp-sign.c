/*
 * Tachyum vector FP sign test: vabs / vnabs / vneg on bf16, f32 and f64.
 *
 * These clear, set and flip the sign bit respectively.  They touch no
 * softfloat state, raise no exceptions and do not canonicalise NaNs, so QEMU
 * now expands the unpredicated case as tcg_gen_gvec_andi/ori/xori -- the
 * vector analogue of the already-inline scalar FABS/FNABS/FNEG -- instead of
 * calling a helper (issue #416).  The predicated case still goes through the
 * helper.
 *
 * That split is what this test exploits: the same operands run through p0 and
 * through an all-true p7, exercising the new gvec path and the untouched
 * helper against each other **inside one binary**, so the comparison does not
 * need a pre-change qemu to hand.  Both are also checked against a C model.
 *
 * Operands are raw bit patterns rather than C floats, and the model is bitwise
 * for the same reason the target is: these instructions must leave the payload
 * of a signalling NaN alone and must not normalise a denormal.  Passing them
 * through a C float would hide exactly that.  The pattern list therefore
 * includes both NaN kinds, both infinities, both zeroes and a denormal at
 * every width.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vabs BFd, Pp, BFa   PROTO_BFPBF   (F/D views for f32/f64)
 * Note the integer vabs (PROTO_BPB and friends) is a different instruction --
 * the FP one is selected by the bf/f/d register views.
 * Vector registers are loaded/stored via the byte view (b<n>) with vld/vst.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */

/*
 * p7 is built with pins rather than pmask: the byte view has 128 elements and
 * so needs all 128 predicate bits, but 'pmask pN, 128' wraps to an empty mask
 * (imm8 % PLEN_BITS, issue #377) and 'pmask pN, 127' would leave element 127
 * inactive -- a mismatch that is the test's fault, not the target's.
 */
#define GEN_FP_SIGN(name, insn, view)                                         \
    static void name##_p0(void *out, const void *a)                           \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            #insn " " #view "0, p0, " #view "1\n\t"                           \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a) : "memory", "v0", "v1");           \
    }                                                                         \
    static void name##_p7(void *out, const void *a)                           \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            "pins p7, %[ones], 0\n\t"                                         \
            "pins p7, %[ones], 1\n\t"                                         \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            #insn " " #view "0, p7, " #view "1\n\t"                           \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [ones] "r"(ones)                  \
            : "memory", "v0", "v1", "p7");                                    \
    }

GEN_FP_SIGN(vabs_bf,  vabs,  bf)
GEN_FP_SIGN(vabs_f,   vabs,  f)
GEN_FP_SIGN(vabs_d,   vabs,  d)
GEN_FP_SIGN(vnabs_bf, vnabs, bf)
GEN_FP_SIGN(vnabs_f,  vnabs, f)
GEN_FP_SIGN(vnabs_d,  vnabs, d)
GEN_FP_SIGN(vneg_bf,  vneg,  bf)
GEN_FP_SIGN(vneg_f,   vneg,  f)
GEN_FP_SIGN(vneg_d,   vneg,  d)

enum op_kind { OP_ABS, OP_NABS, OP_NEG };

typedef void (*sign_fn)(void *, const void *);

struct sign_case {
    const char *name;
    sign_fn p0;
    sign_fn p7;
    unsigned esz;
    enum op_kind kind;
};

static const struct sign_case cases[] = {
    { "vabs.bf",  vabs_bf_p0,  vabs_bf_p7,  2, OP_ABS  },
    { "vabs.f",   vabs_f_p0,   vabs_f_p7,   4, OP_ABS  },
    { "vabs.d",   vabs_d_p0,   vabs_d_p7,   8, OP_ABS  },
    { "vnabs.bf", vnabs_bf_p0, vnabs_bf_p7, 2, OP_NABS },
    { "vnabs.f",  vnabs_f_p0,  vnabs_f_p7,  4, OP_NABS },
    { "vnabs.d",  vnabs_d_p0,  vnabs_d_p7,  8, OP_NABS },
    { "vneg.bf",  vneg_bf_p0,  vneg_bf_p7,  2, OP_NEG  },
    { "vneg.f",   vneg_f_p0,   vneg_f_p7,   4, OP_NEG  },
    { "vneg.d",   vneg_d_p0,   vneg_d_p7,   8, OP_NEG  },
};
#define NCASES (sizeof cases / sizeof cases[0])

/* Raw bit patterns per width: +0, -0, 1.0, -1.0, inf, -inf, qNaN, sNaN,
 * a denormal, and an arbitrary finite value. */
static const uint64_t pat_bf16[] = {
    0x0000, 0x8000, 0x3f80, 0xbf80, 0x7f80, 0xff80,
    0x7fc1, 0x7f81, 0x0001, 0x4049,
};
static const uint64_t pat_f32[] = {
    0x00000000, 0x80000000, 0x3f800000, 0xbf800000,
    0x7f800000, 0xff800000, 0x7fc00001, 0x7f800001,
    0x00000001, 0x40490fdb,
};
static const uint64_t pat_f64[] = {
    0x0000000000000000ULL, 0x8000000000000000ULL,
    0x3ff0000000000000ULL, 0xbff0000000000000ULL,
    0x7ff0000000000000ULL, 0xfff0000000000000ULL,
    0x7ff8000000000001ULL, 0x7ff0000000000001ULL,
    0x0000000000000001ULL, 0x400921fb54442d18ULL,
};
#define NPAT (sizeof pat_f64 / sizeof pat_f64[0])

static uint64_t pattern(unsigned esz, unsigned i)
{
    switch (esz) {
    case 2:  return pat_bf16[i];
    case 4:  return pat_f32[i];
    default: return pat_f64[i];
    }
}

static uint64_t sign_model(uint64_t a, unsigned esz, enum op_kind kind)
{
    uint64_t sign = 1ULL << (esz * 8 - 1);

    switch (kind) {
    case OP_ABS:  return a & ~sign;
    case OP_NABS: return a | sign;
    case OP_NEG:
    default:      return a ^ sign;
    }
}

int main(void)
{
    _Alignas(128) uint8_t a[VBYTES];
    _Alignas(128) uint8_t o0[VBYTES], o7[VBYTES];
    unsigned long checks = 0;
    int failures = 0;
    unsigned c, i, k;

    for (c = 0; c < NCASES; c++) {
        const struct sign_case *tc = &cases[c];
        unsigned nelem = VBYTES / tc->esz;

        for (i = 0; i < NPAT; i++) {
            /*
             * Every lane gets a different pattern, rotated by i, so a lane
             * that is skipped or written with a neighbour's value shows up.
             */
            for (k = 0; k < nelem; k++) {
                uint64_t e = pattern(tc->esz, (i + k) % NPAT);

                memcpy(a + k * tc->esz, &e, tc->esz);
            }
            memset(o0, 0xAA, sizeof o0);
            memset(o7, 0x55, sizeof o7);
            tc->p0(o0, a);
            tc->p7(o7, a);

            for (k = 0; k < nelem; k++) {
                uint64_t ea = 0, g0 = 0, g7 = 0, exp;

                memcpy(&ea, a + k * tc->esz, tc->esz);
                memcpy(&g0, o0 + k * tc->esz, tc->esz);
                memcpy(&g7, o7 + k * tc->esz, tc->esz);
                exp = sign_model(ea, tc->esz, tc->kind);

                checks++;
                if (g0 != exp || g7 != exp) {
                    failures++;
                    printf("FAIL %-9s pat %u elem %u in %" PRIx64 " : gvec %"
                           PRIx64 " helper %" PRIx64 " exp %" PRIx64 "\n",
                           tc->name, i, k, ea, g0, g7, exp);
                    break;              /* one report per pattern */
                }
            }
        }
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
