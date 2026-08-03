/*
 * Tachyum vector ops whose deciding parameter is a decode-time constant:
 * vshle/vshre/vrole with an immediate element count, vrev, vxtrb with an
 * immediate element index, the immediate forms of vsel, and the 128-bit vfill.
 *
 * QEMU expands all of these inline instead of calling a helper, and issue #441
 * rewrote those expansions to work a machine word (or a whole gvec block) at a
 * time rather than a byte at a time.  Two things need checking after that:
 *
 *  - the answer itself, against a C model of the ISA rule;
 *  - that the destination may be a source.  The new expansions write the
 *    destination directly where the old ones staged everything through a
 *    scratch, so an in-place op is only correct because of the order the words
 *    are visited in -- exactly the kind of thing a test has to pin down.
 *
 * Where the instruction takes a predicate, the same operands also run under an
 * all-true p7, which QEMU still sends to a helper: that cross-checks the inline
 * expansion against the untouched helper inside one binary, so the comparison
 * needs no pre-change qemu to hand.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vshle Bd, Pp, Ba, imm8      PROTO_BPBU8   (also H/W/L views)
 *   vxtrb Bd, Pp, Ba, imm8      PROTO_BPBU8
 *   vrev  Hd, Pp, Ha            PROTO_HPH     (vrev2; W/L views are vrev4/8)
 *   vsel  Bd, imm8, Ba          PROTO_BU8B    (no predicate operand)
 *   vsel  Bd, imm8, Ba, Bx      PROTO_BU8BB
 *   vfill Xd, Pp, Xa            PROTO_XPX     (128-bit elements)
 * Vector registers are loaded/stored through the byte view with vld/vst.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */

/*
 * p7 is built with pins rather than pmask: the byte view has 128 elements and
 * so needs all 128 predicate bits, but 'pmask pN, 128' wraps to an empty mask
 * (imm8 % PLEN_BITS, issue #377).
 */
#define PINS_P7                                                               \
    "pins p7, %[ones], 0\n\t"                                                 \
    "pins p7, %[ones], 1\n\t"

/*
 * <insn> view0, p0, view1, imm -- unpredicated (the inline expansion), under
 * all-true p7 (the helper), and in place with RD == RA.
 */
#define GEN_IMM_OP(op, view, imm)                                             \
    static void op##_##view##_##imm##_p0(void *out, const void *a)             \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            #op " " #view "0, p0, " #view "1, " #imm "\n\t"                   \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a) : "memory", "v0", "v1");           \
    }                                                                         \
    static void op##_##view##_##imm##_p7(void *out, const void *a)             \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            PINS_P7                                                           \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            #op " " #view "0, p7, " #view "1, " #imm "\n\t"                   \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [ones] "r"(ones)                  \
            : "memory", "v0", "v1", "p7");                                    \
    }                                                                         \
    static void op##_##view##_##imm##_ip(void *out, const void *a)             \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b0, p0, [%[a]]\n\t"                                         \
            #op " " #view "0, p0, " #view "0, " #imm "\n\t"                   \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a) : "memory", "v0");                 \
    }

/*
 * Element counts to try per view.  The byte view is where a shift amount can
 * land at an odd byte offset, so it gets the widest spread, including amounts
 * that only reduce into range modulo the element count (128, 255).
 */
#define IMMS_B(F, op)                                                         \
    F(op, b, 0) F(op, b, 1) F(op, b, 2) F(op, b, 3) F(op, b, 5) F(op, b, 7)   \
    F(op, b, 8) F(op, b, 9) F(op, b, 15) F(op, b, 16) F(op, b, 17)            \
    F(op, b, 63) F(op, b, 64) F(op, b, 127) F(op, b, 128) F(op, b, 255)
#define IMMS_H(F, op)                                                         \
    F(op, h, 0) F(op, h, 1) F(op, h, 3) F(op, h, 7) F(op, h, 8) F(op, h, 31)  \
    F(op, h, 63) F(op, h, 64) F(op, h, 255)
#define IMMS_W(F, op)                                                         \
    F(op, w, 0) F(op, w, 1) F(op, w, 3) F(op, w, 7) F(op, w, 15) F(op, w, 31) \
    F(op, w, 32) F(op, w, 255)
#define IMMS_L(F, op)                                                         \
    F(op, l, 0) F(op, l, 1) F(op, l, 3) F(op, l, 7) F(op, l, 15) F(op, l, 16) \
    F(op, l, 255)

#define IMMS_ALL(F, op) IMMS_B(F, op) IMMS_H(F, op) IMMS_W(F, op) IMMS_L(F, op)

#define IMM_OPS(F)                                                            \
    IMMS_ALL(F, vshle) IMMS_ALL(F, vshre) IMMS_ALL(F, vrole) IMMS_ALL(F, vxtrb)

IMM_OPS(GEN_IMM_OP)

/* vxtrb also has a single-element mode, m0: element 0 only, rest zeroed. */
#define GEN_XTRB_M0(imm, view)                                                \
    static void vxtrb_##view##_##imm##_m0(void *out, const void *a)            \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld   b1, p0, [%[a]]\n\t"                                        \
            "vxtrb " #view "0, m0, " #view "1, " #imm "\n\t"                   \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [a] "r"(a) : "memory", "v0", "v1");           \
    }

GEN_XTRB_M0(0, b)
GEN_XTRB_M0(3, b)
GEN_XTRB_M0(5, h)
GEN_XTRB_M0(7, w)
GEN_XTRB_M0(9, l)

/* vrev takes no immediate. */
#define GEN_REV(view)                                                         \
    static void vrev_##view##_p0(void *out, const void *a)                     \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vrev " #view "0, p0, " #view "1\n\t"                             \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a) : "memory", "v0", "v1");           \
    }                                                                         \
    static void vrev_##view##_p7(void *out, const void *a)                     \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            PINS_P7                                                           \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vrev " #view "0, p7, " #view "1\n\t"                             \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [ones] "r"(ones)                  \
            : "memory", "v0", "v1", "p7");                                    \
    }                                                                         \
    static void vrev_##view##_ip(void *out, const void *a)                     \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b0, p0, [%[a]]\n\t"                                         \
            "vrev " #view "0, p0, " #view "0\n\t"                             \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a) : "memory", "v0");                 \
    }

GEN_REV(h)
GEN_REV(w)
GEN_REV(l)

/* vfill from the first 128-bit element. */
static void vfill_x_p0(void *out, const void *a)
{
    __asm__ __volatile__(
        "vld   b1, p0, [%[a]]\n\t"
        "vfill x0, p0, x1\n\t"
        "vst   [%[out]], p0, b0\n\t"
        : : [out] "r"(out), [a] "r"(a) : "memory", "v0", "v1");
}

static void vfill_x_p7(void *out, const void *a)
{
    unsigned long ones = ~0UL;

    __asm__ __volatile__(
        PINS_P7
        "vld   b1, p0, [%[a]]\n\t"
        "vfill x0, p7, x1\n\t"
        "vst   [%[out]], p0, b0\n\t"
        : : [out] "r"(out), [a] "r"(a), [ones] "r"(ones)
        : "memory", "v0", "v1", "p7");
}

static void vfill_x_ip(void *out, const void *a)
{
    __asm__ __volatile__(
        "vld   b0, p0, [%[a]]\n\t"
        "vfill x0, p0, x0\n\t"
        "vst   [%[out]], p0, b0\n\t"
        : : [out] "r"(out), [a] "r"(a) : "memory", "v0");
}

/*
 * The immediate forms of vsel: no predicate operand, so there is no helper arm
 * to compare against -- just the model, plus both aliasings of the destination.
 */
#define GEN_VSEL(imm)                                                         \
    static void vsel_ib_##imm(void *out, const void *a, const void *x)         \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vsel b0, " #imm ", b1\n\t"                                       \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [x] "r"(x)                        \
            : "memory", "v0", "v1");                                          \
    }                                                                         \
    static void vsel_ib_##imm##_ip(void *out, const void *a, const void *x)    \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b0, p0, [%[a]]\n\t"                                         \
            "vsel b0, " #imm ", b0\n\t"                                       \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [x] "r"(x)                        \
            : "memory", "v0");                                                \
    }                                                                         \
    static void vsel_ibb_##imm(void *out, const void *a, const void *x)        \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[x]]\n\t"                                         \
            "vsel b0, " #imm ", b1, b2\n\t"                                   \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [x] "r"(x)                        \
            : "memory", "v0", "v1", "v2");                                    \
    }                                                                         \
    static void vsel_ibb_##imm##_ipa(void *out, const void *a, const void *x)  \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b0, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[x]]\n\t"                                         \
            "vsel b0, " #imm ", b0, b2\n\t"                                   \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [x] "r"(x)                        \
            : "memory", "v0", "v2");                                          \
    }                                                                         \
    static void vsel_ibb_##imm##_ipx(void *out, const void *a, const void *x)  \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b0, p0, [%[x]]\n\t"                                         \
            "vsel b0, " #imm ", b1, b0\n\t"                                   \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [x] "r"(x)                        \
            : "memory", "v0", "v1");                                          \
    }

#define VSEL_IMMS(F)                                                          \
    F(0) F(1) F(3) F(8) F(9) F(15) F(16) F(17) F(31) F(63) F(64) F(112)        \
    F(127) F(128) F(255)

VSEL_IMMS(GEN_VSEL)

/* ---------------------------------------------------------------- models */

enum op_kind {
    OP_SHLE, OP_SHRE, OP_ROLE, OP_XTRB, OP_XTRB_M0, OP_REV, OP_FILL
};

static void model_imm_op(uint8_t *out, const uint8_t *a, unsigned imm,
                         unsigned esz, enum op_kind kind)
{
    unsigned nelem = VBYTES / esz;
    unsigned idx = imm % nelem;                  /* the ISA's index reduction */
    unsigned shift = idx * esz;                  /* ... in bytes */
    unsigned i;

    switch (kind) {
    case OP_SHLE:
        for (i = 0; i < VBYTES; i++) {
            out[i] = i < shift ? 0 : a[i - shift];
        }
        break;
    case OP_SHRE:
        for (i = 0; i < VBYTES; i++) {
            out[i] = i + shift < VBYTES ? a[i + shift] : 0;
        }
        break;
    case OP_ROLE:
        for (i = 0; i < VBYTES; i++) {
            out[i] = a[(i + VBYTES - shift) % VBYTES];
        }
        break;
    case OP_XTRB:
        for (i = 0; i < VBYTES; i++) {
            out[i] = a[shift + i % esz];
        }
        break;
    case OP_XTRB_M0:
        memset(out, 0, VBYTES);
        memcpy(out, a + shift, esz);
        break;
    case OP_REV:
        for (i = 0; i < VBYTES; i++) {
            out[i] = a[(i & ~(esz - 1)) + esz - 1 - (i & (esz - 1))];
        }
        break;
    case OP_FILL:
    default:
        for (i = 0; i < VBYTES; i++) {
            out[i] = a[i % esz];
        }
        break;
    }
}

static void model_vsel(uint8_t *out, const uint8_t *a, const uint8_t *x,
                       unsigned imm)
{
    unsigned i;

    for (i = 0; i < VBYTES; i++) {
        out[i] = i < imm ? a[i] : (x ? x[i] : 0);
    }
}

/* ----------------------------------------------------------------- cases */

typedef void (*vec_fn)(void *, const void *);
typedef void (*sel_fn)(void *, const void *, const void *);

struct imm_case {
    const char *name;
    unsigned imm;
    unsigned esz;
    enum op_kind kind;
    vec_fn p0;
    vec_fn p7;                  /* NULL when the op has no predicate arm */
    vec_fn ip;
};

#define ESZ_b 1
#define ESZ_h 2
#define ESZ_w 4
#define ESZ_l 8
#define KIND_vshle OP_SHLE
#define KIND_vshre OP_SHRE
#define KIND_vrole OP_ROLE
#define KIND_vxtrb OP_XTRB

#define IMM_ENT(op, view, imm)                                                \
    { #op "." #view, imm, ESZ_##view, KIND_##op,                              \
      op##_##view##_##imm##_p0, op##_##view##_##imm##_p7,                     \
      op##_##view##_##imm##_ip },

#define M0_ENT(imm, view)                                                     \
    { "vxtrb.m0." #view, imm, ESZ_##view, OP_XTRB_M0,                         \
      vxtrb_##view##_##imm##_m0, NULL, NULL },

#define REV_ENT(view)                                                         \
    { "vrev." #view, 0, ESZ_##view, OP_REV,                                   \
      vrev_##view##_p0, vrev_##view##_p7, vrev_##view##_ip },

static const struct imm_case imm_cases[] = {
    IMM_OPS(IMM_ENT)
    M0_ENT(0, b) M0_ENT(3, b) M0_ENT(5, h) M0_ENT(7, w) M0_ENT(9, l)
    REV_ENT(h) REV_ENT(w) REV_ENT(l)
    { "vfill.x", 0, 16, OP_FILL, vfill_x_p0, vfill_x_p7, vfill_x_ip },
};
#define NIMM (sizeof imm_cases / sizeof imm_cases[0])

struct sel_case {
    unsigned imm;
    sel_fn ib;
    sel_fn ib_ip;
    sel_fn ibb;
    sel_fn ibb_ipa;
    sel_fn ibb_ipx;
};

#define SEL_ENT(imm)                                                          \
    { imm, vsel_ib_##imm, vsel_ib_##imm##_ip, vsel_ibb_##imm,                 \
      vsel_ibb_##imm##_ipa, vsel_ibb_##imm##_ipx },

static const struct sel_case sel_cases[] = {
    VSEL_IMMS(SEL_ENT)
};
#define NSEL (sizeof sel_cases / sizeof sel_cases[0])

static const uint8_t patterns[][8] = {
    { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef },
    { 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00 },
    { 0x80, 0x01, 0x7f, 0xfe, 0x00, 0xff, 0x55, 0xaa },
};
#define NPAT (sizeof patterns / sizeof patterns[0])

static int report(const char *what, const char *name, unsigned imm,
                  unsigned pat, const uint8_t *got, const uint8_t *exp)
{
    unsigned i;

    for (i = 0; i < VBYTES; i++) {
        if (got[i] != exp[i]) {
            printf("FAIL %-12s %-10s imm %-3u pat %u : byte %u "
                   "got %02x exp %02x\n",
                   what, name, imm, pat, i, got[i], exp[i]);
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    _Alignas(128) uint8_t a[VBYTES], x[VBYTES];
    _Alignas(128) uint8_t got[VBYTES], exp[VBYTES];
    unsigned long checks = 0;
    int failures = 0;
    unsigned c, p, k;

    for (p = 0; p < NPAT; p++) {
        for (k = 0; k < VBYTES; k++) {
            a[k] = patterns[p][k % 8] ^ (uint8_t)k;
            x[k] = patterns[p][(k + 3) % 8] + (uint8_t)(k * 7);
        }

        for (c = 0; c < NIMM; c++) {
            const struct imm_case *tc = &imm_cases[c];

            model_imm_op(exp, a, tc->imm, tc->esz, tc->kind);

            memset(got, 0xAA, sizeof got);
            tc->p0(got, a);
            checks++;
            failures += report("inline", tc->name, tc->imm, p, got, exp);

            if (tc->p7) {
                memset(got, 0x55, sizeof got);
                tc->p7(got, a);
                checks++;
                failures += report("helper/p7", tc->name, tc->imm, p, got, exp);
            }
            if (tc->ip) {
                memset(got, 0x33, sizeof got);
                tc->ip(got, a);
                checks++;
                failures += report("in-place", tc->name, tc->imm, p, got, exp);
            }
        }

        for (c = 0; c < NSEL; c++) {
            const struct sel_case *tc = &sel_cases[c];

            model_vsel(exp, a, NULL, tc->imm);
            memset(got, 0xAA, sizeof got);
            tc->ib(got, a, x);
            checks++;
            failures += report("vsel.ib", "vsel", tc->imm, p, got, exp);

            memset(got, 0xAA, sizeof got);
            tc->ib_ip(got, a, x);
            checks++;
            failures += report("vsel.ib/ip", "vsel", tc->imm, p, got, exp);

            model_vsel(exp, a, x, tc->imm);
            memset(got, 0xAA, sizeof got);
            tc->ibb(got, a, x);
            checks++;
            failures += report("vsel.ibb", "vsel", tc->imm, p, got, exp);

            memset(got, 0xAA, sizeof got);
            tc->ibb_ipa(got, a, x);
            checks++;
            failures += report("vsel.ibb/ipa", "vsel", tc->imm, p, got, exp);

            memset(got, 0xAA, sizeof got);
            tc->ibb_ipx(got, a, x);
            checks++;
            failures += report("vsel.ibb/ipx", "vsel", tc->imm, p, got, exp);
        }
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
