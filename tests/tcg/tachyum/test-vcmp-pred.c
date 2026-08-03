/*
 * Tachyum predicate-producing vector compares: all four predication modes.
 *
 * These are the `v<cc> pD, <pred>, <sz>a, <sz>b` compares whose destination is a
 * predicate register.  Issue #426 rewrites their inner loop, so this pins what
 * they compute first.  The four modes are genuinely different rules, not one
 * rule with a mask:
 *
 *   p0      every lane compares
 *   pN      unselected lanes -> 0
 *   mN      unselected lanes keep the *destination* predicate's own bits
 *   m0      element 0 only; every other lane -> 0
 *
 * The mN case is the one worth having a test for.  "Keep the destination's own
 * bits" means, for each unselected element, the bits the destination already
 * held *at that element's position* -- so a merging compare with a mask that
 * skips element 3 must leave element 3's bits exactly as they were.  Getting
 * that wrong is invisible at element 0, where every plausible reading agrees,
 * which is why the masks below all leave gaps well past it.
 *
 * A predicate is byte-granular: an element of N bytes owns N consecutive
 * predicate bits, all set when the compare is true.  So the expected value is
 * built here bit by bit rather than lane by lane.
 *
 * Operand syntax (from the binutils PROTO_ tables):
 *   vlt  pD, <pred>, Ba, Bb    PROTO_PPBB (and PPHH / PPWW / PPLL)
 *   vltz pD, <pred>, Ba        PROTO_PPB  -- the compare-to-zero forms
 *   pins pD, Ra, imm3          PROTO_PRU3 -- write 64-bit word imm of pD
 *   pxtr Rd, pA, imm5          PROTO_RPU5 -- read it back
 * pins/pxtr are unrelated to anything under test, so a bug in the compares
 * cannot hide behind them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Predicate registers are PLEN_BITS wide; on this build that is two words. */
#define PWORDS 2
#define PBITS  (PWORDS * 64)

/* The vector is PBITS bytes: one predicate bit per byte. */
#define VBYTES PBITS

typedef struct {
    uint64_t w[PWORDS];
} pred_t;

static unsigned long checks;
static int failures;

static void check(const char *what, unsigned mask_id, pred_t got, pred_t exp)
{
    checks++;
    if (got.w[0] != exp.w[0] || got.w[1] != exp.w[1]) {
        failures++;
        printf("FAIL %-16s mask#%u got %016" PRIx64 ":%016" PRIx64
               " exp %016" PRIx64 ":%016" PRIx64 "\n",
               what, mask_id, got.w[1], got.w[0], exp.w[1], exp.w[0]);
    }
}

/*
 * One asm wrapper per (instruction, element view, predication mode).  The
 * predicate designator is an assembly-time token, so it cannot be a variable;
 * the mask register p1 and the destination p2 are loaded through pins and read
 * back through pxtr around the instruction under test.
 */
#define GEN_CMP2(name, insn, view, pred)                                      \
    static pred_t name(const void *a, const void *b, pred_t m, pred_t d)      \
    {                                                                         \
        pred_t r;                                                             \
        __asm__ __volatile__(                                                 \
            "pins p1, %[mlo], 0\n\t"                                          \
            "pins p1, %[mhi], 1\n\t"                                          \
            "pins p2, %[dlo], 0\n\t"                                          \
            "pins p2, %[dhi], 1\n\t"                                          \
            "vld  b4, p0, [%[a]]\n\t"                                         \
            "vld  b6, p0, [%[b]]\n\t"                                         \
            #insn " p2, " pred ", " view "4, " view "6\n\t"                    \
            "pxtr %[rlo], p2, 0\n\t"                                          \
            "pxtr %[rhi], p2, 1\n\t"                                          \
            : [rlo] "=&r"(r.w[0]), [rhi] "=&r"(r.w[1])                        \
            : [a] "r"(a), [b] "r"(b),                                         \
              [mlo] "r"(m.w[0]), [mhi] "r"(m.w[1]),                           \
              [dlo] "r"(d.w[0]), [dhi] "r"(d.w[1])                            \
            : "p1", "p2", "v4", "v6");                                        \
        return r;                                                             \
    }

#define GEN_CMP1(name, insn, view, pred)                                      \
    static pred_t name(const void *a, pred_t m, pred_t d)                     \
    {                                                                         \
        pred_t r;                                                             \
        __asm__ __volatile__(                                                 \
            "pins p1, %[mlo], 0\n\t"                                          \
            "pins p1, %[mhi], 1\n\t"                                          \
            "pins p2, %[dlo], 0\n\t"                                          \
            "pins p2, %[dhi], 1\n\t"                                          \
            "vld  b4, p0, [%[a]]\n\t"                                         \
            #insn " p2, " pred ", " view "4\n\t"                              \
            "pxtr %[rlo], p2, 0\n\t"                                          \
            "pxtr %[rhi], p2, 1\n\t"                                          \
            : [rlo] "=&r"(r.w[0]), [rhi] "=&r"(r.w[1])                        \
            : [a] "r"(a),                                                     \
              [mlo] "r"(m.w[0]), [mhi] "r"(m.w[1]),                           \
              [dlo] "r"(d.w[0]), [dhi] "r"(d.w[1])                            \
            : "p1", "p2", "v4");                                              \
        return r;                                                             \
    }

/* vlt: signed less-than, two operands.  One wrapper per view per mode. */
#define GEN_VLT_MODES(view, tag)                                              \
    GEN_CMP2(vlt_##tag##_p0, vlt, view, "p0")                                 \
    GEN_CMP2(vlt_##tag##_pn, vlt, view, "p1")                                 \
    GEN_CMP2(vlt_##tag##_mn, vlt, view, "m1")                                 \
    GEN_CMP2(vlt_##tag##_m0, vlt, view, "m0")

GEN_VLT_MODES("b", b)
GEN_VLT_MODES("h", h)
GEN_VLT_MODES("w", w)
GEN_VLT_MODES("l", l)

/*
 * The FP compares are a separate helper family with the same three predication
 * arms, and shared the merging-position bug.  They read the f/d views of the
 * same vector registers, so the wrapper is unchanged -- only the operands have
 * to be real floats rather than the byte ramp the integer cases use.
 */
GEN_VLT_MODES("f", f)
GEN_VLT_MODES("d", d)

/* veq, to cover a second condition through the same paths. */
#define GEN_VEQ_MODES(view, tag)                                              \
    GEN_CMP2(veq_##tag##_p0, veq, view, "p0")                                 \
    GEN_CMP2(veq_##tag##_pn, veq, view, "p1")                                 \
    GEN_CMP2(veq_##tag##_mn, veq, view, "m1")                                 \
    GEN_CMP2(veq_##tag##_m0, veq, view, "m0")

GEN_VEQ_MODES("b", b)
GEN_VEQ_MODES("h", h)
GEN_VEQ_MODES("w", w)
GEN_VEQ_MODES("l", l)

/* vltz: compare against zero, one operand -- the other helper family. */
#define GEN_VLTZ_MODES(view, tag)                                             \
    GEN_CMP1(vltz_##tag##_p0, vltz, view, "p0")                               \
    GEN_CMP1(vltz_##tag##_pn, vltz, view, "p1")                               \
    GEN_CMP1(vltz_##tag##_mn, vltz, view, "m1")                               \
    GEN_CMP1(vltz_##tag##_m0, vltz, view, "m0")

GEN_VLTZ_MODES("b", b)
GEN_VLTZ_MODES("h", h)
GEN_VLTZ_MODES("w", w)
GEN_VLTZ_MODES("l", l)

/* ------------------------------------------------------------------ model */

enum mode { M_P0, M_PN, M_MN, M_M0 };

static int pred_bit(pred_t p, unsigned bit)
{
    return (p.w[bit / 64] >> (bit % 64)) & 1;
}

static void pred_set(pred_t *p, unsigned bit)
{
    p->w[bit / 64] |= (uint64_t)1 << (bit % 64);
}

/*
 * cmp(i) is the compare result for element i; step is the element size in
 * bytes, which is also the number of predicate bits the element owns.  An
 * element is selected iff the bit at its *first* byte is set in the mask.
 */
static pred_t cmp_model(int (*cmp)(unsigned), const void *unused,
                        unsigned step, enum mode mode, pred_t m, pred_t d)
{
    unsigned nelem = VBYTES / step;
    pred_t r;
    unsigned i, k;

    (void)unused;
    memset(&r, 0, sizeof r);

    for (i = 0; i < nelem; i++) {
        unsigned base = i * step;
        int selected;

        switch (mode) {
        case M_P0: selected = 1;                       break;
        case M_M0: selected = (i == 0);                break;
        default:   selected = pred_bit(m, base);       break;
        }

        if (selected) {
            if (cmp(i)) {
                for (k = 0; k < step; k++) {
                    pred_set(&r, base + k);
                }
            }
        } else if (mode == M_MN) {
            /*
             * Merge: this element keeps the destination's bits *at this
             * element's position*.  Not the destination's low bits -- that
             * distinction is the whole point of the mN cases below.
             */
            for (k = 0; k < step; k++) {
                if (pred_bit(d, base + k)) {
                    pred_set(&r, base + k);
                }
            }
        }
    }
    return r;
}

/* ------------------------------------------------------------------- data */

static uint8_t va[VBYTES] __attribute__((aligned(64)));
static uint8_t vb[VBYTES] __attribute__((aligned(64)));
/*
 * The f and d views need their own operands: one byte pattern cannot be
 * ordinary finite values under both widths at once, and a NaN would make every
 * ordered compare false, hiding a positional bug behind a field of zeros.
 */
static uint8_t fa[VBYTES] __attribute__((aligned(64)));
static uint8_t fb[VBYTES] __attribute__((aligned(64)));
static uint8_t da[VBYTES] __attribute__((aligned(64)));
static uint8_t db[VBYTES] __attribute__((aligned(64)));

/* Comparison closures over the two vectors, one per element view. */
#define GEN_CMP_FNS(bits, ctype, stype)                                       \
    static int lt_##bits(unsigned i)                                          \
    {                                                                         \
        const stype *a = (const stype *)va, *b = (const stype *)vb;           \
        return a[i] < b[i];                                                   \
    }                                                                         \
    static int eq_##bits(unsigned i)                                          \
    {                                                                         \
        const ctype *a = (const ctype *)va, *b = (const ctype *)vb;           \
        return a[i] == b[i];                                                  \
    }                                                                         \
    static int ltz_##bits(unsigned i)                                         \
    {                                                                         \
        const stype *a = (const stype *)va;                                   \
        return a[i] < 0;                                                      \
    }

static int lt_f32(unsigned i)
{
    const float *a = (const float *)fa, *b = (const float *)fb;
    return a[i] < b[i];
}

static int lt_f64(unsigned i)
{
    const double *a = (const double *)da, *b = (const double *)db;
    return a[i] < b[i];
}

GEN_CMP_FNS(8,  uint8_t,  int8_t)
GEN_CMP_FNS(16, uint16_t, int16_t)
GEN_CMP_FNS(32, uint32_t, int32_t)
GEN_CMP_FNS(64, uint64_t, int64_t)

/*
 * Masks and destination patterns.  Every mask leaves gaps well past element 0
 * -- a merging compare that mishandles position is correct at element 0 under
 * any reading, so a mask like "all ones except the top" would not catch it.
 */
static const pred_t masks[] = {
    { { 0x0000000000000000ULL, 0x0000000000000000ULL } },  /* nothing */
    { { 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL } },  /* everything */
    { { 0x0F0F0F0F0F0F0F0FULL, 0xF0F0F0F0F0F0F0F0ULL } },
    { { 0x0101010101010101ULL, 0x8080808080808080ULL } },
    { { 0x00000000FFFFFFFFULL, 0xFFFFFFFF00000000ULL } },
    { { 0x0000000000000002ULL, 0x0000000000000000ULL } },  /* element 1 only */
    { { 0xAAAAAAAAAAAAAAAAULL, 0x5555555555555555ULL } },
};
#define NMASKS (sizeof masks / sizeof masks[0])

static const pred_t dests[] = {
    { { 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL } },
    { { 0xDEADBEEFCAFEBABEULL, 0x0123456789ABCDEFULL } },
    { { 0x0000000000000000ULL, 0xFFFFFFFFFFFFFFFFULL } },
};
#define NDESTS (sizeof dests / sizeof dests[0])

static void fill_inputs(void)
{
    unsigned i;

    /*
     * Deterministic but varied, and arranged so each element view sees a mix
     * of less-than, equal and greater-than: vb is va with a rotating delta.
     */
    for (i = 0; i < VBYTES; i++) {
        va[i] = (uint8_t)(i * 7 + 13);
        vb[i] = (uint8_t)(va[i] + (int8_t[]){ -3, 0, 5, 0 }[i & 3]);
    }

    /* Alternating less-than / greater-than / equal, all finite. */
    for (i = 0; i < VBYTES / sizeof(float); i++) {
        ((float *)fa)[i] = (float)i - 7.5f;
        ((float *)fb)[i] = ((int)i & 1) ? (float)i - 7.5f : 3.25f - (float)i;
    }
    for (i = 0; i < VBYTES / sizeof(double); i++) {
        ((double *)da)[i] = (double)i - 7.5;
        ((double *)db)[i] = ((int)i & 1) ? (double)i - 7.5 : 3.25 - (double)i;
    }
}

int main(void)
{
    unsigned mi, di;

    fill_inputs();

    for (mi = 0; mi < NMASKS; mi++) {
        pred_t m = masks[mi];

        for (di = 0; di < NDESTS; di++) {
            pred_t d = dests[di];

#define RUN2(fnbase, model, step)                                             \
            check(#fnbase " p0", mi, fnbase##_p0(va, vb, m, d),               \
                  cmp_model(model, NULL, step, M_P0, m, d));                  \
            check(#fnbase " pN", mi, fnbase##_pn(va, vb, m, d),               \
                  cmp_model(model, NULL, step, M_PN, m, d));                  \
            check(#fnbase " mN", mi, fnbase##_mn(va, vb, m, d),               \
                  cmp_model(model, NULL, step, M_MN, m, d));                  \
            check(#fnbase " m0", mi, fnbase##_m0(va, vb, m, d),               \
                  cmp_model(model, NULL, step, M_M0, m, d));

#define RUN2P(fnbase, model, step, pa, pb)                                    \
            check(#fnbase " p0", mi, fnbase##_p0(pa, pb, m, d),               \
                  cmp_model(model, NULL, step, M_P0, m, d));                  \
            check(#fnbase " pN", mi, fnbase##_pn(pa, pb, m, d),               \
                  cmp_model(model, NULL, step, M_PN, m, d));                  \
            check(#fnbase " mN", mi, fnbase##_mn(pa, pb, m, d),               \
                  cmp_model(model, NULL, step, M_MN, m, d));                  \
            check(#fnbase " m0", mi, fnbase##_m0(pa, pb, m, d),               \
                  cmp_model(model, NULL, step, M_M0, m, d));

#define RUN1(fnbase, model, step)                                             \
            check(#fnbase " p0", mi, fnbase##_p0(va, m, d),                   \
                  cmp_model(model, NULL, step, M_P0, m, d));                  \
            check(#fnbase " pN", mi, fnbase##_pn(va, m, d),                   \
                  cmp_model(model, NULL, step, M_PN, m, d));                  \
            check(#fnbase " mN", mi, fnbase##_mn(va, m, d),                   \
                  cmp_model(model, NULL, step, M_MN, m, d));                  \
            check(#fnbase " m0", mi, fnbase##_m0(va, m, d),                   \
                  cmp_model(model, NULL, step, M_M0, m, d));

            RUN2(vlt_b, lt_8,  1)
            RUN2(vlt_h, lt_16, 2)
            RUN2(vlt_w, lt_32, 4)
            RUN2(vlt_l, lt_64, 8)

            RUN2(veq_b, eq_8,  1)
            RUN2(veq_h, eq_16, 2)
            RUN2(veq_w, eq_32, 4)
            RUN2(veq_l, eq_64, 8)

            RUN2P(vlt_f, lt_f32, 4, fa, fb)
            RUN2P(vlt_d, lt_f64, 8, da, db)

            RUN1(vltz_b, ltz_8,  1)
            RUN1(vltz_h, ltz_16, 2)
            RUN1(vltz_w, ltz_32, 4)
            RUN1(vltz_l, ltz_64, 8)
        }
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
