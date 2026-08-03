/*
 * Tachyum mask-immediate vector logic test: vandm / vannm / vorm / vornm /
 * vxorm / vxnrm / vaddltm.
 *
 * Each takes a 6-bit literal imm and operates against _E_MASK(imm), the low
 * imm bits set: vandm ands with it, vannm with its complement, and so on;
 * vaddltm adds it to negative elements only (the rounding-bias step of a
 * signed shift-right divide).  That operand is a translate-time constant, so
 * QEMU now expands the unpredicated case as tcg_gen_gvec_andi/ori/xori -- and
 * vaddltm as gvec cmpi + addi + bitsel -- instead of calling a helper (issue
 * #416).  The predicated case still goes through the helper.
 *
 * That split is what this test exploits: the same operands run through p0 and
 * through an all-true p7, exercising the new gvec path and the untouched
 * helper against each other **inside one binary**, so the comparison does not
 * need a pre-change qemu to hand.  Both are also checked against a C model,
 * which is what catches the two of them agreeing on a wrong answer.
 *
 * The immediate is where this can go wrong, since the mask is built at 64-bit
 * width and then truncated into the element: imm == 0 must give an empty mask
 * (not a full one), imm >= the element width must give a full one, and the
 * complemented forms must complement before that truncation.  The immediate
 * list therefore brackets every element width -- one below, at, and one above
 * -- rather than sampling uniformly.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vandm Bd, Pp, Ba, u6   PROTO_BPBU6  (also H/W/L views for 2/4/8-byte lanes)
 * Vector registers are loaded/stored via the byte view (b<n>) with vld/vst.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */

/*
 * out = <insn> a, #imm -- once unpredicated (gvec) and once under an all-true
 * p7 (helper).
 *
 * p7 is built with pins rather than pmask: the byte view has 128 elements and
 * so needs all 128 predicate bits, but 'pmask pN, 128' wraps to an empty mask
 * (imm8 % PLEN_BITS, issue #377) and 'pmask pN, 127' would leave element 127
 * inactive -- a mismatch against the unpredicated result that is the test's
 * fault, not the target's.
 */
#define GEN_MASK_OP(insn, view, imm)                                          \
    static void insn##_##view##_##imm##_p0(void *out, const void *a)          \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            #insn " " #view "0, p0, " #view "1, " #imm "\n\t"                 \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a)                                    \
            : "memory", "v0", "v1");                                          \
    }                                                                         \
    static void insn##_##view##_##imm##_p7(void *out, const void *a)          \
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
 * Immediates: 0 and 63 (the ends of the 6-bit field) plus every element
 * width's boundary -- 7/8/9, 15/16/17, 31/32/33, 63/64 is out of range -- and
 * a couple of mid values.  A full 0..63 sweep would be 64 x 28 functions for
 * no extra failure mode: the mask is a pure function of the immediate.
 */
#define IMMS(M, insn, view)                                                   \
    M(insn, view,  0) M(insn, view,  1) M(insn, view,  2) M(insn, view,  4)   \
    M(insn, view,  7) M(insn, view,  8) M(insn, view,  9) M(insn, view, 15)   \
    M(insn, view, 16) M(insn, view, 17) M(insn, view, 24) M(insn, view, 31)   \
    M(insn, view, 32) M(insn, view, 33) M(insn, view, 48) M(insn, view, 63)

#define IMM_ENT(insn, view, imm) \
    { imm, insn##_##view##_##imm##_p0, insn##_##view##_##imm##_p7 },

#define VIEWS(M, insn) M(insn, b) M(insn, h) M(insn, w) M(insn, l)
#define OPS(M)                                                                \
    M(vandm) M(vannm) M(vorm) M(vornm) M(vxorm) M(vxnrm) M(vaddltm)

#define GEN_VIEW(insn, view) IMMS(GEN_MASK_OP, insn, view)
#define GEN_OP(insn)         VIEWS(GEN_VIEW, insn)
OPS(GEN_OP)

typedef void (*mask_fn)(void *, const void *);

struct imm_case {
    unsigned imm;
    mask_fn p0;
    mask_fn p7;
};

#define TAB_VIEW(insn, view) \
    static const struct imm_case insn##_##view##_tab[] = { IMMS(IMM_ENT, insn, view) };
#define TAB_OP(insn) VIEWS(TAB_VIEW, insn)
OPS(TAB_OP)

#define NIMM (sizeof vandm_b_tab / sizeof vandm_b_tab[0])

enum op_kind { K_AND, K_ANN, K_OR, K_ORN, K_XOR, K_XNR, K_ADDLT };

struct mask_case {
    const char *name;
    const struct imm_case *tab;
    unsigned esz;
    enum op_kind kind;
};

#define CASE_VIEW(insn, view, esz, kind) \
    { #insn "." #view, insn##_##view##_tab, esz, kind },
#define CASE_OP(insn, kind)              \
    CASE_VIEW(insn, b, 1, kind)          \
    CASE_VIEW(insn, h, 2, kind)          \
    CASE_VIEW(insn, w, 4, kind)          \
    CASE_VIEW(insn, l, 8, kind)

static const struct mask_case cases[] = {
    CASE_OP(vandm,   K_AND)
    CASE_OP(vannm,   K_ANN)
    CASE_OP(vorm,    K_OR)
    CASE_OP(vornm,   K_ORN)
    CASE_OP(vxorm,   K_XOR)
    CASE_OP(vxnrm,   K_XNR)
    CASE_OP(vaddltm, K_ADDLT)
};
#define NCASES (sizeof cases / sizeof cases[0])

static uint64_t elem_get(const uint8_t *p, unsigned idx, unsigned esz)
{
    uint64_t v = 0;

    memcpy(&v, p + idx * esz, esz);
    return v;
}

static uint64_t mask_model(uint64_t a, unsigned imm, unsigned esz,
                           enum op_kind kind)
{
    unsigned bits = esz * 8;
    uint64_t emask = bits == 64 ? ~0ULL : (1ULL << bits) - 1;
    uint64_t m = imm >= 64 ? ~0ULL : (1ULL << imm) - 1;
    int64_t sa = (int64_t)(a << (64 - bits)) >> (64 - bits);
    uint64_t r;

    switch (kind) {
    case K_AND:   r = a & m;  break;
    case K_ANN:   r = a & ~m; break;
    case K_OR:    r = a | m;  break;
    case K_ORN:   r = a | ~m; break;
    case K_XOR:   r = a ^ m;  break;
    case K_XNR:   r = a ^ ~m; break;
    case K_ADDLT:
    default:      r = sa < 0 ? (uint64_t)sa + m : (uint64_t)sa; break;
    }
    return r & emask;
}

static const uint8_t patterns[][8] = {
    { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef },
    { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff },  /* -1 signed */
    { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 },  /* sign bit only */
    { 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
    { 0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10 },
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
        const struct mask_case *tc = &cases[c];
        unsigned nelem = VBYTES / tc->esz;

        for (i = 0; i < NPAT; i++) {
            for (k = 0; k < VBYTES; k++) {
                a[k] = patterns[i][k % 8];
            }

            for (j = 0; j < NIMM; j++) {
                const struct imm_case *ic = &tc->tab[j];

                memset(o0, 0xAA, sizeof o0);
                memset(o7, 0x55, sizeof o7);
                ic->p0(o0, a);
                ic->p7(o7, a);

                for (k = 0; k < nelem; k++) {
                    uint64_t ea = elem_get(a, k, tc->esz);
                    uint64_t exp = mask_model(ea, ic->imm, tc->esz, tc->kind);
                    uint64_t g0 = elem_get(o0, k, tc->esz);
                    uint64_t g7 = elem_get(o7, k, tc->esz);

                    checks++;
                    if (g0 != exp || g7 != exp) {
                        failures++;
                        printf("FAIL %-9s pat %u imm %u elem %u : gvec %" PRIx64
                               " helper %" PRIx64 " exp %" PRIx64 "\n",
                               tc->name, i, ic->imm, k, g0, g7, exp);
                        /* One report per (pattern, immediate) is enough. */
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
