/*
 * Tachyum vsts / vldd unpredicated-mode test (issue #418).
 *
 * Both instructions used to reach their runtime helper for *every* predicate,
 * including the two that carry no mask:
 *
 *   p0   every lane is active
 *   m0   element 0 only (stores); vldd has no such arm -- see below
 *
 * Those now translate to inline TCG.  An inline path is a second, independently
 * written implementation of the same instruction, so the risk is not that it is
 * slow but that it disagrees with the helper -- on element order, on the sign
 * and scale of the stride, on how far it walks at a sub-maximal vector width, or
 * on which addresses it touches at all.  Everything here is checked against an
 * expectation computed in C, so it holds whichever path the translator picks.
 *
 * vsts is the strided store: element i goes to base + i * stride elements, with
 * a signed stride from a GPR (vsts) or an unsigned 5-bit immediate (vstse).
 *
 * vldd is the compacting load: only active lanes are read, and they are packed
 * densely at the base of the destination.  Under p0 every lane is active, so the
 * compaction is the identity and vldd *is* vld -- that equivalence is what the
 * p0 checks below pin down, at every element size and at an unaligned base,
 * since vldd has no aligned variant and enforces no element alignment.
 *
 * vldd's m0 is deliberately absent: predr[m0 & 7] reads p0's all-ones, so m0
 * loads the whole vector rather than element 0.  That is what both this
 * emulator and its predicate helper have always done; it is not what m0 means
 * for a *store*, and settling it is not this test's business.  The p1/m1 cases
 * are here as a guard that the predicated paths still reach the helper
 * unchanged.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   vsts  Rb, Ra,     Pp, Wd     PROTO_RRPW  -- Ra = stride, in elements
 *   vstse Rb, UIMM5a, Pp, Wd     PROTO_RUPW  -- immediate stride, unsigned
 *   vldd  Bd, Pp, [Ra]           PROTO_BPRO
 *   vldse Bd, Pp, Rb, UIMM5a     PROTO_BPRU  -- immediate strided load
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Widest vector is VLEN 1024 = 128 bytes. */
#define VBYTES 128

/*
 * The strided stores scatter across a wide span: 128 byte-lanes at stride 3
 * reach 384 bytes forward, and a negative stride reaches the same distance
 * back, so the base sits in the middle of a buffer with room on both sides.
 */
#define BUF_BYTES 2048
#define BASE_OFF  1024

#define FILL 0xA5   /* pre-fill: "this location was not written" */

/*
 * UVCR.VL: 3 = 1024b, 2 = 512b, 1 = 256b.  VL 0 and 4..5 are reserved and a
 * guest write of one faults, so 3..1 is the whole implemented range.
 */
#define VL_MAX 3

static unsigned char src[VBYTES + 8];      /* +8: room to load from src+1 */
static unsigned char buf[BUF_BYTES];
static unsigned char out[VBYTES];
static unsigned char want[BUF_BYTES];

static int32_t sign[VBYTES / 4];           /* p1 <- vltz sign */

static int failures;

/*
 * Every block scribbles on v0..v3 and p1, and each one runs at the requested
 * vector width and puts the width back before returning.  The restore matters:
 * the *compiler's* vector code was generated against the compile-time VLEN and
 * silently computes the wrong thing at a narrower width, so the change must not
 * outlive the asm block.
 */
#define VCLOBBER "v0", "v1", "v2", "v3", "p1", "memory"

#define WIDTH_IN \
    [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)

/*
 * vsts with the stride in a GPR.  v2 is loaded through the byte view, so the
 * register holds the same bytes whatever element size the store then uses.
 */
#define GEN_VSTS(sfx, view)                                             \
    static void vsts_##sfx(int vl, long stride)                         \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts  uvcr, %[vl]\n\t"                                      \
            "vld  b2, p0, [%[src]]\n\t"                                 \
            "vsts %[dst], %[stride], p0, " view "2\n\t"                  \
            "mts  uvcr, %[full]\n\t"                                    \
            : : [dst] "r"(buf + BASE_OFF), [src] "r"(src),              \
                [stride] "r"(stride), WIDTH_IN                          \
            : VCLOBBER);                                                \
    }

/* vstse with an immediate stride -- the immediate is unsigned 5-bit. */
#define GEN_VSTSEI(sfx, view, imm)                                      \
    static void vstsei_##sfx##_##imm(int vl)                            \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts   uvcr, %[vl]\n\t"                                     \
            "vld   b2, p0, [%[src]]\n\t"                                \
            "vstse %[dst], " #imm ", p0, " view "2\n\t"                 \
            "mts   uvcr, %[full]\n\t"                                   \
            : : [dst] "r"(buf + BASE_OFF), [src] "r"(src), WIDTH_IN     \
            : VCLOBBER);                                                \
    }

/*
 * vldd under p0, from a base that may be unaligned.  The result is written back
 * out through the byte view, so `out` holds the destination register verbatim.
 */
#define GEN_VLDD_P0(sfx, view)                                          \
    static void vldd_p0_##sfx(int vl, const void *from)                 \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts  uvcr, %[vl]\n\t"                                      \
            "vldd " view "0, p0, [%[from]]\n\t"                         \
            "vst  [%[out]], p0, b0\n\t"                                 \
            "mts  uvcr, %[full]\n\t"                                    \
            : : [out] "r"(out), [from] "r"(from), WIDTH_IN              \
            : VCLOBBER);                                                \
    }

/*
 * vldd under a real predicate, at 32-bit elements.  p1 comes from vltz over a
 * vector of alternating signs, giving "odd lanes active"; v0 is seeded from
 * src so merging mode has something to preserve.
 */
#define GEN_VLDD_PRED(mode, pred)                                       \
    static void vldd_##mode##_w(int vl)                                 \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts  uvcr, %[vl]\n\t"                                      \
            "vld  b3, p0, [%[sign]]\n\t"                                \
            "vltz p1, p0, w3\n\t"                                       \
            "vld  b0, p0, [%[src]]\n\t"                                 \
            "vldd w0, " pred ", [%[from]]\n\t"                          \
            "vst  [%[out]], p0, b0\n\t"                                 \
            "mts  uvcr, %[full]\n\t"                                    \
            : : [out] "r"(out), [from] "r"(buf), [src] "r"(src),        \
                [sign] "r"(sign), WIDTH_IN                              \
            : VCLOBBER);                                                \
    }

GEN_VSTS(b, "b") GEN_VSTS(h, "h") GEN_VSTS(w, "w") GEN_VSTS(l, "l")

GEN_VSTSEI(b, "b", 1) GEN_VSTSEI(h, "h", 1)
GEN_VSTSEI(w, "w", 1) GEN_VSTSEI(l, "l", 1)
GEN_VSTSEI(b, "b", 3) GEN_VSTSEI(h, "h", 3)
GEN_VSTSEI(w, "w", 3) GEN_VSTSEI(l, "l", 3)

GEN_VLDD_P0(b, "b") GEN_VLDD_P0(h, "h")
GEN_VLDD_P0(w, "w") GEN_VLDD_P0(l, "l")

/*
 * vldse under p0: immediate strided load, element i from base + i*imm
 * elements.  The translator specializes the immediate: stride 1 takes a
 * contiguous chunk path (which must enforce no alignment, hence the unaligned
 * bases below), other strides become constant per-element offsets (#461).
 */
#define GEN_VLDSE(sfx, view, imm)                                       \
    static void vldse_##sfx##_##imm(int vl, const void *from)           \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts   uvcr, %[vl]\n\t"                                     \
            "vldse " view "0, p0, %[from], " #imm "\n\t"                \
            "vst   [%[out]], p0, b0\n\t"                                \
            "mts   uvcr, %[full]\n\t"                                   \
            : : [out] "r"(out), [from] "r"(from), WIDTH_IN              \
            : VCLOBBER);                                                \
    }

GEN_VLDSE(b, "b", 1) GEN_VLDSE(h, "h", 1)
GEN_VLDSE(w, "w", 1) GEN_VLDSE(l, "l", 1)
GEN_VLDSE(b, "b", 3) GEN_VLDSE(h, "h", 3)
GEN_VLDSE(w, "w", 3) GEN_VLDSE(l, "l", 3)

GEN_VLDD_PRED(p1, "p1")
GEN_VLDD_PRED(m1, "m1")

static void check(const char *what, int vl, const unsigned char *got,
                  const unsigned char *expected, unsigned n)
{
    unsigned shown = 0;

    if (!memcmp(got, expected, n)) {
        return;
    }
    failures++;
    printf("FAIL [VL=%d] %s\n", vl, what);
    for (unsigned i = 0; i < n && shown < 8; i++) {
        if (got[i] != expected[i]) {
            printf("     [%4u] got %02x want %02x\n", i, got[i], expected[i]);
            shown++;
        }
    }
}

/*
 * How many bytes the live vector holds at width vl.  An unpredicated vst writes
 * exactly the live vector, so the run of disturbed bytes is the width -- no CSR
 * read needed, and the test then works at any VLEN.
 */
static unsigned live_bytes(int vl)
{
    unsigned n = 0;

    memset(out, FILL, sizeof out);
    __asm__ __volatile__(
        "mts uvcr, %[vl]\n\t"
        "vld b2, p0, [%[src]]\n\t"
        "vst [%[out]], p0, b2\n\t"
        "mts uvcr, %[full]\n\t"
        : : [out] "r"(out), [src] "r"(src), WIDTH_IN
        : VCLOBBER);
    while (n < VBYTES && out[n] != FILL) {
        n++;
    }
    return n;
}

/* Where a p0 strided store puts every element, computed independently. */
static void expect_strided(unsigned esz, unsigned vbytes, long stride)
{
    unsigned lanes = vbytes / esz;

    memset(want, FILL, sizeof want);
    for (unsigned i = 0; i < lanes; i++) {
        long off = (long)BASE_OFF + (long)i * stride * (long)esz;

        memcpy(want + off, src + i * esz, esz);
    }
}

static void run_strided(const char *what, int vl, unsigned esz, unsigned vbytes,
                        long stride, void (*run)(int, long))
{
    char label[96];

    memset(buf, FILL, sizeof buf);
    run(vl, stride);
    expect_strided(esz, vbytes, stride);
    snprintf(label, sizeof label, "%s stride %+ld", what, stride);
    check(label, vl, buf, want, BUF_BYTES);
}

static void run_strided_imm(const char *what, int vl, unsigned esz,
                            unsigned vbytes, long stride, void (*run)(int))
{
    char label[96];

    memset(buf, FILL, sizeof buf);
    run(vl);
    expect_strided(esz, vbytes, stride);
    snprintf(label, sizeof label, "%s stride %+ld", what, stride);
    check(label, vl, buf, want, BUF_BYTES);
}

/* p0 vldd is a plain contiguous load of the live vector. */
static void run_vldd_p0(const char *what, int vl, unsigned vbytes,
                        unsigned base_off, void (*run)(int, const void *))
{
    char label[96];

    memset(out, FILL, sizeof out);
    run(vl, src + base_off);
    memcpy(want, src + base_off, vbytes);
    snprintf(label, sizeof label, "%s from src+%u", what, base_off);
    check(label, vl, out, want, vbytes);
}

/*
 * p0 vldse: element i of the register comes from base + i*stride*esz.  The
 * source is `buf`, wide enough for the farthest lane (128 byte-lanes at
 * stride 3 reach 384 bytes; the immediate is unsigned, so only forward).
 */
static void run_vldse(const char *what, int vl, unsigned esz, unsigned vbytes,
                      long stride, unsigned base_off,
                      void (*run)(int, const void *))
{
    char label[96];

    for (unsigned i = 0; i < BUF_BYTES; i++) {
        buf[i] = (unsigned char)(0x30 + i * 5);
    }
    memset(out, FILL, sizeof out);
    run(vl, buf + base_off);
    for (unsigned i = 0; i < vbytes / esz; i++) {
        memcpy(want + i * esz, buf + base_off + i * stride * esz, esz);
    }
    snprintf(label, sizeof label, "%s stride %ld from buf+%u",
             what, stride, base_off);
    check(label, vl, out, want, vbytes);
}

static void run_checks(int vl)
{
    unsigned vbytes = live_bytes(vl);
    unsigned lanes_w = vbytes / 4;

    printf("VL=%d: %u vector bytes\n", vl, vbytes);

    /*
     * ---- vsts, register stride.  Stride 1 is the contiguous case, 3 spreads
     * the elements out, and the negative strides run the vector backwards
     * through memory -- the stride is signed, and a path that scaled it as
     * unsigned would land 2^64 * esz bytes away instead.
     */
    static const long strides[] = { 1, 3, -1, -2 };

    for (unsigned s = 0; s < sizeof strides / sizeof strides[0]; s++) {
        long st = strides[s];

        run_strided("vsts b p0", vl, 1, vbytes, st, vsts_b);
        run_strided("vsts h p0", vl, 2, vbytes, st, vsts_h);
        run_strided("vsts w p0", vl, 4, vbytes, st, vsts_w);
        run_strided("vsts l p0", vl, 8, vbytes, st, vsts_l);
    }

    /* ---- vstse, immediate stride (unsigned 5-bit, so no negative case) ---- */
    run_strided_imm("vstse b p0", vl, 1, vbytes, 1, vstsei_b_1);
    run_strided_imm("vstse h p0", vl, 2, vbytes, 1, vstsei_h_1);
    run_strided_imm("vstse w p0", vl, 4, vbytes, 1, vstsei_w_1);
    run_strided_imm("vstse l p0", vl, 8, vbytes, 1, vstsei_l_1);

    run_strided_imm("vstse b p0", vl, 1, vbytes, 3, vstsei_b_3);
    run_strided_imm("vstse h p0", vl, 2, vbytes, 3, vstsei_h_3);
    run_strided_imm("vstse w p0", vl, 4, vbytes, 3, vstsei_w_3);
    run_strided_imm("vstse l p0", vl, 8, vbytes, 3, vstsei_l_3);

    /*
     * ---- vldd under p0 == vld.  Element size must not change the result: the
     * compaction is the identity, so all four are the same byte copy.  Base
     * offset 1 is deliberately unaligned for h/w/l -- vldd enforces no element
     * alignment, and a fast path that borrowed vld's alignment would fault.
     */
    for (unsigned off = 0; off <= 1; off++) {
        run_vldd_p0("vldd b p0", vl, vbytes, off, vldd_p0_b);
        run_vldd_p0("vldd h p0", vl, vbytes, off, vldd_p0_h);
        run_vldd_p0("vldd w p0", vl, vbytes, off, vldd_p0_w);
        run_vldd_p0("vldd l p0", vl, vbytes, off, vldd_p0_l);
    }

    /*
     * ---- vldse, immediate stride.  Stride 1 is the contiguous chunk path
     * and must enforce no alignment at all, so it also runs from base+1;
     * stride 3 takes the constant-offset path.
     */
    for (unsigned off = 0; off <= 1; off++) {
        run_vldse("vldse b p0", vl, 1, vbytes, 1, off, vldse_b_1);
        run_vldse("vldse h p0", vl, 2, vbytes, 1, off, vldse_h_1);
        run_vldse("vldse w p0", vl, 4, vbytes, 1, off, vldse_w_1);
        run_vldse("vldse l p0", vl, 8, vbytes, 1, off, vldse_l_1);
    }
    run_vldse("vldse b p0", vl, 1, vbytes, 3, 0, vldse_b_3);
    run_vldse("vldse h p0", vl, 2, vbytes, 3, 0, vldse_h_3);
    run_vldse("vldse w p0", vl, 4, vbytes, 3, 0, vldse_w_3);
    run_vldse("vldse l p0", vl, 8, vbytes, 3, 0, vldse_l_3);

    /*
     * ---- vldd under a real predicate still compacts, via the helper.  Source
     * is `buf`, seeded with a pattern distinct from src so a destination lane
     * the load left alone is visibly src's.
     */
    for (unsigned i = 0; i < BUF_BYTES; i++) {
        buf[i] = (unsigned char)(0x40 + i);
    }

    {
        uint32_t w[VBYTES / 4];
        unsigned d = 0;

        memset(out, FILL, sizeof out);
        vldd_p1_w(vl);
        for (unsigned i = 0; i < lanes_w; i++) {
            if (i % 2) {
                memcpy(&w[d++], buf + i * 4, 4);
            }
        }
        memcpy(want, w, d * 4);
        memset(want + d * 4, 0, vbytes - d * 4);   /* zeroing clears the tail */
        check("vldd w p1 (compacts active lanes, zero-fills the tail)",
              vl, out, want, vbytes);

        d = 0;
        memset(out, FILL, sizeof out);
        vldd_m1_w(vl);
        for (unsigned i = 0; i < lanes_w; i++) {
            if (i % 2) {
                memcpy(&w[d++], buf + i * 4, 4);
            }
        }
        memcpy(want, w, d * 4);
        /* merging keeps the tail, and v0 was seeded from src */
        memcpy(want + d * 4, src + d * 4, vbytes - d * 4);
        check("vldd w m1 (compacts active lanes, leaves the tail alone)",
              vl, out, want, vbytes);
    }
}

int main(void)
{
    for (unsigned i = 0; i < sizeof src; i++) {
        src[i] = (unsigned char)(0x11 * (i & 7) + i);
    }
    for (unsigned i = 0; i < VBYTES / 4; i++) {
        sign[i] = (i % 2) ? -1 : 1;     /* p1 = odd lanes active */
    }

    /*
     * Sweep the implemented vector widths.  A full-width-only run cannot tell a
     * loop bounded by env->vec_size from one bounded by the compile-time
     * register size -- at VLEN 1024 they are the same number.
     */
    for (int vl = VL_MAX; vl >= 1; vl--) {
        run_checks(vl);
    }

    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all vsts/vldd unpredicated-mode checks passed\n");
    return 0;
}
