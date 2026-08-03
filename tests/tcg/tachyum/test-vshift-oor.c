/*
 * Tachyum vector shift out-of-range counts: vshl / vshr / vsar in their
 * per-lane vector-count (PROTO_BPBB) and uimm6 immediate (PROTO_BPBU6) forms.
 *
 * A count at or above the element width is architecturally defined -- the
 * result is a zero fill (vshl/vshr) or a sign fill (vsar); it is not reduced
 * modulo the width.  The register form (test-vshift-r.c) already pins this;
 * the two forms here have their own paths and their own ways to get it wrong:
 *
 *  - predicated, the helpers apply a per-lane value macro, and the arithmetic
 *    shift was wired to the logical-shift macro, turning the out-of-range
 *    sign fill into a zero fill for negative lanes;
 *  - unpredicated immediate, the translator fed the raw uimm6 to core TCG's
 *    gvec shift-by-immediate expanders, whose contract is count < width
 *    (tcg_debug_assert; whatever the host backend happens to emit otherwise).
 *
 * As in test-vshift-r.c, each operation runs unpredicated (gvec) and under an
 * all-true p7 (helper) so the two paths check each other inside one binary,
 * and both are compared against a C model.  With p7 all-true, every lane is
 * active, so the zero-vs-merge distinction of the inactive lanes never enters
 * the expected values.
 *
 * p7 is built with pins rather than pmask: the byte view needs all 128
 * predicate bits and 'pmask pN, 128' wraps to an empty mask (issue #377).
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vsar Bd, Pp, Ba, Bb     PROTO_BPBB    per-lane counts
 *   vsar Bd, Pp, Ba, uimm6  PROTO_BPBU6   immediate count
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */

enum op_kind { OP_SHL, OP_SHR, OP_SAR };

/* out = <insn> a, cnt with per-lane counts, unpredicated and all-true p7. */
#define GEN_SHIFT_V(name, insn, view)                                         \
    static void name##_p0(void *out, const void *a, const void *cnt)          \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[cnt]]\n\t"                                       \
            #insn " " #view "0, p0, " #view "1, " #view "2\n\t"               \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [cnt] "r"(cnt)                    \
            : "memory", "v0", "v1", "v2");                                    \
    }                                                                         \
    static void name##_p7(void *out, const void *a, const void *cnt)          \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            "pins  p7, %[ones], 0\n\t"                                        \
            "pins  p7, %[ones], 1\n\t"                                        \
            "vld   b1, p0, [%[a]]\n\t"                                        \
            "vld   b2, p0, [%[cnt]]\n\t"                                      \
            #insn " " #view "0, p7, " #view "1, " #view "2\n\t"               \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [a] "r"(a), [cnt] "r"(cnt),                   \
                [ones] "r"(ones)                                              \
            : "memory", "v0", "v1", "v2", "p7");                              \
    }

GEN_SHIFT_V(vshl_b, vshl, b)
GEN_SHIFT_V(vshl_h, vshl, h)
GEN_SHIFT_V(vshl_w, vshl, w)
GEN_SHIFT_V(vshl_l, vshl, l)
GEN_SHIFT_V(vshr_b, vshr, b)
GEN_SHIFT_V(vshr_h, vshr, h)
GEN_SHIFT_V(vshr_w, vshr, w)
GEN_SHIFT_V(vshr_l, vshr, l)
GEN_SHIFT_V(vsar_b, vsar, b)
GEN_SHIFT_V(vsar_h, vsar, h)
GEN_SHIFT_V(vsar_w, vsar, w)
GEN_SHIFT_V(vsar_l, vsar, l)

/* out = <insn> a, #imm, unpredicated and all-true p7. */
#define GEN_SHIFT_I(op, insn, view, esz, kind, imm)                           \
    static void op##_##view##_i##imm##_p0(void *out, const void *a)           \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            #insn " " #view "0, p0, " #view "1, " #imm "\n\t"                 \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a)                                    \
            : "memory", "v0", "v1");                                          \
    }                                                                         \
    static void op##_##view##_i##imm##_p7(void *out, const void *a)           \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            "pins  p7, %[ones], 0\n\t"                                        \
            "pins  p7, %[ones], 1\n\t"                                        \
            "vld   b1, p0, [%[a]]\n\t"                                        \
            #insn " " #view "0, p7, " #view "1, " #imm "\n\t"                 \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [a] "r"(a), [ones] "r"(ones)                  \
            : "memory", "v0", "v1", "p7");                                    \
    }

/*
 * The immediate list steps across every element width's boundary (7/8, 15/16,
 * 31/32/33) up to the uimm6 maximum, so each width sees both its largest
 * in-range count and several out-of-range ones.
 */
#define FOR_IMMS(X, op, insn, view, esz, kind) \
    X(op, insn, view, esz, kind, 0)            \
    X(op, insn, view, esz, kind, 7)            \
    X(op, insn, view, esz, kind, 8)            \
    X(op, insn, view, esz, kind, 15)           \
    X(op, insn, view, esz, kind, 16)           \
    X(op, insn, view, esz, kind, 31)           \
    X(op, insn, view, esz, kind, 32)           \
    X(op, insn, view, esz, kind, 33)           \
    X(op, insn, view, esz, kind, 63)

#define FOR_OPS_VIEWS(F, X)                    \
    F(X, shl, vshl, b, 1, OP_SHL)              \
    F(X, shl, vshl, h, 2, OP_SHL)              \
    F(X, shl, vshl, w, 4, OP_SHL)              \
    F(X, shl, vshl, l, 8, OP_SHL)              \
    F(X, shr, vshr, b, 1, OP_SHR)              \
    F(X, shr, vshr, h, 2, OP_SHR)              \
    F(X, shr, vshr, w, 4, OP_SHR)              \
    F(X, shr, vshr, l, 8, OP_SHR)              \
    F(X, sar, vsar, b, 1, OP_SAR)              \
    F(X, sar, vsar, h, 2, OP_SAR)              \
    F(X, sar, vsar, w, 4, OP_SAR)              \
    F(X, sar, vsar, l, 8, OP_SAR)

FOR_OPS_VIEWS(FOR_IMMS, GEN_SHIFT_I)

typedef void (*shiftv_fn)(void *, const void *, const void *);
typedef void (*shifti_fn)(void *, const void *);

struct shiftv_case {
    const char *name;
    shiftv_fn p0;
    shiftv_fn p7;
    unsigned esz;
    enum op_kind kind;
};

static const struct shiftv_case vcases[] = {
    { "vshl.v.b", vshl_b_p0, vshl_b_p7, 1, OP_SHL },
    { "vshl.v.h", vshl_h_p0, vshl_h_p7, 2, OP_SHL },
    { "vshl.v.w", vshl_w_p0, vshl_w_p7, 4, OP_SHL },
    { "vshl.v.l", vshl_l_p0, vshl_l_p7, 8, OP_SHL },
    { "vshr.v.b", vshr_b_p0, vshr_b_p7, 1, OP_SHR },
    { "vshr.v.h", vshr_h_p0, vshr_h_p7, 2, OP_SHR },
    { "vshr.v.w", vshr_w_p0, vshr_w_p7, 4, OP_SHR },
    { "vshr.v.l", vshr_l_p0, vshr_l_p7, 8, OP_SHR },
    { "vsar.v.b", vsar_b_p0, vsar_b_p7, 1, OP_SAR },
    { "vsar.v.h", vsar_h_p0, vsar_h_p7, 2, OP_SAR },
    { "vsar.v.w", vsar_w_p0, vsar_w_p7, 4, OP_SAR },
    { "vsar.v.l", vsar_l_p0, vsar_l_p7, 8, OP_SAR },
};
#define NVCASES (sizeof vcases / sizeof vcases[0])

struct shifti_case {
    const char *name;
    shifti_fn p0;
    shifti_fn p7;
    unsigned esz;
    enum op_kind kind;
    unsigned imm;
};

#define ICASE_ENTRY(op, insn, view, esz_, kind, imm)                          \
    { #insn ".i." #view " #" #imm, op##_##view##_i##imm##_p0,                 \
      op##_##view##_i##imm##_p7, esz_, kind, imm },

static const struct shifti_case icases[] = {
    FOR_OPS_VIEWS(FOR_IMMS, ICASE_ENTRY)
};
#define NICASES (sizeof icases / sizeof icases[0])

static uint64_t elem_get(const uint8_t *p, unsigned idx, unsigned esz)
{
    uint64_t v = 0;

    memcpy(&v, p + idx * esz, esz);
    return v;
}

static void elem_set(uint8_t *p, unsigned idx, unsigned esz, uint64_t v)
{
    memcpy(p + idx * esz, &v, esz);
}

/* The rule under test, evaluated on a value held in a 64-bit container. */
static uint64_t shift_model(uint64_t a, uint64_t amount, unsigned esz,
                            enum op_kind kind)
{
    unsigned bits = esz * 8;
    uint64_t mask = bits == 64 ? ~0ULL : (1ULL << bits) - 1;
    int64_t sa = (int64_t)(a << (64 - bits)) >> (64 - bits);
    uint64_t r;

    switch (kind) {
    case OP_SHL:
        r = amount < bits ? a << amount : 0;
        break;
    case OP_SHR:
        r = amount < bits ? (a & mask) >> amount : 0;
        break;
    case OP_SAR:
    default:
        /* Out of range replicates the sign, same as a shift by bits-1. */
        r = (uint64_t)(sa >> (amount < bits ? amount : bits - 1));
        break;
    }
    return r & mask;
}

/*
 * Per-lane counts: every element width's boundary plus values that are only
 * out of range once truncated to a narrow element, plus sign-bit-only values
 * a signed reading would mistake for small negative (in-range-backwards)
 * counts.  Wider-than-the-element entries truncate on the store into the
 * count vector, exactly as the guest sees them.
 */
static const uint64_t counts[] = {
    0, 1, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 255,
    256, 0x8000, 0x80000000ULL, 0x8000000000000000ULL, ~0ULL,
};
#define NCOUNT (sizeof counts / sizeof counts[0])

static const uint8_t patterns[][8] = {
    { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef },
    { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff },  /* -1 signed */
    { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 },  /* sign bit only */
    { 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f },
    { 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01 },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
};
#define NPAT (sizeof patterns / sizeof patterns[0])

int main(void)
{
    _Alignas(128) uint8_t a[VBYTES], cnt[VBYTES];
    _Alignas(128) uint8_t o0[VBYTES], o7[VBYTES];
    unsigned long checks = 0;
    int failures = 0;
    unsigned c, i, k;

    for (c = 0; c < NVCASES; c++) {
        const struct shiftv_case *tc = &vcases[c];
        unsigned nelem = VBYTES / tc->esz;

        for (k = 0; k < nelem; k++) {
            elem_set(cnt, k, tc->esz, counts[k % NCOUNT]);
        }

        for (i = 0; i < NPAT; i++) {
            for (k = 0; k < VBYTES; k++) {
                a[k] = patterns[i][k % 8];
            }

            memset(o0, 0xAA, sizeof o0);
            memset(o7, 0x55, sizeof o7);
            tc->p0(o0, a, cnt);
            tc->p7(o7, a, cnt);

            for (k = 0; k < nelem; k++) {
                uint64_t ea = elem_get(a, k, tc->esz);
                uint64_t amt = elem_get(cnt, k, tc->esz);
                uint64_t exp = shift_model(ea, amt, tc->esz, tc->kind);
                uint64_t g0 = elem_get(o0, k, tc->esz);
                uint64_t g7 = elem_get(o7, k, tc->esz);

                checks++;
                if (g0 != exp || g7 != exp) {
                    failures++;
                    printf("FAIL %-9s pat %u amt 0x%" PRIx64 " elem %u : "
                           "gvec %" PRIx64 " helper %" PRIx64
                           " exp %" PRIx64 "\n",
                           tc->name, i, amt, k, g0, g7, exp);
                    /* One report per pattern is enough. */
                    break;
                }
            }
        }
    }

    for (c = 0; c < NICASES; c++) {
        const struct shifti_case *tc = &icases[c];
        unsigned nelem = VBYTES / tc->esz;

        for (i = 0; i < NPAT; i++) {
            for (k = 0; k < VBYTES; k++) {
                a[k] = patterns[i][k % 8];
            }

            memset(o0, 0xAA, sizeof o0);
            memset(o7, 0x55, sizeof o7);
            tc->p0(o0, a);
            tc->p7(o7, a);

            for (k = 0; k < nelem; k++) {
                uint64_t ea = elem_get(a, k, tc->esz);
                uint64_t exp = shift_model(ea, tc->imm, tc->esz, tc->kind);
                uint64_t g0 = elem_get(o0, k, tc->esz);
                uint64_t g7 = elem_get(o7, k, tc->esz);

                checks++;
                if (g0 != exp || g7 != exp) {
                    failures++;
                    printf("FAIL %-14s pat %u elem %u : "
                           "gvec %" PRIx64 " helper %" PRIx64
                           " exp %" PRIx64 "\n",
                           tc->name, i, k, g0, g7, exp);
                    break;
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
