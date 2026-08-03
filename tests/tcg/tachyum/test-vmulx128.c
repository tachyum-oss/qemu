/*
 * Tachyum vmulx16_8 / vmulxs16_8 (64x64 -> 128-bit widening multiply) test.
 *
 * These are the widest members of the vmulx family: each 128-bit destination
 * element holds the full product of one pair of 64-bit source elements, low
 * half first.  Like the narrower vmulx forms, only the *even* 64-bit source
 * sub-elements participate -- destination element i consumes A[2i] and B[2i],
 * and the odd sub-elements are ignored (this test poisons them to prove it).
 *
 * vmulx is unsigned, vmulxs signed.  QEMU used to compute both through the
 * same zero-extending helper, so vmulxs produced the unsigned high half
 * whenever an operand was negative -- issue #407.  The signed cases below all
 * have a high half that differs between the two interpretations, so a
 * regression is a hard failure rather than a coincidence.
 *
 * Expectations are computed here with __int128 / __uint128_t rather than
 * hard-coded, so the same source doubles as a readable statement of the rule.
 *
 * Register/operand syntax (from the binutils opcode PROTO_ tables):
 *   vmulx  Xd, Pp, La, Lb        PROTO_XPLL -- x-view = 128-bit elements,
 *   vmulxs Xd, Pp, La, Lb                      l-view = 64-bit elements
 * Vector registers are loaded/stored via the byte view (b<n>) with vld/vst;
 * p0 is all-true at process start under qemu-user, so no pmask setup needed.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/*
 * Enough 64-bit lanes for the widest vector (VLEN 1024 = 128 bytes = 16
 * lanes).  vld/vst move env->vec_size bytes, so only the first vec_size/8
 * lanes are meaningful; the checks below stay inside destination elements 0
 * and 1, which exist at every implemented width (the narrowest, VL=1, is 32
 * bytes = two 128-bit elements).
 */
#define LANES 16

/* out[0..1] = A[0] * B[0], out[2..3] = A[2] * B[2]  (unsigned) */
static void vmulx16_8(uint64_t *out, const uint64_t *a, const uint64_t *b)
{
    __asm__ __volatile__(
        "vld    b1, p0, [%1]\n\t"
        "vld    b2, p0, [%2]\n\t"
        "vmulx  x0, p0, l1, l2\n\t"
        "vst    [%0], p0, b0\n\t"
        : : "r"(out), "r"(a), "r"(b) : "memory");
}

/* Same, signed. */
static void vmulxs16_8(uint64_t *out, const uint64_t *a, const uint64_t *b)
{
    __asm__ __volatile__(
        "vld    b1, p0, [%1]\n\t"
        "vld    b2, p0, [%2]\n\t"
        "vmulxs x0, p0, l1, l2\n\t"
        "vst    [%0], p0, b0\n\t"
        : : "r"(out), "r"(a), "r"(b) : "memory");
}

static int failures;

static void check(const char *name, int elem, const char *half,
                  uint64_t got, uint64_t exp)
{
    int ok = (got == exp);
    printf("%-10s elem %d %s : 0x%016" PRIx64 " (exp 0x%016" PRIx64 ") %s\n",
           name, elem, half, got, exp, ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

/*
 * One case = two destination elements, so each call exercises the loop rather
 * than just its first iteration.  a1/b1 land in 64-bit lane 2, feeding
 * destination element 1.
 */
static void run_signed(int64_t a0, int64_t b0, int64_t a1, int64_t b1)
{
    _Alignas(128) uint64_t a[LANES], b[LANES], out[LANES];
    __int128 p0, p1;

    memset(a, 0, sizeof a);
    memset(b, 0, sizeof b);
    memset(out, 0, sizeof out);

    a[0] = (uint64_t)a0; b[0] = (uint64_t)b0;
    a[2] = (uint64_t)a1; b[2] = (uint64_t)b1;
    /* Odd sub-elements are not operands; poison them. */
    a[1] = a[3] = 0xDEADBEEFDEADBEEFULL;
    b[1] = b[3] = 0x0BADC0DE0BADC0DEULL;

    vmulxs16_8(out, a, b);

    p0 = (__int128)a0 * (__int128)b0;
    p1 = (__int128)a1 * (__int128)b1;
    check("vmulxs", 0, "lo", out[0], (uint64_t)p0);
    check("vmulxs", 0, "hi", out[1], (uint64_t)((__uint128_t)p0 >> 64));
    check("vmulxs", 1, "lo", out[2], (uint64_t)p1);
    check("vmulxs", 1, "hi", out[3], (uint64_t)((__uint128_t)p1 >> 64));
}

static void run_unsigned(uint64_t a0, uint64_t b0, uint64_t a1, uint64_t b1)
{
    _Alignas(128) uint64_t a[LANES], b[LANES], out[LANES];
    __uint128_t p0, p1;

    memset(a, 0, sizeof a);
    memset(b, 0, sizeof b);
    memset(out, 0, sizeof out);

    a[0] = a0; b[0] = b0;
    a[2] = a1; b[2] = b1;
    a[1] = a[3] = 0xDEADBEEFDEADBEEFULL;
    b[1] = b[3] = 0x0BADC0DE0BADC0DEULL;

    vmulx16_8(out, a, b);

    p0 = (__uint128_t)a0 * (__uint128_t)b0;
    p1 = (__uint128_t)a1 * (__uint128_t)b1;
    check("vmulx", 0, "lo", out[0], (uint64_t)p0);
    check("vmulx", 0, "hi", out[1], (uint64_t)(p0 >> 64));
    check("vmulx", 1, "lo", out[2], (uint64_t)p1);
    check("vmulx", 1, "hi", out[3], (uint64_t)(p1 >> 64));
}

int main(void)
{
    /*
     * Signed cases.  Every one has at least one negative operand, so the high
     * half is where the signed and unsigned products disagree:
     *   -1 * 2          -> hi = ~0 signed, hi = 1 unsigned
     *   -3 * -5         -> hi = 0  signed, hi = huge unsigned
     *   INT64_MIN squared and INT64_MIN * -1 pin the extremes.
     */
    run_signed(-1, 2, -3, -5);
    run_signed(INT64_MIN, INT64_MIN, INT64_MIN, -1);
    run_signed(-0x123456789ABCDEFLL, 0x7FFFFFFFFFFFFFFFLL, 1, -1);

    /* A positive pair: signed and unsigned agree, so this pins both paths. */
    run_signed(0x7FFFFFFFFFFFFFFFLL, 0x7FFFFFFFFFFFFFFFLL, 0, 12345);

    /*
     * Unsigned cases -- the same bit patterns must NOT be sign-extended here.
     * 0xFFFF...FF * 2 gives hi = 1 unsigned, hi = ~0 signed.
     */
    run_unsigned(UINT64_MAX, 2, UINT64_MAX, UINT64_MAX);
    run_unsigned(0x8000000000000000ULL, 0x8000000000000000ULL, 3, 5);

    if (failures) {
        printf("FAILED: %d case(s)\n", failures);
        return 1;
    }
    printf("OK\n");
    return 0;
}
