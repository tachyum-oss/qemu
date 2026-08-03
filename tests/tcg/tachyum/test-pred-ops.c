/*
 * Tachyum predicate-register operation test.
 *
 * Covers the ops that issue #413 moved out of runtime helpers and into
 * translate-time TCG: pfill{b,h,w,l}, pmov (both directions), padd/padd-imm/
 * psub, and the pmask/pmaskc register forms.  Every one is a pure rewrite that
 * must be bit-identical to the helper it replaced, so this test exists to be
 * run against both binaries: expectations are computed here from a C model, and
 * running the same executable under a pre-change qemu-tachyum -- which takes
 * the helper path -- is what makes it a differential test.
 *
 * Predicate values are built and read back with pins/pxtr, which are unrelated
 * to any op under test, so a bug in one of them cannot mask a bug in another:
 *   pins pD, Ra, imm3     PROTO_PRU3 -- write 64-bit word (imm*8)%16 of pD
 *   pxtr Rd, pA, imm5     PROTO_RPU5 -- read that word back
 *
 * Operand syntax of the ops under test (from the binutils PROTO_ tables):
 *   pfillb pD, u16        PROTO_PU16   (also pfillh/pfillw/pfilll)
 *   pmov   pD, Xa         PROTO_PX     -- vpmov, VRF -> PRF
 *   pmov   Xd, pA         PROTO_XP     -- pvmov, PRF -> VRF (+ zeroes the tail)
 *   padd   pD, pA, pB     PROTO_PPP    (psub likewise)
 *   padd   pD, pA, s28    PROTO_PPI28  -- sign-extended immediate
 *   pmaskb pD, Rb         PROTO_PRb    (also h/w/l and the pmaskc* inverses)
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef unsigned __int128 u128;

/* UVCR.VL encodings: 1 = 256b, 2 = 512b, 3 = 1024b. */
#define VL_256  1
#define VL_512  2
#define VL_1024 3

/* Predicate registers are PLEN_BITS wide; on this build that is two words. */
#define PWORDS 2

static int failures;
static unsigned long checks;

static void check(const char *what, uint64_t glo, uint64_t ghi,
                  uint64_t elo, uint64_t ehi)
{
    checks++;
    if (glo != elo || ghi != ehi) {
        failures++;
        printf("FAIL %-24s got %016" PRIx64 ":%016" PRIx64
               " exp %016" PRIx64 ":%016" PRIx64 "\n", what, ghi, glo, ehi, elo);
    }
}

/* ---------------------------------------------------------------- padd/psub */

#define GEN_PADD_PP(name, insn)                                               \
    static void name(uint64_t alo, uint64_t ahi, uint64_t blo, uint64_t bhi,  \
                     uint64_t *rlo, uint64_t *rhi)                            \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "pins  p2, %[alo], 0\n\t"                                         \
            "pins  p2, %[ahi], 1\n\t"                                         \
            "pins  p3, %[blo], 0\n\t"                                         \
            "pins  p3, %[bhi], 1\n\t"                                         \
            #insn " p4, p2, p3\n\t"                                           \
            "pxtr  %[lo], p4, 0\n\t"                                          \
            "pxtr  %[hi], p4, 1\n\t"                                          \
            : [lo] "=&r"(*rlo), [hi] "=&r"(*rhi)                              \
            : [alo] "r"(alo), [ahi] "r"(ahi), [blo] "r"(blo), [bhi] "r"(bhi)  \
            : "p2", "p3", "p4");                                              \
    }

GEN_PADD_PP(padd_pp, padd)
GEN_PADD_PP(psub_pp, psub)

/* The immediate is an assembly-time literal, so one function per value. */
#define GEN_PADDI(name, lit)                                                  \
    static void name(uint64_t alo, uint64_t ahi, uint64_t *rlo, uint64_t *rhi)\
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "pins p2, %[alo], 0\n\t"                                          \
            "pins p2, %[ahi], 1\n\t"                                          \
            "padd p4, p2, " #lit "\n\t"                                       \
            "pxtr %[lo], p4, 0\n\t"                                           \
            "pxtr %[hi], p4, 1\n\t"                                           \
            : [lo] "=&r"(*rlo), [hi] "=&r"(*rhi)                              \
            : [alo] "r"(alo), [ahi] "r"(ahi)                                  \
            : "p2", "p4");                                                    \
    }

/*
 * The immediate field is 5 bits without an XIMM prefix, which the assembler
 * does not emit for this mnemonic, so the reachable range is -16..15.  That
 * still covers what the rewrite can get wrong -- the sign extension of the
 * immediate into the high word.
 */
GEN_PADDI(paddi_0,    0)
GEN_PADDI(paddi_1,    1)
GEN_PADDI(paddi_m1,  -1)
GEN_PADDI(paddi_max, 15)
GEN_PADDI(paddi_min, -16)

/* ------------------------------------------------------------------- pfill */

#define GEN_PFILL(name, insn, lit)                                            \
    static void name(unsigned vl, uint64_t *rlo, uint64_t *rhi)               \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "mts   uvcr, %[vl]\n\t"                                           \
            #insn " p4, " #lit "\n\t"                                         \
            "mts   uvcr, %[full]\n\t"                                         \
            "pxtr  %[lo], p4, 0\n\t"                                          \
            "pxtr  %[hi], p4, 1\n\t"                                          \
            : [lo] "=&r"(*rlo), [hi] "=&r"(*rhi)                              \
            : [vl] "r"((unsigned long)vl),                                    \
              [full] "r"((unsigned long)VL_1024)                              \
            : "p4");                                                          \
    }

/*
 * Same 5-bit immediate limit as padd above, so the reachable imm16 values are
 * 0..31.  Element i reads bit i % 16 of the immediate, and the byte form has
 * 128 elements, so bits 0..4 still exercise the modulo wrap that the fold has
 * to reproduce.
 */
GEN_PFILL(pfillb_15, pfillb, 0x15)
GEN_PFILL(pfillb_1f, pfillb, 0x1f)
GEN_PFILL(pfillb_01, pfillb, 0x01)
GEN_PFILL(pfillh_0a, pfillh, 0x0a)
GEN_PFILL(pfillh_10, pfillh, 0x10)
GEN_PFILL(pfillw_0f, pfillw, 0x0f)
GEN_PFILL(pfillw_1f, pfillw, 0x1f)
GEN_PFILL(pfilll_12, pfilll, 0x12)
GEN_PFILL(pfilll_1f, pfilll, 0x1f)

struct pfill_case {
    const char *name;
    void (*fn)(unsigned, uint64_t *, uint64_t *);
    unsigned sz;                /* element size in bytes */
    unsigned imm;
};

static const struct pfill_case pfill_cases[] = {
    { "pfillb 0x15", pfillb_15, 1, 0x15 },
    { "pfillb 0x1f", pfillb_1f, 1, 0x1f },
    { "pfillb 0x01", pfillb_01, 1, 0x01 },
    { "pfillh 0x0a", pfillh_0a, 2, 0x0a },
    { "pfillh 0x10", pfillh_10, 2, 0x10 },
    { "pfillw 0x0f", pfillw_0f, 4, 0x0f },
    { "pfillw 0x1f", pfillw_1f, 4, 0x1f },
    { "pfilll 0x12", pfilll_12, 8, 0x12 },
    { "pfilll 0x1f", pfilll_1f, 8, 0x1f },
};
#define NPFILL (sizeof pfill_cases / sizeof pfill_cases[0])

static u128 pfill_model(unsigned vec_size, unsigned sz, unsigned imm)
{
    unsigned n_dense_els = vec_size / sz;
    u128 elem_mask = ((u128)1 << sz) - 1;
    u128 res = 0;
    unsigned i;

    for (i = 0; i < n_dense_els; i++) {
        if ((imm >> (i % 16)) & 1) {
            res |= elem_mask << (i * sz);
        }
    }
    return res;
}

/* ------------------------------------------------------------------- pmask */

#define GEN_PMASK(name, insn)                                                 \
    static void name(uint64_t amount, uint64_t *rlo, uint64_t *rhi)           \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            #insn " p4, %[amt]\n\t"                                           \
            "pxtr %[lo], p4, 0\n\t"                                           \
            "pxtr %[hi], p4, 1\n\t"                                           \
            : [lo] "=&r"(*rlo), [hi] "=&r"(*rhi)                              \
            : [amt] "r"(amount)                                               \
            : "p4");                                                          \
    }

GEN_PMASK(pmaskb_r, pmaskb)
GEN_PMASK(pmaskh_r, pmaskh)
GEN_PMASK(pmaskw_r, pmaskw)
GEN_PMASK(pmaskl_r, pmaskl)
GEN_PMASK(pmaskcb_r, pmaskcb)
GEN_PMASK(pmaskch_r, pmaskch)
GEN_PMASK(pmaskcw_r, pmaskcw)
GEN_PMASK(pmaskcl_r, pmaskcl)

/* helper_pmask(): word i of a mask with the low `amount` bits set. */
static uint64_t pmask_word(uint64_t amount, unsigned i)
{
    uint64_t val;

    if ((uint64_t)i * 64 > amount) {
        return 0;
    }
    val = amount - (uint64_t)i * 64;
    if (val >= 64) {
        return ~(uint64_t)0;
    }
    return ((uint64_t)1 << val) - 1;
}

struct pmask_case {
    const char *name;
    void (*fn)(uint64_t, uint64_t *, uint64_t *);
    unsigned mult;
    int invert;
};

static const struct pmask_case pmask_cases[] = {
    { "pmaskb",  pmaskb_r,  1, 0 },
    { "pmaskh",  pmaskh_r,  2, 0 },
    { "pmaskw",  pmaskw_r,  4, 0 },
    { "pmaskl",  pmaskl_r,  8, 0 },
    { "pmaskcb", pmaskcb_r, 1, 1 },
    { "pmaskch", pmaskch_r, 2, 1 },
    { "pmaskcw", pmaskcw_r, 4, 1 },
    { "pmaskcl", pmaskcl_r, 8, 1 },
};
#define NPMASK (sizeof pmask_cases / sizeof pmask_cases[0])

/* --------------------------------------------------------------- pmov both */

/* vpmov: p4 = low 128 bits of v1 */
static void vpmov_from_vec(const void *src, uint64_t *rlo, uint64_t *rhi)
{
    __asm__ __volatile__(
        "vld  b1, p0, [%[src]]\n\t"
        "pmov p4, x1\n\t"
        "pxtr %[lo], p4, 0\n\t"
        "pxtr %[hi], p4, 1\n\t"
        : [lo] "=&r"(*rlo), [hi] "=&r"(*rhi)
        : [src] "r"(src)
        : "memory", "v1", "p4");
}

/* pvmov: v1 = p4 in element 0, every other element zeroed */
static void pvmov_to_vec(uint64_t lo, uint64_t hi, void *dst)
{
    __asm__ __volatile__(
        "pins p4, %[lo], 0\n\t"
        "pins p4, %[hi], 1\n\t"
        "pmov x1, p4\n\t"
        "vst  [%[dst]], p0, b1\n\t"
        : : [lo] "r"(lo), [hi] "r"(hi), [dst] "r"(dst)
        : "memory", "v1", "p4");
}

/* ---------------------------------------------------------------------- */

int main(void)
{
    static const uint64_t words[] = {
        0, 1, ~(uint64_t)0, 0x8000000000000000ULL, 0x0123456789abcdefULL,
        0xffffffffffffffffULL - 1,
    };
    const unsigned nw = sizeof words / sizeof words[0];
    unsigned i, j, k;
    uint64_t lo, hi;

    /*
     * padd/psub: the pairs deliberately include operands that carry (or
     * borrow) across the 64-bit boundary, which is the only thing the
     * add2/sub2 rewrite can get wrong that a single-word test would miss.
     */
    for (i = 0; i < nw; i++) {
        for (j = 0; j < nw; j++) {
            u128 a = ((u128)words[i] << 64) | words[j];
            u128 b = ((u128)words[j] << 64) | words[i];
            u128 e;

            padd_pp(words[j], words[i], words[i], words[j], &lo, &hi);
            e = a + b;
            check("padd", lo, hi, (uint64_t)e, (uint64_t)(e >> 64));

            psub_pp(words[j], words[i], words[i], words[j], &lo, &hi);
            e = a - b;
            check("psub", lo, hi, (uint64_t)e, (uint64_t)(e >> 64));
        }
    }

    /* padd immediate: sign extension of the 28-bit field is the risk. */
    {
        static void (*const fns[])(uint64_t, uint64_t, uint64_t *, uint64_t *) = {
            paddi_0, paddi_1, paddi_m1, paddi_max, paddi_min,
        };
        static const int32_t lits[] = { 0, 1, -1, 15, -16 };

        for (i = 0; i < nw; i++) {
            for (j = 0; j < nw; j++) {
                for (k = 0; k < sizeof lits / sizeof lits[0]; k++) {
                    u128 a = ((u128)words[i] << 64) | words[j];
                    u128 e = a + (u128)(__int128)lits[k];

                    fns[k](words[j], words[i], &lo, &hi);
                    check("padd imm", lo, hi, (uint64_t)e, (uint64_t)(e >> 64));
                }
            }
        }
    }

    /*
     * pmask: the amount is a register, so the whole interesting range is
     * reachable from a loop -- including amounts past the mask width, where
     * the inlined form has to reproduce the helper's saturation and its
     * "word entirely above the mask" case rather than shifting by >= 64.
     */
    for (i = 0; i < NPMASK; i++) {
        static const uint64_t amounts[] = {
            0, 1, 63, 64, 65, 127, 128, 129, 255, 256, 1000,
            0x7fffffffffffffffULL, ~(uint64_t)0,
        };
        const unsigned na = sizeof amounts / sizeof amounts[0];

        for (j = 0; j < na; j++) {
            uint64_t amount = amounts[j] * pmask_cases[i].mult;
            uint64_t elo = pmask_word(amount, 0);
            uint64_t ehi = pmask_word(amount, 1);

            if (pmask_cases[i].invert) {
                elo = ~elo;
                ehi = ~ehi;
            }
            pmask_cases[i].fn(amounts[j], &lo, &hi);
            check(pmask_cases[i].name, lo, hi, elo, ehi);
        }
    }

    /*
     * pfill: the value is folded at translate time from tr->ctx->vec_size, so
     * run each case at all three widths -- a fold that ignored the live width
     * would pass at VL=3 and fail below it.
     */
    for (i = 0; i < NPFILL; i++) {
        static const unsigned vls[] = { VL_1024, VL_512, VL_256 };
        static const unsigned sizes[] = { 128, 64, 32 };

        for (j = 0; j < 3; j++) {
            u128 e = pfill_model(sizes[j], pfill_cases[i].sz,
                                 pfill_cases[i].imm);

            pfill_cases[i].fn(vls[j], &lo, &hi);
            check(pfill_cases[i].name, lo, hi, (uint64_t)e, (uint64_t)(e >> 64));
        }
    }

    /* pmov VRF -> PRF, then PRF -> VRF, checking the tail is zeroed. */
    {
        _Alignas(128) uint64_t vec[16];
        _Alignas(128) uint64_t out[16];

        for (i = 0; i < 16; i++) {
            vec[i] = 0x1111111111111111ULL * (i + 1);
        }
        vpmov_from_vec(vec, &lo, &hi);
        check("pmov p,x", lo, hi, vec[0], vec[1]);

        memset(out, 0xAA, sizeof out);
        pvmov_to_vec(0xdeadbeefcafebabeULL, 0x0123456789abcdefULL, out);
        check("pmov x,p", out[0], out[1],
              0xdeadbeefcafebabeULL, 0x0123456789abcdefULL);
        for (i = 2; i < 16; i++) {
            checks++;
            if (out[i] != 0) {
                failures++;
                printf("FAIL pmov x,p tail word %u = %016" PRIx64 " (exp 0)\n",
                       i, out[i]);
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
