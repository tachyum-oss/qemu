/*
 * Tachyum vector-fill and index-ramp test: vfill (from an IRF, from an
 * immediate, and broadcasting a 128-bit element), vfillhi, and vsqc.
 *
 * These write the whole destination from a value that is either a
 * translate-time constant or a single register, so QEMU now expands the
 * unpredicated case as a gvec dup -- or, for vsqc, as a run of constant
 * 64-bit stores, since element i is just i << imm and both the element size
 * and the vector width are known while translating -- instead of calling a
 * helper (issue #416).  The predicated case still goes through the helper.
 *
 * That split is what this test exploits: the same operands run through p0 and
 * through an all-true p7, exercising the new inline path and the untouched
 * helper against each other **inside one binary**, so the comparison does not
 * need a pre-change qemu to hand.  Both are also checked against a C model.
 *
 * The immediate forms sign-extend a 12-bit field into the element, so the
 * immediate list includes both signs and the field's ends; that is what
 * catches a fill that zero-extends, or one that sign-extends at the wrong
 * width.  vfillhi shifts its immediate left by 29 before filling, so it also
 * covers a value whose low bits are all clear.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vfill Bd, Pp, Rb      PROTO_BPR    (H/W/L views for 2/4/8-byte lanes)
 *   vfill Bd, Pp, imm     PROTO_BPI
 *   vfill Xd, Pp, Xa      PROTO_XPX    128-bit lanes, broadcast of element 0
 *   vfill Xd, Pp, imm     PROTO_XPI
 *   vfillhi Ld, Pp, imm   PROTO_LPI
 *   vsqc Bd, Pp, u5       PROTO_BPU5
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
#define PINS_P7                                                               \
    "pins  p7, %[ones], 0\n\t"                                                \
    "pins  p7, %[ones], 1\n\t"

/* vfill <view>d, p, r -- broadcast a GPR. */
#define GEN_FILLR(view)                                                       \
    static void fillr_##view##_p0(void *out, uint64_t v)                      \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vfill " #view "0, p0, %[v]\n\t"                                  \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [v] "r"(v) : "memory", "v0");                 \
    }                                                                         \
    static void fillr_##view##_p7(void *out, uint64_t v)                      \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            PINS_P7                                                           \
            "vfill " #view "0, p7, %[v]\n\t"                                  \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [v] "r"(v), [ones] "r"(ones)                  \
            : "memory", "v0", "p7");                                          \
    }

GEN_FILLR(b)
GEN_FILLR(h)
GEN_FILLR(w)
GEN_FILLR(l)

/* vfill <view>d, p, #imm -- broadcast a sign-extended literal. */
#define GEN_FILLI(view, imm, tag)                                             \
    static void filli_##view##_##tag##_p0(void *out)                          \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vfill " #view "0, p0, " #imm "\n\t"                              \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out) : "memory", "v0");                             \
    }                                                                         \
    static void filli_##view##_##tag##_p7(void *out)                          \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            PINS_P7                                                           \
            "vfill " #view "0, p7, " #imm "\n\t"                              \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [ones] "r"(ones) : "memory", "v0", "p7");     \
    }

/* One tag per immediate, since '-' cannot appear in an identifier. */
#define IMMS(M, view)                                                         \
    M(view,     0, p0v)   M(view,     1, p1)    M(view,    -1, m1)            \
    M(view,   127, p127)  M(view,  -128, m128)  M(view,   255, p255)          \
    M(view,  -256, m256)  M(view,  2047, p2047) M(view, -2048, m2048)
#define IMM_ENT(view, imm, tag) \
    { imm, filli_##view##_##tag##_p0, filli_##view##_##tag##_p7 },

IMMS(GEN_FILLI, b)
IMMS(GEN_FILLI, h)
IMMS(GEN_FILLI, w)
IMMS(GEN_FILLI, l)
IMMS(GEN_FILLI, x)

/* vfillhi Ld, p, #imm -- the literal shifted left by 29. */
#define GEN_FILLHI(imm, tag)                                                  \
    static void fillhi_##tag##_p0(void *out)                                  \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vfillhi l0, p0, " #imm "\n\t"                                    \
            "vst     [%[out]], p0, b0\n\t"                                    \
            : : [out] "r"(out) : "memory", "v0");                             \
    }                                                                         \
    static void fillhi_##tag##_p7(void *out)                                  \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            PINS_P7                                                           \
            "vfillhi l0, p7, " #imm "\n\t"                                    \
            "vst     [%[out]], p0, b0\n\t"                                    \
            : : [out] "r"(out), [ones] "r"(ones) : "memory", "v0", "p7");     \
    }

#define HI_IMMS(M) \
    M(0, p0v) M(1, p1) M(-1, m1) M(255, p255) M(-256, m256) M(2047, p2047)
#define HI_IMM_ENT(imm, tag) { imm, fillhi_##tag##_p0, fillhi_##tag##_p7 },

HI_IMMS(GEN_FILLHI)

/* vfill Xd, p, Xa -- broadcast the first 128-bit element. */
static void fill_x_p0(void *out, const void *a)
{
    __asm__ __volatile__(
        "vld   b1, p0, [%[a]]\n\t"
        "vfill x0, p0, x1\n\t"
        "vst   [%[out]], p0, b0\n\t"
        : : [out] "r"(out), [a] "r"(a) : "memory", "v0", "v1");
}

static void fill_x_p7(void *out, const void *a)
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

/* vsqc <view>d, p, #shift -- element i holds i << shift. */
#define GEN_SQC(view, sh)                                                     \
    static void sqc_##view##_##sh##_p0(void *out)                             \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vsqc " #view "0, p0, " #sh "\n\t"                                \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out) : "memory", "v0");                             \
    }                                                                         \
    static void sqc_##view##_##sh##_p7(void *out)                             \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            PINS_P7                                                           \
            "vsqc " #view "0, p7, " #sh "\n\t"                                \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [ones] "r"(ones) : "memory", "v0", "p7");     \
    }

#define SHIFTS(M, view) \
    M(view, 0) M(view, 1) M(view, 3) M(view, 7) M(view, 8) M(view, 15) \
    M(view, 16) M(view, 31)
#define SQC_ENT(view, sh) { sh, sqc_##view##_##sh##_p0, sqc_##view##_##sh##_p7 },

SHIFTS(GEN_SQC, b)
SHIFTS(GEN_SQC, h)
SHIFTS(GEN_SQC, w)
SHIFTS(GEN_SQC, l)

typedef void (*imm_fn)(void *);
typedef void (*reg_fn)(void *, uint64_t);

struct imm_case {
    int64_t imm;
    imm_fn p0;
    imm_fn p7;
};

static const struct imm_case filli_b_tab[] = { IMMS(IMM_ENT, b) };
static const struct imm_case filli_h_tab[] = { IMMS(IMM_ENT, h) };
static const struct imm_case filli_w_tab[] = { IMMS(IMM_ENT, w) };
static const struct imm_case filli_l_tab[] = { IMMS(IMM_ENT, l) };
static const struct imm_case filli_x_tab[] = { IMMS(IMM_ENT, x) };
static const struct imm_case fillhi_tab[]  = { HI_IMMS(HI_IMM_ENT) };
static const struct imm_case sqc_b_tab[] = { SHIFTS(SQC_ENT, b) };
static const struct imm_case sqc_h_tab[] = { SHIFTS(SQC_ENT, h) };
static const struct imm_case sqc_w_tab[] = { SHIFTS(SQC_ENT, w) };
static const struct imm_case sqc_l_tab[] = { SHIFTS(SQC_ENT, l) };

#define NIMM   (sizeof filli_b_tab / sizeof filli_b_tab[0])
#define NHIIMM (sizeof fillhi_tab / sizeof fillhi_tab[0])
#define NSQC   (sizeof sqc_b_tab / sizeof sqc_b_tab[0])

static int failures;
static unsigned long checks;

/*
 * Compare a produced vector against a per-element expectation.  esz is in
 * bytes; 16 means the 128-bit view, whose expectation is supplied as a
 * (low, high) 64-bit pair.
 */
static void check_vec(const char *what, int64_t arg, const uint8_t *got,
                      uint64_t lo, uint64_t hi, unsigned esz)
{
    unsigned nelem = VBYTES / (esz > 8 ? 8 : esz);
    unsigned step = esz > 8 ? 8 : esz;
    unsigned k;

    for (k = 0; k < nelem; k++) {
        uint64_t exp = esz > 8 ? (k & 1 ? hi : lo) : lo;
        uint64_t g = 0;

        memcpy(&g, got + k * step, step);
        checks++;
        if (g != exp) {
            failures++;
            printf("FAIL %-12s arg %" PRId64 " elem %u : %" PRIx64
                   " (exp %" PRIx64 ")\n", what, arg, k, g, exp);
            return;                     /* one report per vector */
        }
    }
}

/* Same, but the expectation varies per element (vsqc, vfill.x of data). */
static void check_vec_fn(const char *what, int64_t arg, const uint8_t *got,
                         const uint8_t *exp, unsigned esz)
{
    unsigned k;

    for (k = 0; k < VBYTES / esz; k++) {
        uint64_t g = 0, e = 0;

        memcpy(&g, got + k * esz, esz);
        memcpy(&e, exp + k * esz, esz);
        checks++;
        if (g != e) {
            failures++;
            printf("FAIL %-12s arg %" PRId64 " elem %u : %" PRIx64
                   " (exp %" PRIx64 ")\n", what, arg, k, g, e);
            return;
        }
    }
}

static uint64_t truncate_to(uint64_t v, unsigned esz)
{
    return esz >= 8 ? v : v & ((1ULL << (esz * 8)) - 1);
}

int main(void)
{
    static const struct {
        const char *name;
        const struct imm_case *tab;
        unsigned esz;               /* 16 == the 128-bit X view */
    } filli[] = {
        { "vfill.b", filli_b_tab, 1 },
        { "vfill.h", filli_h_tab, 2 },
        { "vfill.w", filli_w_tab, 4 },
        { "vfill.l", filli_l_tab, 8 },
        { "vfill.x", filli_x_tab, 16 },
    };
    static const struct {
        const char *name;
        const struct imm_case *tab;
        unsigned esz;
    } sqc[] = {
        { "vsqc.b", sqc_b_tab, 1 },
        { "vsqc.h", sqc_h_tab, 2 },
        { "vsqc.w", sqc_w_tab, 4 },
        { "vsqc.l", sqc_l_tab, 8 },
    };
    static const struct {
        const char *name;
        reg_fn p0;
        reg_fn p7;
        unsigned esz;
    } fillr[] = {
        { "vfillr.b", fillr_b_p0, fillr_b_p7, 1 },
        { "vfillr.h", fillr_h_p0, fillr_h_p7, 2 },
        { "vfillr.w", fillr_w_p0, fillr_w_p7, 4 },
        { "vfillr.l", fillr_l_p0, fillr_l_p7, 8 },
    };
    static const uint64_t gprs[] = {
        0, 1, ~0ULL, 0x8000000000000000ULL, 0x0123456789abcdefULL, 0xfeULL,
    };

    _Alignas(128) uint8_t o0[VBYTES], o7[VBYTES], exp[VBYTES], src[VBYTES];
    unsigned c, j, k;

    /* vfill from an immediate. */
    for (c = 0; c < sizeof filli / sizeof filli[0]; c++) {
        for (j = 0; j < NIMM; j++) {
            int64_t v = filli[c].tab[j].imm;
            uint64_t lo, hi;

            if (filli[c].esz > 8) {
                lo = (uint64_t)v;
                hi = (uint64_t)(v >> 63);
            } else {
                lo = truncate_to((uint64_t)v, filli[c].esz);
                hi = 0;
            }
            memset(o0, 0xAA, sizeof o0);
            memset(o7, 0x55, sizeof o7);
            filli[c].tab[j].p0(o0);
            filli[c].tab[j].p7(o7);
            check_vec(filli[c].name, v, o0, lo, hi, filli[c].esz);
            check_vec(filli[c].name, v, o7, lo, hi, filli[c].esz);
        }
    }

    /* vfillhi: the immediate shifted left by 29, 64-bit lanes. */
    for (j = 0; j < NHIIMM; j++) {
        uint64_t v = (uint64_t)fillhi_tab[j].imm << 29;

        memset(o0, 0xAA, sizeof o0);
        memset(o7, 0x55, sizeof o7);
        fillhi_tab[j].p0(o0);
        fillhi_tab[j].p7(o7);
        check_vec("vfillhi.l", fillhi_tab[j].imm, o0, v, 0, 8);
        check_vec("vfillhi.l", fillhi_tab[j].imm, o7, v, 0, 8);
    }

    /* vfill from a GPR. */
    for (c = 0; c < sizeof fillr / sizeof fillr[0]; c++) {
        for (j = 0; j < sizeof gprs / sizeof gprs[0]; j++) {
            uint64_t v = truncate_to(gprs[j], fillr[c].esz);

            memset(o0, 0xAA, sizeof o0);
            memset(o7, 0x55, sizeof o7);
            fillr[c].p0(o0, gprs[j]);
            fillr[c].p7(o7, gprs[j]);
            check_vec(fillr[c].name, (int64_t)gprs[j], o0, v, 0, fillr[c].esz);
            check_vec(fillr[c].name, (int64_t)gprs[j], o7, v, 0, fillr[c].esz);
        }
    }

    /* vfill.x from a register: broadcast of the first 16 bytes. */
    for (j = 0; j < 4; j++) {
        for (k = 0; k < VBYTES; k++) {
            src[k] = (uint8_t)(k * 7 + j * 31 + 1);
        }
        for (k = 0; k < VBYTES; k++) {
            exp[k] = src[k % 16];
        }
        memset(o0, 0xAA, sizeof o0);
        memset(o7, 0x55, sizeof o7);
        fill_x_p0(o0, src);
        fill_x_p7(o7, src);
        check_vec_fn("vfill.x/reg", j, o0, exp, 1);
        check_vec_fn("vfill.x/reg", j, o7, exp, 1);
    }

    /* vsqc: element i holds i << shift. */
    for (c = 0; c < sizeof sqc / sizeof sqc[0]; c++) {
        unsigned esz = sqc[c].esz;

        for (j = 0; j < NSQC; j++) {
            unsigned sh = (unsigned)sqc[c].tab[j].imm;

            for (k = 0; k < VBYTES / esz; k++) {
                uint64_t v = truncate_to((uint64_t)((int64_t)k << sh), esz);

                memcpy(exp + k * esz, &v, esz);
            }
            memset(o0, 0xAA, sizeof o0);
            memset(o7, 0x55, sizeof o7);
            sqc[c].tab[j].p0(o0);
            sqc[c].tab[j].p7(o7);
            check_vec_fn(sqc[c].name, sh, o0, exp, esz);
            check_vec_fn(sqc[c].name, sh, o7, exp, esz);
        }
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
