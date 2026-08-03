/*
 * Tachyum vector-averaging test: vavg / vavgc / vavgs / vavgcs.
 *
 * These compute (a + b) >> 1 per element -- vavgc/vavgcs round up, vavgs/
 * vavgcs treat the operands as signed.  QEMU used to evaluate all sixteen
 * through a helper that averaged in double width; the unpredicated case is now
 * a gvec expansion using the overflow-free identity
 *
 *     t = a & b (floor) or a | b (rounding);  d = (a >> 1) + (b >> 1) + (t & 1)
 *
 * (issue #414).  The predicated case still goes through the helper.
 *
 * That split is what this test exploits: running the same operands through p0
 * and through an all-true p7 exercises the new gvec path and the untouched
 * helper against each other **inside one binary**, so the comparison does not
 * depend on having a pre-change qemu to hand.  Both are also checked against a
 * C model, which is what catches the two of them agreeing on a wrong answer.
 *
 * The operand patterns are chosen so the identity is actually load-bearing:
 * pairs whose sum overflows the element width (MAX+MAX, MIN+MIN, -1 + -1) are
 * exactly the cases a naive (a + b) >> 1 gets wrong, and the odd/even mix
 * covers the rounding term.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vavg Bd, Pp, Ba, Bb   PROTO_BPBB   (also H/W/L views for 2/4/8-byte lanes)
 * Vector registers are loaded/stored via the byte view (b<n>) with vld/vst.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */

/*
 * out = <insn> a, b -- once unpredicated (gvec) and once under an all-true
 * p7 (helper).
 *
 * p7 is built with pins rather than pmask: the byte view has 128 elements and
 * so needs all 128 predicate bits, but 'pmask pN, 128' wraps to an empty mask
 * (imm8 % PLEN_BITS, issue #377) and 'pmask pN, 127' leaves element 127
 * inactive -- which the helper then correctly zeroes, producing a mismatch
 * against the unpredicated gvec result that is the test's fault, not the
 * target's.
 */
#define GEN_AVG(name, insn, view)                                             \
    static void name##_p0(void *out, const void *a, const void *b)            \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[b]]\n\t"                                         \
            #insn " " #view "0, p0, " #view "1, " #view "2\n\t"               \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [b] "r"(b)                        \
            : "memory", "v0", "v1", "v2");                                    \
    }                                                                         \
    static void name##_p7(void *out, const void *a, const void *b)            \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            "pins  p7, %[ones], 0\n\t"                                        \
            "pins  p7, %[ones], 1\n\t"                                        \
            "vld   b1, p0, [%[a]]\n\t"                                        \
            "vld   b2, p0, [%[b]]\n\t"                                        \
            #insn " " #view "0, p7, " #view "1, " #view "2\n\t"               \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [a] "r"(a), [b] "r"(b), [ones] "r"(ones)      \
            : "memory", "v0", "v1", "v2", "p7");                              \
    }

GEN_AVG(vavg_b,   vavg,   b)
GEN_AVG(vavg_h,   vavg,   h)
GEN_AVG(vavg_w,   vavg,   w)
GEN_AVG(vavg_l,   vavg,   l)
GEN_AVG(vavgc_b,  vavgc,  b)
GEN_AVG(vavgc_h,  vavgc,  h)
GEN_AVG(vavgc_w,  vavgc,  w)
GEN_AVG(vavgc_l,  vavgc,  l)
GEN_AVG(vavgs_b,  vavgs,  b)
GEN_AVG(vavgs_h,  vavgs,  h)
GEN_AVG(vavgs_w,  vavgs,  w)
GEN_AVG(vavgs_l,  vavgs,  l)
GEN_AVG(vavgcs_b, vavgcs, b)
GEN_AVG(vavgcs_h, vavgcs, h)
GEN_AVG(vavgcs_w, vavgcs, w)
GEN_AVG(vavgcs_l, vavgcs, l)

typedef void (*avg_fn)(void *, const void *, const void *);

struct avg_case {
    const char *name;
    avg_fn p0;
    avg_fn p7;
    unsigned esz;               /* element size in bytes */
    int is_signed;
    int rounding;
};

static const struct avg_case cases[] = {
    { "vavg.b",   vavg_b_p0,   vavg_b_p7,   1, 0, 0 },
    { "vavg.h",   vavg_h_p0,   vavg_h_p7,   2, 0, 0 },
    { "vavg.w",   vavg_w_p0,   vavg_w_p7,   4, 0, 0 },
    { "vavg.l",   vavg_l_p0,   vavg_l_p7,   8, 0, 0 },
    { "vavgc.b",  vavgc_b_p0,  vavgc_b_p7,  1, 0, 1 },
    { "vavgc.h",  vavgc_h_p0,  vavgc_h_p7,  2, 0, 1 },
    { "vavgc.w",  vavgc_w_p0,  vavgc_w_p7,  4, 0, 1 },
    { "vavgc.l",  vavgc_l_p0,  vavgc_l_p7,  8, 0, 1 },
    { "vavgs.b",  vavgs_b_p0,  vavgs_b_p7,  1, 1, 0 },
    { "vavgs.h",  vavgs_h_p0,  vavgs_h_p7,  2, 1, 0 },
    { "vavgs.w",  vavgs_w_p0,  vavgs_w_p7,  4, 1, 0 },
    { "vavgs.l",  vavgs_l_p0,  vavgs_l_p7,  8, 1, 0 },
    { "vavgcs.b", vavgcs_b_p0, vavgcs_b_p7, 1, 1, 1 },
    { "vavgcs.h", vavgcs_h_p0, vavgcs_h_p7, 2, 1, 1 },
    { "vavgcs.w", vavgcs_w_p0, vavgcs_w_p7, 4, 1, 1 },
    { "vavgcs.l", vavgcs_l_p0, vavgcs_l_p7, 8, 1, 1 },
};
#define NCASES (sizeof cases / sizeof cases[0])

/* Read/write one element of a byte buffer at the given element size. */
static uint64_t elem_get(const uint8_t *p, unsigned idx, unsigned esz)
{
    uint64_t v = 0;

    memcpy(&v, p + idx * esz, esz);
    return v;
}

static void elem_put(uint8_t *p, unsigned idx, unsigned esz, uint64_t v)
{
    memcpy(p + idx * esz, &v, esz);
}

/* The rule, evaluated in 128-bit so no intermediate can overflow. */
static uint64_t avg_model(uint64_t a, uint64_t b, unsigned esz,
                          int is_signed, int rounding)
{
    unsigned bits = esz * 8;
    __int128 sa, sb, r;

    if (is_signed) {
        /* Sign-extend the element out of its container. */
        sa = (__int128)(int64_t)(a << (64 - bits)) >> (64 - bits);
        sb = (__int128)(int64_t)(b << (64 - bits)) >> (64 - bits);
    } else {
        sa = (__int128)a;
        sb = (__int128)b;
    }
    r = (sa + sb + (rounding ? 1 : 0)) >> 1;

    /* Truncate back into the element. */
    if (bits == 64) {
        return (uint64_t)r;
    }
    return (uint64_t)r & (((uint64_t)1 << bits) - 1);
}

static int failures;
static unsigned long checks;

int main(void)
{
    /*
     * Per-element operand bytes.  Each 8-byte group is a value that is
     * "extreme" at every element size at once -- all-zero, all-ones (which is
     * MAX unsigned and -1 signed), 0x80.. (MIN signed / high bit), 0x7f..
     * (MAX signed), plus odd/even mixes for the rounding term.
     */
    static const uint8_t patterns[][8] = {
        { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
        { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff },
        { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 },
        { 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f },
        { 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01 },
        { 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02 },
        { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef },
        { 0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10 },
    };
    const unsigned np = sizeof patterns / sizeof patterns[0];

    _Alignas(128) uint8_t a[VBYTES], b[VBYTES];
    _Alignas(128) uint8_t o0[VBYTES], o7[VBYTES];
    unsigned c, i, j, k;

    for (c = 0; c < NCASES; c++) {
        const struct avg_case *tc = &cases[c];
        unsigned nelem = VBYTES / tc->esz;

        for (i = 0; i < np; i++) {
            for (j = 0; j < np; j++) {
                for (k = 0; k < VBYTES; k++) {
                    a[k] = patterns[i][k % 8];
                    b[k] = patterns[j][k % 8];
                }
                memset(o0, 0xAA, sizeof o0);
                memset(o7, 0x55, sizeof o7);

                tc->p0(o0, a, b);
                tc->p7(o7, a, b);

                for (k = 0; k < nelem; k++) {
                    uint64_t ea = elem_get(a, k, tc->esz);
                    uint64_t eb = elem_get(b, k, tc->esz);
                    uint64_t exp = avg_model(ea, eb, tc->esz,
                                             tc->is_signed, tc->rounding);
                    uint64_t g0 = elem_get(o0, k, tc->esz);
                    uint64_t g7 = elem_get(o7, k, tc->esz);

                    checks++;
                    if (g0 != exp || g7 != exp) {
                        failures++;
                        printf("FAIL %-9s pat %u/%u elem %u : gvec %" PRIx64
                               " helper %" PRIx64 " exp %" PRIx64 "\n",
                               tc->name, i, j, k, g0, g7, exp);
                        /* One report per pattern pair is enough. */
                        break;
                    }
                }
            }
        }
    }

    /* Silence the unused-function warning for elem_put in case it drifts. */
    (void)elem_put;

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
