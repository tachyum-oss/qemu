/*
 * Tachyum predicate-reader test: the ops that *consume* a whole predicate
 * register -- peq/pne, patst/potst and the pbr family -- must look at the live
 * predicate only, i.e. at the ctx->vec_size bits that describe existing vector
 * bytes, and ignore the bits above the current UVCR.VL.
 *
 * Those bits are not hypothetical.  A predicate register keeps what it held
 * before, and the ops that write one write it register-wide, so after running
 * at VL 1024 and narrowing to VL 256 every predicate has 96 stale bits sitting
 * above its live width.  A reader that folds them in reports on lanes that do
 * not exist (issue #437).
 *
 * Each case therefore builds two predicates differing only above the live
 * width, and asks whether the readers can tell them apart.  They must not.
 * The expectations are computed here from a C model of the live-width
 * semantics; they were cross-checked against the reference simulator, which
 * agrees value for value.
 *
 * Operand syntax (from the binutils PROTO_ tables):
 *   pins  pD, Ra, imm3   PROTO_PRU3 -- write 64-bit word (imm*8)%16 of pD
 *   peq   Zd, pA, pB     PROTO_ZPP  -- also pne, patst, potst
 *   pbnez pA, target     PROTO_PT   -- also pbeqz
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

/* UVCR.VL encodings: 1 = 256b, 2 = 512b, 3 = 1024b. */
#define VL_256  1
#define VL_512  2
#define VL_1024 3

typedef unsigned __int128 u128;

static int failures;
static unsigned long checks;

static void check(const char *what, unsigned vl, uint64_t got, uint64_t exp)
{
    checks++;
    if (got != exp) {
        failures++;
        printf("FAIL %-16s VL=%u got %" PRIu64 " exp %" PRIu64 "\n",
               what, vl, got, exp);
    }
}

/*
 * predr[] is byte-granular -- one bit per vector byte -- so the live predicate
 * is vec_size bits wide: 32, 64 or 128 for the three vector widths.
 */
static unsigned live_bits(unsigned vl)
{
    return 32u << (vl - 1);
}

static u128 live(u128 v, unsigned vl)
{
    unsigned n = live_bits(vl);

    return n >= 128 ? v : v & ((((u128)1) << n) - 1);
}

/*
 * The readers, each run at UVCR.VL `vl` with the surrounding code back at full
 * width.  The predicates are written register-wide first, at full width, so
 * the bits above the live one are set before the op under test runs.
 */
#define GEN_READER(name, insn)                                                \
    static uint64_t name(unsigned vl, u128 a, u128 b)                         \
    {                                                                         \
        register uint64_t res __asm__("r5");                                  \
        uint64_t alo = (uint64_t)a, ahi = (uint64_t)(a >> 64);                \
        uint64_t blo = (uint64_t)b, bhi = (uint64_t)(b >> 64);                \
                                                                              \
        __asm__ __volatile__(                                                 \
            "pins  p2, %[alo], 0\n\t"                                         \
            "pins  p2, %[ahi], 1\n\t"                                         \
            "pins  p3, %[blo], 0\n\t"                                         \
            "pins  p3, %[bhi], 1\n\t"                                         \
            "mts   uvcr, %[vl]\n\t"                                           \
            #insn " z5, p2, p3\n\t"                                           \
            "mts   uvcr, %[full]\n\t"                                         \
            /*                                                                \
             * Early-clobber: the result lands in r5 before the trailing mts   \
             * reads %[full], so an input sharing that register would restore  \
             * UVCR.VL from the result instead -- and VL 0 is reserved, so     \
             * that faults rather than misbehaving quietly.                    \
             */                                                               \
            : "=&r"(res)                                                      \
            : [alo] "r"(alo), [ahi] "r"(ahi), [blo] "r"(blo), [bhi] "r"(bhi), \
              [vl] "r"((unsigned long)vl),                                    \
              [full] "r"((unsigned long)VL_1024)                              \
            : "p2", "p3");                                                    \
        return res;                                                           \
    }

GEN_READER(peq, peq)
GEN_READER(pne, pne)
GEN_READER(patst, patst)
GEN_READER(potst, potst)

/* pbnez pA: branch taken when the live predicate is non-zero. */
static uint64_t pbnez_taken(unsigned vl, u128 a)
{
    uint64_t alo = (uint64_t)a, ahi = (uint64_t)(a >> 64);

    __asm__ __volatile__(
        "pins p2, %[alo], 0\n\t"
        "pins p2, %[ahi], 1\n\t"
        "mts  uvcr, %[vl]\n\t"
        :
        : [alo] "r"(alo), [ahi] "r"(ahi), [vl] "r"((unsigned long)vl)
        : "p2");

    __asm__ goto("pbnez p2, %l[taken]\n\t" : : : : taken);

    __asm__ __volatile__("mts uvcr, %[full]\n\t"
                         : : [full] "r"((unsigned long)VL_1024));
    return 0;
taken:
    __asm__ __volatile__("mts uvcr, %[full]\n\t"
                         : : [full] "r"((unsigned long)VL_1024));
    return 1;
}

int main(void)
{
    /*
     * Pairs are (a, b) with the same live content at every VL under test and
     * different content above 32 bits, plus pairs that differ in the live bits
     * so a reader that answers "equal" unconditionally is caught too.
     */
    static const struct {
        const char *name;
        u128 a, b;
    } cases[] = {
        { "dead-only diff", 0x00000000000000ffULL,
                            (u128)0xffffffffffffffffULL << 64 |
                                0xffffffff000000ffULL },
        { "live diff",      0x00000000000000ffULL, 0x000000000000000fULL },
        { "equal",          0x0123456789abcdefULL, 0x0123456789abcdefULL },
        { "dead-only set",  0,
                            (u128)0xffffffffffffffffULL << 64 |
                                0xffffffff00000000ULL },
        /* Only the pbr family's operand carries the dead-only bits here. */
        { "dead-only in a", (u128)0xffffffffffffffffULL << 64 |
                                0xffffffff00000000ULL, 0 },
    };
    const unsigned vls[] = { VL_256, VL_512, VL_1024 };

    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        for (unsigned j = 0; j < sizeof vls / sizeof vls[0]; j++) {
            unsigned vl = vls[j];
            u128 a = live(cases[i].a, vl), b = live(cases[i].b, vl);

            check("peq", vl, peq(vl, cases[i].a, cases[i].b), a == b);
            check("pne", vl, pne(vl, cases[i].a, cases[i].b), a != b);
            /*
             * patst/potst return two bits: bit 0 says the op of the two
             * predicates is all-zero, bit 1 says the op of the complemented
             * first and the second is.
             */
            check("patst", vl, patst(vl, cases[i].a, cases[i].b),
                  (uint64_t)((((~a & b) & live(~(u128)0, vl)) == 0) << 1 |
                             ((a & b) == 0)));
            check("potst", vl, potst(vl, cases[i].a, cases[i].b),
                  (uint64_t)((((~a | b) & live(~(u128)0, vl)) == 0) << 1 |
                             (((a | b) & live(~(u128)0, vl)) == 0)));
            check("pbnez", vl, pbnez_taken(vl, cases[i].a), a != 0);
        }
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
