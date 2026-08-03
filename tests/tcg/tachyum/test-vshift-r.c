/*
 * Tachyum vector shift/rotate-by-IRF test: vshl / vshr / vsar / vrol / vror
 * in their "amount comes from an integer register" forms.
 *
 * Every lane moves by the same scalar count, so QEMU now expands the
 * unpredicated case through core TCG's shift-by-scalar gvec operations
 * (tcg_gen_gvec_shls/shrs/sars/rotls/rotrs) instead of calling a helper
 * (issue #415).  The predicated case still goes through the helper.
 *
 * That split is what this test exploits: the same operands run through p0 and
 * through an all-true p7, exercising the new gvec path and the untouched
 * helper against each other **inside one binary**, so the comparison does not
 * need a pre-change qemu to hand.  Both are also checked against a C model,
 * which is what catches the two of them agreeing on a wrong answer.
 *
 * The amounts are where this can go wrong.  The gvec expanders are only
 * defined for 0 <= amount < element bits, while the guest reads the whole
 * 64-bit register as unsigned and zero-fills (vshl/vshr) or sign-fills (vsar)
 * for anything larger -- so a "negative" amount is a huge unsigned one, out of
 * range, not a small shift the other way.  The amount list therefore steps
 * across every element width's boundary and includes values that are only
 * out of range once the low bits are looked at in isolation (256, 0x100...).
 * The rotates instead trim the amount to the element width, so for them the
 * same list checks that the trim is by width and not by something wider.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vshl Bd, Pp, Ba, Rb   PROTO_BPBR   (also H/W/L views for 2/4/8-byte lanes)
 * Vector registers are loaded/stored via the byte view (b<n>) with vld/vst.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */

/*
 * out = <insn> a, amount -- once unpredicated (gvec) and once under an
 * all-true p7 (helper).
 *
 * p7 is built with pins rather than pmask: the byte view has 128 elements and
 * so needs all 128 predicate bits, but 'pmask pN, 128' wraps to an empty mask
 * (imm8 % PLEN_BITS, issue #377) and 'pmask pN, 127' would leave element 127
 * inactive, which the helper then correctly leaves untouched -- a mismatch
 * against the unpredicated gvec result that is the test's fault, not the
 * target's.
 */
#define GEN_SHIFT(name, insn, view)                                           \
    static void name##_p0(void *out, const void *a, uint64_t amount)          \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            #insn " " #view "0, p0, " #view "1, %[amt]\n\t"                   \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [amt] "r"(amount)                 \
            : "memory", "v0", "v1");                                          \
    }                                                                         \
    static void name##_p7(void *out, const void *a, uint64_t amount)          \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            "pins  p7, %[ones], 0\n\t"                                        \
            "pins  p7, %[ones], 1\n\t"                                        \
            "vld   b1, p0, [%[a]]\n\t"                                        \
            #insn " " #view "0, p7, " #view "1, %[amt]\n\t"                   \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [a] "r"(a), [amt] "r"(amount),                \
                [ones] "r"(ones)                                              \
            : "memory", "v0", "v1", "p7");                                    \
    }

GEN_SHIFT(vshl_b, vshl, b)
GEN_SHIFT(vshl_h, vshl, h)
GEN_SHIFT(vshl_w, vshl, w)
GEN_SHIFT(vshl_l, vshl, l)
GEN_SHIFT(vshr_b, vshr, b)
GEN_SHIFT(vshr_h, vshr, h)
GEN_SHIFT(vshr_w, vshr, w)
GEN_SHIFT(vshr_l, vshr, l)
GEN_SHIFT(vsar_b, vsar, b)
GEN_SHIFT(vsar_h, vsar, h)
GEN_SHIFT(vsar_w, vsar, w)
GEN_SHIFT(vsar_l, vsar, l)
GEN_SHIFT(vrol_b, vrol, b)
GEN_SHIFT(vrol_h, vrol, h)
GEN_SHIFT(vrol_w, vrol, w)
GEN_SHIFT(vrol_l, vrol, l)
GEN_SHIFT(vror_b, vror, b)
GEN_SHIFT(vror_h, vror, h)
GEN_SHIFT(vror_w, vror, w)
GEN_SHIFT(vror_l, vror, l)

enum op_kind { OP_SHL, OP_SHR, OP_SAR, OP_ROL, OP_ROR };

typedef void (*shift_fn)(void *, const void *, uint64_t);

struct shift_case {
    const char *name;
    shift_fn p0;
    shift_fn p7;
    unsigned esz;               /* element size in bytes */
    enum op_kind kind;
};

static const struct shift_case cases[] = {
    { "vshl.b", vshl_b_p0, vshl_b_p7, 1, OP_SHL },
    { "vshl.h", vshl_h_p0, vshl_h_p7, 2, OP_SHL },
    { "vshl.w", vshl_w_p0, vshl_w_p7, 4, OP_SHL },
    { "vshl.l", vshl_l_p0, vshl_l_p7, 8, OP_SHL },
    { "vshr.b", vshr_b_p0, vshr_b_p7, 1, OP_SHR },
    { "vshr.h", vshr_h_p0, vshr_h_p7, 2, OP_SHR },
    { "vshr.w", vshr_w_p0, vshr_w_p7, 4, OP_SHR },
    { "vshr.l", vshr_l_p0, vshr_l_p7, 8, OP_SHR },
    { "vsar.b", vsar_b_p0, vsar_b_p7, 1, OP_SAR },
    { "vsar.h", vsar_h_p0, vsar_h_p7, 2, OP_SAR },
    { "vsar.w", vsar_w_p0, vsar_w_p7, 4, OP_SAR },
    { "vsar.l", vsar_l_p0, vsar_l_p7, 8, OP_SAR },
    { "vrol.b", vrol_b_p0, vrol_b_p7, 1, OP_ROL },
    { "vrol.h", vrol_h_p0, vrol_h_p7, 2, OP_ROL },
    { "vrol.w", vrol_w_p0, vrol_w_p7, 4, OP_ROL },
    { "vrol.l", vrol_l_p0, vrol_l_p7, 8, OP_ROL },
    { "vror.b", vror_b_p0, vror_b_p7, 1, OP_ROR },
    { "vror.h", vror_h_p0, vror_h_p7, 2, OP_ROR },
    { "vror.w", vror_w_p0, vror_w_p7, 4, OP_ROR },
    { "vror.l", vror_l_p0, vror_l_p7, 8, OP_ROR },
};
#define NCASES (sizeof cases / sizeof cases[0])

static uint64_t elem_get(const uint8_t *p, unsigned idx, unsigned esz)
{
    uint64_t v = 0;

    memcpy(&v, p + idx * esz, esz);
    return v;
}

/* The rule under test, evaluated on a value held in a 64-bit container. */
static uint64_t shift_model(uint64_t a, uint64_t amount, unsigned esz,
                            enum op_kind kind)
{
    unsigned bits = esz * 8;
    uint64_t mask = bits == 64 ? ~0ULL : (1ULL << bits) - 1;
    int64_t sa = (int64_t)(a << (64 - bits)) >> (64 - bits);
    unsigned n;
    uint64_t r;

    switch (kind) {
    case OP_SHL:
        r = amount < bits ? a << amount : 0;
        break;
    case OP_SHR:
        r = amount < bits ? (a & mask) >> amount : 0;
        break;
    case OP_SAR:
        /* Out of range replicates the sign, i.e. the same as a shift by
         * bits-1 -- which is how the gvec expansion produces it. */
        r = (uint64_t)(sa >> (amount < bits ? amount : bits - 1));
        break;
    case OP_ROL:
        n = amount & (bits - 1);
        r = (a << n) | ((a & mask) >> ((bits - n) & (bits - 1)));
        break;
    case OP_ROR:
    default:
        n = amount & (bits - 1);
        r = ((a & mask) >> n) | (a << ((bits - n) & (bits - 1)));
        break;
    }
    return r & mask;
}

/*
 * Amounts: every element width's boundary (bits-1, bits, bits+1) plus values
 * whose low bits alias an in-range amount at some width (256 is 0 mod 8/16/32,
 * 0x8000000000000000 is 0 mod every width), plus the all-ones value a signed
 * reading would see as -1.
 */
static const uint64_t amounts[] = {
    0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65,
    127, 128, 255, 256, 1000,
    0x7fffffffffffffffULL, 0x8000000000000000ULL, 0xffffffffffffffffULL,
    (uint64_t)-8, (uint64_t)-64,
};
#define NAMOUNT (sizeof amounts / sizeof amounts[0])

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
    _Alignas(128) uint8_t a[VBYTES];
    _Alignas(128) uint8_t o0[VBYTES], o7[VBYTES];
    unsigned long checks = 0;
    int failures = 0;
    unsigned c, i, j, k;

    for (c = 0; c < NCASES; c++) {
        const struct shift_case *tc = &cases[c];
        unsigned nelem = VBYTES / tc->esz;

        for (i = 0; i < NPAT; i++) {
            for (k = 0; k < VBYTES; k++) {
                a[k] = patterns[i][k % 8];
            }

            for (j = 0; j < NAMOUNT; j++) {
                uint64_t amt = amounts[j];

                memset(o0, 0xAA, sizeof o0);
                memset(o7, 0x55, sizeof o7);
                tc->p0(o0, a, amt);
                tc->p7(o7, a, amt);

                for (k = 0; k < nelem; k++) {
                    uint64_t ea = elem_get(a, k, tc->esz);
                    uint64_t exp = shift_model(ea, amt, tc->esz, tc->kind);
                    uint64_t g0 = elem_get(o0, k, tc->esz);
                    uint64_t g7 = elem_get(o7, k, tc->esz);

                    checks++;
                    if (g0 != exp || g7 != exp) {
                        failures++;
                        printf("FAIL %-7s pat %u amt 0x%" PRIx64 " elem %u : "
                               "gvec %" PRIx64 " helper %" PRIx64
                               " exp %" PRIx64 "\n",
                               tc->name, i, amt, k, g0, g7, exp);
                        /* One report per (pattern, amount) is enough. */
                        break;
                    }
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
