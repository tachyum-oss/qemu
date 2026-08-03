/*
 * Tachyum sum-of-absolute-differences test: vsad and vsada.
 *
 * Each 64-bit lane holds the sum of the absolute differences of its eight
 * byte pairs; vsada accumulates that into the low 24 bits of the destination
 * lane rather than replacing it.
 *
 * QEMU used to expand the unpredicated case as a sequence of twenty
 * whole-vector gvec calls through scratch registers in CPUTACHYUMState.  That
 * allocated three vector temps per 32-byte chunk per pass and never freed
 * them, which together with this target's ~289 TCG globals overran
 * TCG_MAX_TEMPS and left vsada_l_b untranslatable at any block size (issue
 * #421).  It is now a single gvec pass that keeps the whole computation in
 * registers, which also changes the order of the reduction: the even-byte and
 * odd-byte differences are summed before the four 16-bit partial sums of a
 * lane are folded together, where before each half was folded separately and
 * the two results added.  Nothing overflows either way -- eight byte
 * differences reach at most 2040 -- but the two orders have to be shown to
 * agree, which is what this test is for.
 *
 * The same operands run through p0 and through an all-true p7, so the new
 * gvec path and the untouched helper are checked against each other **inside
 * one binary**, and both against a C model.
 *
 * Operands are chosen so the absolute value is load-bearing in both
 * directions (a > b in some lanes, a < b in others) and so the accumulator
 * boundary is exercised: vsada's 24-bit field is seeded at 0, just below its
 * maximum, and past it, to pin down that the sum wraps within 24 bits rather
 * than saturating or carrying into the next lane.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vsad Ld, Pp, Ba, Bb    PROTO_LPBB
 * Vector registers are loaded/stored via the byte view (b<n>) with vld/vst.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */
#define NLANE  (VBYTES / 8)

/*
 * p7 is built with pins rather than pmask: the byte view has 128 elements and
 * so needs all 128 predicate bits, but 'pmask pN, 128' wraps to an empty mask
 * (imm8 % PLEN_BITS, issue #377) and 'pmask pN, 127' would leave element 127
 * inactive -- a mismatch that is the test's fault, not the target's.
 */
#define PINS_P7                                                               \
    "pins p7, %[ones], 0\n\t"                                                 \
    "pins p7, %[ones], 1\n\t"

/*
 * out = <insn> a, b, with *acc* preloaded into the destination.  vsad ignores
 * it; vsada accumulates onto it, so the same shape serves both and vsad's
 * indifference to the seed is itself checked.
 */
#define GEN_SAD(name, insn, pred, pins)                                       \
    static void name(void *out, const void *a, const void *b,                 \
                     const void *acc)                                         \
    {                                                                         \
        unsigned long ones = ~0UL;                                            \
                                                                              \
        __asm__ __volatile__(                                                 \
            pins                                                              \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[b]]\n\t"                                         \
            "vld  b0, p0, [%[acc]]\n\t"                                       \
            #insn " l0, " #pred ", b1, b2\n\t"                                \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [b] "r"(b), [acc] "r"(acc),       \
                [ones] "r"(ones)                                              \
            : "memory", "v0", "v1", "v2", "p7");                              \
    }

GEN_SAD(vsad_p0,   vsad,  p0, "")
GEN_SAD(vsad_p7,   vsad,  p7, PINS_P7)
GEN_SAD(vsada_p0,  vsada, p0, "")
GEN_SAD(vsada_p7,  vsada, p7, PINS_P7)

typedef void (*sad_fn)(void *, const void *, const void *, const void *);

static int failures;
static unsigned long checks;

static uint64_t lane_get(const uint8_t *p, unsigned i)
{
    uint64_t v;

    memcpy(&v, p + i * 8, 8);
    return v;
}

/* The rule under test. */
static uint64_t sad_model(const uint8_t *a, const uint8_t *b, unsigned lane)
{
    uint64_t sum = 0;

    for (unsigned i = 0; i < 8; i++) {
        int x = a[lane * 8 + i];
        int y = b[lane * 8 + i];

        sum += x > y ? x - y : y - x;
    }
    return sum;
}

static void run(const char *what, unsigned pat, sad_fn p0, sad_fn p7,
                int accumulate, const uint8_t *a, const uint8_t *b,
                const uint8_t *acc)
{
    _Alignas(128) uint8_t o0[VBYTES], o7[VBYTES];

    memset(o0, 0xAA, sizeof o0);
    memset(o7, 0x55, sizeof o7);
    p0(o0, a, b, acc);
    p7(o7, a, b, acc);

    for (unsigned k = 0; k < NLANE; k++) {
        uint64_t exp = sad_model(a, b, k);
        uint64_t g0 = lane_get(o0, k);
        uint64_t g7 = lane_get(o7, k);

        if (accumulate) {
            exp = (exp + lane_get(acc, k)) & 0xffffff;
        }
        checks++;
        if (g0 != exp || g7 != exp) {
            failures++;
            printf("FAIL %-6s pat %u lane %u : gvec %" PRIx64 " helper %"
                   PRIx64 " exp %" PRIx64 "\n", what, pat, k, g0, g7, exp);
            return;                     /* one report per vector */
        }
    }
}

int main(void)
{
    _Alignas(128) uint8_t a[VBYTES], b[VBYTES], acc[VBYTES];
    unsigned pat, k;

    /*
     * Six operand patterns: all-equal (every difference zero), the two
     * extremes in both orders (each lane sums to the maximum 2040), a
     * mixed case where a > b in some byte positions and a < b in others,
     * and two pseudorandom fills.
     */
    for (pat = 0; pat < 6; pat++) {
        for (k = 0; k < VBYTES; k++) {
            switch (pat) {
            case 0: a[k] = 0x5a;             b[k] = 0x5a;             break;
            case 1: a[k] = 0xff;             b[k] = 0x00;             break;
            case 2: a[k] = 0x00;             b[k] = 0xff;             break;
            case 3: a[k] = (k & 1) ? 0xf0 : 0x0f;
                    b[k] = (k & 1) ? 0x0f : 0xf0;                     break;
            case 4: a[k] = (uint8_t)(k * 7 + 3);
                    b[k] = (uint8_t)(k * 11 + 200);                   break;
            default:
                    a[k] = (uint8_t)(k * 31 + 17);
                    b[k] = (uint8_t)(k * 3 + 250);                    break;
            }
        }

        /* vsad ignores the destination; seed it with noise to prove that. */
        memset(acc, 0xC3, sizeof acc);
        run("vsad", pat, vsad_p0, vsad_p7, 0, a, b, acc);

        /*
         * vsada accumulates in a 24-bit field.  Seed it at zero, just below
         * the field's maximum, and at a value whose sum crosses it.
         */
        for (unsigned seed = 0; seed < 3; seed++) {
            static const uint64_t seeds[] = { 0, 0xfffff8, 0xfffffe };

            for (k = 0; k < NLANE; k++) {
                uint64_t v = seeds[seed];

                memcpy(acc + k * 8, &v, 8);
            }
            run("vsada", pat, vsada_p0, vsada_p7, 1, a, b, acc);
        }
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
