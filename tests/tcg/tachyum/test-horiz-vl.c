/*
 * Tachyum horizontal-reduction vector-width test.
 *
 * A reduction (hsum/hprod/hmin/hmax/... and their accumulating, widening and
 * FP variants) must fold exactly the lanes that exist at the current UVCR.VL.
 * QEMU's helpers used to loop to VRF_SZ<sz> -- the compile-time 1024-bit
 * register width -- so at VL < 3 they also folded the storage above the
 * architectural vector, which holds whatever a wider predecessor left there.
 * See issue #408.
 *
 * The source vector is loaded at full width and its high half is given values
 * that cannot be mistaken for the low half's answer, so a reduction that runs
 * narrow is a hard failure:
 *
 *   hsum  : high lanes are large, so folding them changes the sum
 *   hmaxs : low lanes are all negative and high lanes are 0, so folding them
 *           returns 0 -- the sharpest probe, since the tail need not even
 *           contain garbage for the bug to bite
 *
 * The predicated case adds the mask half of the same hazard: p7 is built
 * all-ones at VL=3, then used at VL=2.  Its high bits describe lanes that no
 * longer exist, and a fold bounded by the mask rather than by the lane count
 * reaches them.
 *
 * Each case confines the width change to its asm block: this program's
 * compiler-generated code was emitted against the compile-time (1024-bit)
 * width and computes the wrong thing at a narrower one.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   hsum  Rd, La, Pp      PROTO_RLP -- GPR destination, 64-bit lane view
 *   hsum  Rd, Wa, Pp      PROTO_RWP -- GPR destination, 32-bit lane view
 *   hmaxs Rd, La, Pp      PROTO_RLP
 * The GPR-destination ("_r") forms are used so the result needs no vst, which
 * would itself be width-dependent.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* UVCR.VL encodings: 1 = 256b (4 l-lanes), 2 = 512b (8), 3 = 1024b (16). */
#define VL_256  1
#define VL_512  2
#define VL_1024 3

#define LLANES  16                      /* 64-bit lanes at the widest vector */
#define WLANES  32                      /* 32-bit lanes at the widest vector */

/*
 * out = <op> over the live lanes of the vector at *src*, evaluated at UVCR.VL
 * = vl.  The load runs at the ambient (full) width so the tail lanes are
 * genuinely populated; only the reduction sees the narrowed width.
 */
#define GEN_REDUCE(name, insn, view)                                          \
    static uint64_t name(unsigned vl, const void *src)                        \
    {                                                                         \
        uint64_t out;                                                         \
        __asm__ __volatile__(                                                 \
            "vld    b1, p0, [%[src]]\n\t"                                     \
            "mts    uvcr, %[vl]\n\t"                                          \
            #insn " %[out], " #view "1, p0\n\t"                               \
            "mts    uvcr, %[full]\n\t"                                        \
            : [out] "=r"(out)                                                 \
            : [src] "r"(src), [vl] "r"((unsigned long)vl),                    \
              [full] "r"((unsigned long)VL_1024)                              \
            : "memory", "v1");                                                \
        return out;                                                           \
    }

GEN_REDUCE(hsum_l,  hsum,  l)
GEN_REDUCE(hsum_w,  hsum,  w)
GEN_REDUCE(hmaxs_l, hmaxs, l)

/*
 * Same, under an explicit predicate built all-ones at the *full* width before
 * the vector is narrowed.  127 rather than 128: 'pmask pN, 128' wraps to an
 * empty mask (imm8 % PLEN_BITS -- issue #377).  127 bits covers byte 120, the
 * predicate bit of the last 64-bit lane, so every lane is active.
 */
static uint64_t hsum_l_p7(unsigned vl, const void *src)
{
    uint64_t out;
    __asm__ __volatile__(
        "pmask  p7, 127\n\t"
        "vld    b1, p0, [%[src]]\n\t"
        "mts    uvcr, %[vl]\n\t"
        "hsum   %[out], l1, p7\n\t"
        "mts    uvcr, %[full]\n\t"
        : [out] "=r"(out)
        : [src] "r"(src), [vl] "r"((unsigned long)vl),
          [full] "r"((unsigned long)VL_1024)
        : "memory", "v1", "p7");
    return out;
}

/*
 * FP hmax, which is a different shape: the FP reductions fold via a recursive
 * binary tree whose element count is passed down as a parameter and halved at
 * each level, rather than a flat loop.  Its destination is a vector register,
 * so the result comes back through a vst -- issued after the width is
 * restored, since the store is itself width-dependent.
 */
static double hmax_d(unsigned vl, const void *src)
{
    _Alignas(128) double out[LLANES];

    memset(out, 0, sizeof out);
    __asm__ __volatile__(
        "vld    b1, p0, [%[src]]\n\t"
        "mts    uvcr, %[vl]\n\t"
        "hmax   d0, d1, p0\n\t"
        "mts    uvcr, %[full]\n\t"
        "vst    [%[out]], p0, b0\n\t"
        : : [out] "r"(out), [src] "r"(src), [vl] "r"((unsigned long)vl),
            [full] "r"((unsigned long)VL_1024)
        : "memory", "v0", "v1");
    return out[0];
}

static int failures;

static void check_d(const char *name, unsigned vl, double got, double exp)
{
    int ok = (got == exp);
    printf("%-10s VL=%u : %g (exp %g) %s\n",
           name, vl, got, exp, ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

static void check(const char *name, unsigned vl, uint64_t got, uint64_t exp)
{
    int ok = (got == exp);
    printf("%-10s VL=%u : 0x%016" PRIx64 " (exp 0x%016" PRIx64 ") %s\n",
           name, vl, got, exp, ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

int main(void)
{
    /* 128-byte aligned so the full-width vld never crosses into adjacent
     * storage. */
    _Alignas(128) uint64_t lsrc[LLANES];
    _Alignas(128) int64_t  nsrc[LLANES];
    _Alignas(128) uint32_t wsrc[WLANES];
    _Alignas(128) double   dsrc[LLANES];
    unsigned i;

    /*
     * 64-bit unsigned: lanes 0..3 sum to 10, 0..7 to 36, all 16 to 8036.
     * Every prefix sum is distinct, so each width has its own answer.
     */
    for (i = 0; i < 8; i++) {
        lsrc[i] = i + 1;                /* 1..8 */
    }
    for (i = 8; i < LLANES; i++) {
        lsrc[i] = 1000;
    }
    check("hsum.l", VL_1024, hsum_l(VL_1024, lsrc), 8036);
    check("hsum.l", VL_512,  hsum_l(VL_512,  lsrc), 36);
    check("hsum.l", VL_256,  hsum_l(VL_256,  lsrc), 10);

    /* Predicated by an all-ones mask built at the full width. */
    check("hsum.l/p7", VL_1024, hsum_l_p7(VL_1024, lsrc), 8036);
    check("hsum.l/p7", VL_512,  hsum_l_p7(VL_512,  lsrc), 36);
    check("hsum.l/p7", VL_256,  hsum_l_p7(VL_256,  lsrc), 10);

    /*
     * 64-bit signed max over all-negative low lanes with a zeroed tail: the
     * shape that makes the bug visible without any stale data at all.
     * lanes 0..3 max -9, lanes 0..7 max -2, all 16 max 0.
     */
    nsrc[0] = -50; nsrc[1] = -33; nsrc[2] = -77; nsrc[3] = -9;
    nsrc[4] = -1000; nsrc[5] = -4; nsrc[6] = -8; nsrc[7] = -2;
    for (i = 8; i < LLANES; i++) {
        nsrc[i] = 0;
    }
    check("hmaxs.l", VL_1024, hmaxs_l(VL_1024, nsrc), 0);
    check("hmaxs.l", VL_512,  hmaxs_l(VL_512,  nsrc), (uint64_t)-2);
    check("hmaxs.l", VL_256,  hmaxs_l(VL_256,  nsrc), (uint64_t)-9);

    /*
     * 32-bit lanes, so the lane count -- and thus the bound being tested --
     * differs from the 64-bit cases at the same width.  hsum_r_w writes the
     * low 32 bits of the sum, zero-extended.
     * lanes 0..7 sum to 36, 0..15 to 136, all 32 to 8136.
     */
    for (i = 0; i < 16; i++) {
        wsrc[i] = i + 1;                /* 1..16 */
    }
    for (i = 16; i < WLANES; i++) {
        wsrc[i] = 500;
    }
    check("hsum.w", VL_1024, hsum_w(VL_1024, wsrc), 8136);
    check("hsum.w", VL_512,  hsum_w(VL_512,  wsrc), 136);
    check("hsum.w", VL_256,  hsum_w(VL_256,  wsrc), 36);

    /*
     * FP hmax, same all-negative-with-zeroed-tail shape.  All values are small
     * integers, exactly representable in f64, so the compare is bit-exact.
     */
    for (i = 0; i < 8; i++) {
        dsrc[i] = (double)nsrc[i];
    }
    for (i = 8; i < LLANES; i++) {
        dsrc[i] = 0.0;
    }
    check_d("hmax.d", VL_1024, hmax_d(VL_1024, dsrc), 0.0);
    check_d("hmax.d", VL_512,  hmax_d(VL_512,  dsrc), -2.0);
    check_d("hmax.d", VL_256,  hmax_d(VL_256,  dsrc), -9.0);

    if (failures) {
        printf("FAILED: %d case(s)\n", failures);
        return 1;
    }
    printf("OK\n");
    return 0;
}
