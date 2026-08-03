/*
 * Tachyum scalar bit gather/scatter and bit-reverse.
 *
 * bgthr/bsctr are the PEXT/PDEP pair: bgthr collects the src1 bits selected by
 * the mask and packs them down to the low end, bsctr does the reverse, taking
 * src1's low bits and depositing them at the mask's set positions.  The x-form
 * of bsctr fills the unselected positions from a third operand instead of with
 * zero.  rbit reverses the bit order of the whole operand.
 *
 * None of the six bgthr/bsctr helpers was covered before.  They were declared
 * with an env operand they never used and no call flags at all, so every one of
 * them forced TCG to spill and reload every global around the call; issue #411
 * dropped the env and declared them TCG_CALL_NO_RWG_SE, which changes their
 * arity.  Nothing about that should be observable, which is exactly why it
 * wants a test: the models below are written from the ISA rule, not from the
 * helper bodies, so they also stand if the implementation is replaced by a
 * host PEXT/PDEP or by inline TCG.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   bgthr Zd, Wa, Wb        PROTO_Z_WW   -- 32-bit form, zero-extended result
 *   bgthr Rd, Ra, Rb        PROTO_R_RR   -- 64-bit form
 *   bsctr Zd, Wa, Wb, Wx    PROTO_ZWWxW  -- x-form, XIMM-prefixed
 *   rbit  Zd, Wa / Rd, Ra
 * gcc's %z / %w operand modifiers select those register views.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

static uint64_t bgthr_w(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("bgthr %z0, %w1, %w2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t bgthr_l(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("bgthr %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t bsctr_w(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("bsctr %z0, %w1, %w2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t bsctr_l(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("bsctr %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t bsctr_wx(uint64_t a, uint64_t b, uint64_t x)
{
    uint64_t r;
    __asm__("bsctr %z0, %w1, %w2, %w3" : "=r"(r) : "r"(a), "r"(b), "r"(x));
    return r;
}

static uint64_t bsctr_lx(uint64_t a, uint64_t b, uint64_t x)
{
    uint64_t r;
    __asm__("bsctr %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(x));
    return r;
}

static uint64_t rbit_w(uint64_t a)
{
    uint64_t r;
    __asm__("rbit %z0, %w1" : "=r"(r) : "r"(a));
    return r;
}

static uint64_t rbit_l(uint64_t a)
{
    uint64_t r;
    __asm__("rbit %0, %1" : "=r"(r) : "r"(a));
    return r;
}

/* The rules under test, over the low `bits` bits of the operands. */

static uint64_t bgthr_model(uint64_t a, uint64_t b, unsigned bits)
{
    uint64_t r = 0;
    unsigned j, k = 0;

    for (j = 0; j < bits; j++) {
        if ((b >> j) & 1) {
            r |= ((a >> j) & 1) << k++;
        }
    }
    return r;
}

static uint64_t bsctr_model(uint64_t a, uint64_t b, uint64_t x, unsigned bits)
{
    uint64_t r = 0;
    unsigned j, k = 0;

    for (j = 0; j < bits; j++) {
        if ((b >> j) & 1) {
            r |= ((a >> k++) & 1) << j;
        } else {
            r |= ((x >> j) & 1) << j;
        }
    }
    return r;
}

static uint64_t rbit_model(uint64_t a, unsigned bits)
{
    uint64_t r = 0;
    unsigned j;

    for (j = 0; j < bits; j++) {
        r |= ((a >> j) & 1) << (bits - 1 - j);
    }
    return r;
}

/*
 * Masks first: the mask operand drives the whole loop, so it is where an
 * off-by-one or an inverted sense shows up.  Empty and full mask are both
 * present -- an empty mask must produce 0 (or the fill operand, for the
 * x-form), and a full mask must be the identity.
 */
static const uint64_t vals[] = {
    0ULL,                       /* no bit selected */
    ~0ULL,                      /* every bit selected */
    0x5555555555555555ULL,      /* alternating, starts set */
    0xAAAAAAAAAAAAAAAAULL,      /* alternating, starts clear */
    0x00000000FFFFFFFFULL,      /* whole low half */
    0xFFFFFFFF00000000ULL,      /* nothing at all in the 32-bit form */
    0x0000000000000001ULL,      /* single bit, lowest */
    0x8000000000000000ULL,      /* single bit, highest */
    0x0000000080000000ULL,      /* single bit, top of the 32-bit form */
    0x0123456789ABCDEFULL,
    0xDEADBEEFCAFEBABEULL,
    0xF0F0F0F00F0F0F0FULL,
};
#define NVALS (sizeof vals / sizeof vals[0])

static unsigned long checks, failures;

static void check(const char *what, uint64_t a, uint64_t b, uint64_t x,
                  uint64_t got, uint64_t exp)
{
    checks++;
    if (got != exp) {
        failures++;
        printf("FAIL %-9s a=0x%016" PRIx64 " b=0x%016" PRIx64
               " x=0x%016" PRIx64 " : 0x%016" PRIx64
               " (exp 0x%016" PRIx64 ")\n", what, a, b, x, got, exp);
    }
}

int main(void)
{
    unsigned i, j, k;

    for (i = 0; i < NVALS; i++) {
        uint64_t a = vals[i];

        check("rbit.w", a, 0, 0, rbit_w(a), rbit_model(a, 32));
        check("rbit.l", a, 0, 0, rbit_l(a), rbit_model(a, 64));

        for (j = 0; j < NVALS; j++) {
            uint64_t b = vals[j];

            /*
             * The 32-bit forms read the w view of both operands and write the
             * zero-extended result, so the model runs over 32 bits.  Operands
             * whose only set bits are above bit 31 are in the table for this:
             * they must behave exactly like zero here.
             */
            check("bgthr.w", a, b, 0, bgthr_w(a, b), bgthr_model(a, b, 32));
            check("bgthr.l", a, b, 0, bgthr_l(a, b), bgthr_model(a, b, 64));
            check("bsctr.w", a, b, 0, bsctr_w(a, b), bsctr_model(a, b, 0, 32));
            check("bsctr.l", a, b, 0, bsctr_l(a, b), bsctr_model(a, b, 0, 64));

            /*
             * x-form: the fill operand only shows through at the positions the
             * mask leaves clear, so it is stepped against every (a, b) pair
             * rather than sampled once.
             */
            for (k = 0; k < NVALS; k++) {
                uint64_t x = vals[k];

                check("bsctr.wx", a, b, x, bsctr_wx(a, b, x),
                      bsctr_model(a, b, x, 32));
                check("bsctr.lx", a, b, x, bsctr_lx(a, b, x),
                      bsctr_model(a, b, x, 64));
            }
        }
    }

    if (failures) {
        printf("FAILED: %lu of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
