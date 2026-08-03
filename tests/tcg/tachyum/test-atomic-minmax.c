/*
 * Tachyum atomic min/max (amax.. / amin..) instruction regression test.
 *
 * Self-checking against hard-coded ISA-correct expectations -- NOT differential
 * against t-run, which is known to disagree with the ISA on the RD return value
 * for signed min/max (t-run sign-extends; the ISA zero-extends).  See issue
 * #320 / #321.
 *
 * Covers the 16-case matrix {smax,smin,umax,umin} x {b,h,w,l}.  For every case
 * the in-memory initial value has only its sign bit set and the register
 * operand is 1, so the signed and unsigned results always differ -- this is
 * exactly the condition that exposed #320, where signed sub-word (b/h/w) min/max
 * was mis-lowered as unsigned.  It also pins the ISA rule that the old value
 * written to RD is zero-extended (not sign-extended) regardless of signedness.
 *
 * Each amax.. / amin.. is an atomic RMW: it reads `width` bytes at [Ra], computes
 * min/max against Rb (signed for the *s forms, unsigned otherwise), stores the
 * result back, and writes the (zero-extended) old value into Rd.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/*
 * One inline-asm wrapper per mnemonic.  The width is encoded in the mnemonic
 * itself, so the wrapper only differs by name; the sub-word footprint of the
 * memory access is fixed by the instruction, not by C types.
 *
 *   <mnem> Rd, [Ra], Rb     Rd = old value (zero-extended), [Ra] = min/max, Rb = operand
 */
#define DEF_ATOMIC(mnem)                                                       \
    static inline uint64_t do_##mnem(volatile void *addr, uint64_t val)        \
    {                                                                          \
        uint64_t old;                                                          \
        __asm__ __volatile__(#mnem " %0, [%1], %2"                             \
                             : "=r"(old)                                       \
                             : "r"(addr), "r"(val)                             \
                             : "memory");                                      \
        return old;                                                            \
    }

DEF_ATOMIC(amaxsb) DEF_ATOMIC(amaxsh) DEF_ATOMIC(amaxsw) DEF_ATOMIC(amaxsl)
DEF_ATOMIC(aminsb) DEF_ATOMIC(aminsh) DEF_ATOMIC(aminsw) DEF_ATOMIC(aminsl)
DEF_ATOMIC(amaxb)  DEF_ATOMIC(amaxh)  DEF_ATOMIC(amaxw)  DEF_ATOMIC(amaxl)
DEF_ATOMIC(aminb)  DEF_ATOMIC(aminh)  DEF_ATOMIC(aminw)  DEF_ATOMIC(aminl)

typedef uint64_t (*atomic_fn)(volatile void *, uint64_t);

struct testcase {
    const char *name;
    atomic_fn   fn;
    int         width;    /* bytes accessed: 1, 2, 4 or 8 */
    uint64_t    init;     /* initial in-memory value (low `width` bytes) */
    uint64_t    val;      /* register operand Rb */
    uint64_t    exp_mem;  /* expected in-memory value afterwards */
    uint64_t    exp_old;  /* expected RD: old value, zero-extended */
};

/*
 * Sign bit set in `init`, `val` == 1, so:
 *   signed max  -> 1              signed min  -> init (negative)
 *   unsigned max-> init (large)   unsigned min-> 1
 * The old value returned in RD is always the zero-extended `init`.
 */
#define CASES_FOR_WIDTH(W, BYTES, SIGNBIT)                                     \
    { "amaxs" #W, do_amaxs##W, BYTES, (SIGNBIT), 1, 1,        (SIGNBIT) },     \
    { "amins" #W, do_amins##W, BYTES, (SIGNBIT), 1, (SIGNBIT), (SIGNBIT) },    \
    { "amax"  #W, do_amax##W,  BYTES, (SIGNBIT), 1, (SIGNBIT), (SIGNBIT) },    \
    { "amin"  #W, do_amin##W,  BYTES, (SIGNBIT), 1, 1,        (SIGNBIT) }

static const struct testcase cases[] = {
    CASES_FOR_WIDTH(b, 1, UINT64_C(0x80)),
    CASES_FOR_WIDTH(h, 2, UINT64_C(0x8000)),
    CASES_FOR_WIDTH(w, 4, UINT64_C(0x80000000)),
    CASES_FOR_WIDTH(l, 8, UINT64_C(0x8000000000000000)),
};

#define NCASES ((int)(sizeof(cases) / sizeof(cases[0])))

int main(void)
{
    int failures = 0;

    for (int i = 0; i < NCASES; i++) {
        const struct testcase *tc = &cases[i];

        /* 8-byte, 8-aligned slot with a distinctive sentinel in the untouched
         * high bytes so we also catch a wrong-width store. */
        uint64_t slot = UINT64_C(0xA5A5A5A5A5A5A5A5);
        memcpy(&slot, &tc->init, tc->width);   /* little-endian: low bytes */

        uint64_t old = tc->fn(&slot, tc->val);

        uint64_t got_mem = 0;
        memcpy(&got_mem, &slot, tc->width);

        /* High bytes above `width` must be the untouched sentinel. */
        uint64_t sentinel = UINT64_C(0xA5A5A5A5A5A5A5A5);
        uint64_t hi_got = 0, hi_exp = 0;
        int hi = 8 - tc->width;
        memcpy(&hi_got, (char *)&slot + tc->width, hi);
        memcpy(&hi_exp, (char *)&sentinel + tc->width, hi);

        int ok = (got_mem == tc->exp_mem) && (old == tc->exp_old) &&
                 (hi_got == hi_exp);

        printf("%-8s init=0x%016llx val=0x%llx : mem=0x%016llx (exp 0x%016llx) "
               "old=0x%016llx (exp 0x%016llx) %s\n",
               tc->name,
               (unsigned long long)tc->init, (unsigned long long)tc->val,
               (unsigned long long)got_mem, (unsigned long long)tc->exp_mem,
               (unsigned long long)old, (unsigned long long)tc->exp_old,
               ok ? "PASS" : "FAIL");

        if (!ok) {
            failures++;
            if (hi_got != hi_exp) {
                printf("         !! wrong-width store: high bytes clobbered "
                       "(got 0x%016llx exp 0x%016llx)\n",
                       (unsigned long long)hi_got, (unsigned long long)hi_exp);
            }
        }
    }

    if (failures) {
        printf("FAILED: %d/%d cases\n", failures, NCASES);
        return 1;
    }
    printf("OK: %d/%d cases\n", NCASES, NCASES);
    return 0;
}
