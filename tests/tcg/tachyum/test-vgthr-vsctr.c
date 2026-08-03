/*
 * Tachyum vector gather/scatter regression test -- the element-indexed (`e')
 * and non-temporal (`n'/`ne') variants in particular.
 *
 * vgthr and vsctr each exist in four flavours per element width, differing
 * only in how the index vector is read and in a cache hint:
 *
 *   vgthr/vsctr      index counts bytes,    temporal
 *   vgthrn/vsctrn    index counts bytes,    non-temporal
 *   vgthre/vsctre    index counts elements, temporal
 *   vgthrne/vsctrne  index counts elements, non-temporal
 *
 * so lane i addresses  Rb + Ra[i] * scale,  with scale 1 for the plain/`n'
 * forms and the element size for the `e'/`ne' ones.  (This `e' is *not* the `e'
 * of vlde/vste, which is an endian swap -- note vgthre/vsctre have a byte view
 * and vlde/vste do not.)  A non-temporal hint has no architecturally visible
 * effect, so an `n' form must behave exactly like its temporal twin.
 *
 * Only vgthr/vsctr were implemented; the other twelve families had no translate
 * function and raised SIGILL -- issue #404.
 *
 * The byte-indexed and element-indexed forms are handed indices that must
 * address the *same* elements (idx_b[i] == idx_e[i] * sizeof(element)) and are
 * required to produce identical results.  That is what pins the scale: an
 * unscaled `e' form, or a scale leaking into a plain form, shows up as a
 * mismatch rather than as a plausible-looking permutation.
 *
 * Predicated (p != p0) runs go through the helper path and unpredicated ones
 * through inline TCG, so both implementations of the scale are exercised.
 *
 * The index element is a 32-bit word for the b/h/w data views and a 64-bit long
 * for the l view -- the Wn/Ln spelling in the PROTO_ tables is the runtime lane
 * width, not just a disassembly convention.  One index lane feeds one data
 * lane, so a b-view gather fills only a quarter of its destination and an
 * h-view gather half of it, the rest reading 0; the predicate follows the index
 * lane, so its bit stride is the index width.  The tests below pin that shape,
 * not just the values: a scatter that reached further than its index vector
 * would overwrite a sentinel.
 *
 * Operand syntax (from the binutils PROTO_ tables):
 *   vgthr  Wd, Pp, [Rb, Wa]    PROTO_WPRW / LPRL ...
 *   vsctr  [Rb, Wa], Pp, Wd    PROTO_RWPW / RLPL ...
 *   pmov   Pd, Ra              PROTO_PR -- GPR bits straight into the predicate
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Widest vector = 1024 bits = 128 bytes. */
#define VBYTES 128

static int failures;

/*
 * Runtime vector width in bytes: vld/vst move exactly env->vec_size bytes, so
 * copying an all-ones vector over a zeroed buffer marks the live width.
 */
static unsigned vec_bytes(void)
{
    _Alignas(VBYTES) unsigned char ones[VBYTES], buf[VBYTES];
    unsigned n = 0;

    memset(ones, 0xff, sizeof ones);
    memset(buf, 0, sizeof buf);
    __asm__ __volatile__(
        "vld b0, p0, [%[src]]\n\t"
        "vst [%[dst]], p0, b0\n\t"
        : : [dst] "r"(buf), [src] "r"(ones) : "memory", "v0");
    while (n < VBYTES && buf[n]) {
        n++;
    }
    return n;
}

/*
 * One stub per (mnemonic, element view).  `view' is the data element view
 * letter (b/h/w/l) and is what selects the opcode; `iview' is how the index
 * register has to be *spelled*, which the assembler ties to the PROTO_ entry
 * rather than to the data width -- w for the b/h/w views, l for the l view
 * (`vgthr b0, p0, [r6, b1]' is rejected with "bad stride operand").
 *
 * The index vector is loaded through the byte view, so its in-memory layout is
 * entirely the caller's business.
 */
#define GEN_GTHR_P0(name, insn, view, iview)                                  \
    static void name(void *out, const void *base, const void *idx)            \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld   b1, p0, [%[idx]]\n\t"                                      \
            #insn " " #view "0, p0, [%[base], " #iview "1]\n\t"               \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [base] "r"(base), [idx] "r"(idx)              \
            : "memory", "v0", "v1");                                          \
    }

#define GEN_GTHR_P7(name, insn, view, iview)                                  \
    static void name(void *out, const void *base, const void *idx,            \
                     unsigned long pmask)                                     \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "pmov  p7, %[pm]\n\t"                                             \
            "vld   b1, p0, [%[idx]]\n\t"                                      \
            #insn " " #view "0, p7, [%[base], " #iview "1]\n\t"               \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [base] "r"(base), [idx] "r"(idx),             \
                [pm] "r"(pmask)                                               \
            : "memory", "v0", "v1", "p7");                                    \
    }

#define GEN_SCTR_P0(name, insn, view, iview)                                  \
    static void name(void *base, const void *idx, const void *data)           \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld   b1, p0, [%[idx]]\n\t"                                      \
            "vld   b0, p0, [%[data]]\n\t"                                     \
            #insn " [%[base], " #iview "1], p0, " #view "0\n\t"               \
            : : [base] "r"(base), [idx] "r"(idx), [data] "r"(data)            \
            : "memory", "v0", "v1");                                          \
    }

#define GEN_SCTR_P7(name, insn, view, iview)                                  \
    static void name(void *base, const void *idx, const void *data,           \
                     unsigned long pmask)                                     \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "pmov  p7, %[pm]\n\t"                                             \
            "vld   b1, p0, [%[idx]]\n\t"                                      \
            "vld   b0, p0, [%[data]]\n\t"                                     \
            #insn " [%[base], " #iview "1], p7, " #view "0\n\t"               \
            : : [base] "r"(base), [idx] "r"(idx), [data] "r"(data),           \
                [pm] "r"(pmask)                                               \
            : "memory", "v0", "v1", "p7");                                    \
    }

/* All four flavours x all four element views, unpredicated. */
#define GEN_VIEW(view, iview)                                                 \
    GEN_GTHR_P0(gthr_##view,   vgthr,   view, iview)                          \
    GEN_GTHR_P0(gthrn_##view,  vgthrn,  view, iview)                          \
    GEN_GTHR_P0(gthre_##view,  vgthre,  view, iview)                          \
    GEN_GTHR_P0(gthrne_##view, vgthrne, view, iview)                          \
    GEN_SCTR_P0(sctr_##view,   vsctr,   view, iview)                          \
    GEN_SCTR_P0(sctrn_##view,  vsctrn,  view, iview)                          \
    GEN_SCTR_P0(sctre_##view,  vsctre,  view, iview)                          \
    GEN_SCTR_P0(sctrne_##view, vsctrne, view, iview)                          \
    GEN_GTHR_P7(gthr_p7_##view,  vgthr,  view, iview)                         \
    GEN_GTHR_P7(gthre_p7_##view, vgthre, view, iview)                         \
    GEN_SCTR_P7(sctre_p7_##view, vsctre, view, iview)

GEN_VIEW(b, w)
GEN_VIEW(h, w)
GEN_VIEW(w, w)
GEN_VIEW(l, l)

typedef void (*gthr_fn)(void *out, const void *base, const void *idx);
typedef void (*sctr_fn)(void *base, const void *idx, const void *data);
typedef void (*gthr_p7_fn)(void *out, const void *base, const void *idx,
                           unsigned long pmask);
typedef void (*sctr_p7_fn)(void *base, const void *idx, const void *data,
                           unsigned long pmask);

/*
 * The four flavours in a fixed order: the first two index bytes, the last two
 * index elements.
 */
static const char *const gnames[4] = {
    "vgthr", "vgthrn", "vgthre", "vgthrne"
};
static const char *const snames[4] = {
    "vsctr", "vsctrn", "vsctre", "vsctrne"
};

static const struct view {
    const char *tag;
    unsigned elsz;          /* data element size */
    unsigned isz;           /* index element size -- 4 except for the l view */
    gthr_fn g[4];
    sctr_fn s[4];
    gthr_p7_fn gp7;         /* element-indexed, predicated */
    sctr_p7_fn sp7;
} views[] = {
    { "b", 1, 4, { gthr_b, gthrn_b, gthre_b, gthrne_b },
                 { sctr_b, sctrn_b, sctre_b, sctrne_b },
                 gthre_p7_b, sctre_p7_b },
    { "h", 2, 4, { gthr_h, gthrn_h, gthre_h, gthrne_h },
                 { sctr_h, sctrn_h, sctre_h, sctrne_h },
                 gthre_p7_h, sctre_p7_h },
    { "w", 4, 4, { gthr_w, gthrn_w, gthre_w, gthrne_w },
                 { sctr_w, sctrn_w, sctre_w, sctrne_w },
                 gthre_p7_w, sctre_p7_w },
    { "l", 8, 8, { gthr_l, gthrn_l, gthre_l, gthrne_l },
                 { sctr_l, sctrn_l, sctre_l, sctrne_l },
                 gthre_p7_l, sctre_p7_l },
};

/*
 * Predicated byte-indexed gathers, kept separate so the helper path is also
 * exercised with a scale of 1.
 */
static const gthr_p7_fn gthr_p7[4] = {
    gthr_p7_b, gthr_p7_h, gthr_p7_w, gthr_p7_l
};

/* Little-endian element accessors over a raw vector-sized buffer. */
static uint64_t rd(const void *p, unsigned i, unsigned elsz)
{
    uint64_t v = 0;

    memcpy(&v, (const unsigned char *)p + i * elsz, elsz);
    return v;
}

static void wr(void *p, unsigned i, unsigned elsz, uint64_t v)
{
    memcpy((unsigned char *)p + i * elsz, &v, elsz);
}

/* Distinct per-lane payloads, and a sentinel no payload can collide with. */
static uint64_t payload(unsigned i, unsigned elsz)
{
    return (0x40ull << (8 * (elsz - 1))) + i;
}

static uint64_t sentinel(unsigned elsz)
{
    return 0x1111111111111111ull >> (8 * (8 - elsz));
}

static void check(const char *op, const char *tag, unsigned i,
                  uint64_t got, uint64_t exp)
{
    if (got != exp) {
        printf("%s.%s lane %-3u : 0x%016llx (exp 0x%016llx) FAIL\n",
               op, tag, i, (unsigned long long)got, (unsigned long long)exp);
        failures++;
    }
}

/*
 * Predicate bit layout, mirroring target/tachyum/predicate.h: lane i of an
 * elsz-byte element is bit i * elsz.  pmov only fills the low 64 bits, so lanes
 * from bit 64 up are unselected -- which the expectations must model too.
 */
static unsigned long even_mask(unsigned elsz, unsigned nlanes)
{
    unsigned long m = 0;

    for (unsigned i = 0; i < nlanes; i++) {
        if (!(i & 1) && i * elsz < 64) {
            m |= 1UL << (i * elsz);
        }
    }
    return m;
}

static int selected(unsigned long m, unsigned i, unsigned elsz)
{
    return i * elsz < 64 && ((m >> (i * elsz)) & 1);
}

int main(void)
{
    _Alignas(VBYTES) unsigned char src[VBYTES], dst[VBYTES];
    _Alignas(VBYTES) unsigned char out[VBYTES], idx[VBYTES];
    const unsigned vb = vec_bytes();

    printf("vector width: %u bytes\n", vb);

    for (unsigned v = 0; v < 4; v++) {
        const struct view *V = &views[v];
        const unsigned elsz = V->elsz, isz = V->isz;
        /*
         * One index lane per data lane, so the operation is only as wide as the
         * index vector: `lanes' addresses are formed, filling data elements
         * 0..lanes-1 out of the `nd' the live vector holds.  For w/l the two
         * are equal; the b view fills a quarter of the register and the h view
         * half of it.
         */
        const unsigned lanes = vb / isz;
        const unsigned nd = vb / elsz;
        const unsigned dmax = VBYTES / elsz;
        unsigned long m;

        for (unsigned i = 0; i < dmax; i++) {
            wr(src, i, elsz, payload(i, elsz));
        }

        /*
         * Reversal permutation from the top of the live data elements down:
         * lane i addresses data element nd - 1 - i.  Every lane gets a distinct
         * index, so no lane's store can be hidden by another's, and for the
         * narrow views the untouched low elements pin how far the operation
         * reaches: a b-view scatter must leave the bottom three quarters of the
         * destination at its sentinel.
         */
        for (unsigned k = 0; k < 4; k++) {
            for (unsigned i = 0; i < VBYTES / isz; i++) {
                unsigned p = (i < lanes) ? nd - 1 - i : i;
                wr(idx, i, isz, k < 2 ? (uint64_t)p * elsz : p);
            }

            /* gather -- data elements with no index lane behind them read 0 */
            memset(out, 0xff, sizeof out);
            V->g[k](out, src, idx);
            for (unsigned i = 0; i < lanes; i++) {
                check(gnames[k], V->tag, i, rd(out, i, elsz),
                      payload(nd - 1 - i, elsz));
            }
            for (unsigned i = lanes; i < nd; i++) {
                check(gnames[k], V->tag, i, rd(out, i, elsz), 0);
            }

            /* scatter -- an unaddressed data element is not stored at all */
            for (unsigned i = 0; i < dmax; i++) {
                wr(dst, i, elsz, sentinel(elsz));
            }
            V->s[k](dst, idx, src);
            for (unsigned i = 0; i < dmax; i++) {
                uint64_t exp = (i >= nd - lanes && i < nd)
                               ? payload(nd - 1 - i, elsz) : sentinel(elsz);
                check(snames[k], V->tag, i, rd(dst, i, elsz), exp);
            }
        }

        /*
         * Predicated (helper path), identity indices plus an even-lanes mask.
         * The predicate follows the index lane, so its stride is isz, not elsz.
         * A selected lane moves its element; an unselected one reads/writes a
         * zero (p-bank = zeroing mode -- an unselected scatter lane stores 0,
         * it does not skip the store; that matches the reference simulator).
         */
        m = even_mask(isz, lanes);

        for (unsigned i = 0; i < VBYTES / isz; i++) {
            wr(idx, i, isz, (uint64_t)i * elsz);
        }
        memset(out, 0xff, sizeof out);
        gthr_p7[v](out, src, idx, m);
        for (unsigned i = 0; i < lanes; i++) {
            check("vgthr/p7", V->tag, i, rd(out, i, elsz),
                  selected(m, i, isz) ? payload(i, elsz) : 0);
        }
        for (unsigned i = lanes; i < nd; i++) {
            check("vgthr/p7", V->tag, i, rd(out, i, elsz), 0);
        }

        for (unsigned i = 0; i < VBYTES / isz; i++) {
            wr(idx, i, isz, i);
        }
        memset(out, 0xff, sizeof out);
        V->gp7(out, src, idx, m);
        for (unsigned i = 0; i < lanes; i++) {
            check("vgthre/p7", V->tag, i, rd(out, i, elsz),
                  selected(m, i, isz) ? payload(i, elsz) : 0);
        }
        for (unsigned i = lanes; i < nd; i++) {
            check("vgthre/p7", V->tag, i, rd(out, i, elsz), 0);
        }

        for (unsigned i = 0; i < dmax; i++) {
            wr(dst, i, elsz, sentinel(elsz));
        }
        V->sp7(dst, idx, src, m);
        for (unsigned i = 0; i < lanes; i++) {
            check("vsctre/p7", V->tag, i, rd(dst, i, elsz),
                  selected(m, i, isz) ? payload(i, elsz) : 0);
        }
        for (unsigned i = lanes; i < dmax; i++) {
            check("vsctre/p7", V->tag, i, rd(dst, i, elsz), sentinel(elsz));
        }
    }

    if (failures) {
        printf("FAILED: %d case(s)\n", failures);
        return 1;
    }
    printf("OK\n");
    return 0;
}
