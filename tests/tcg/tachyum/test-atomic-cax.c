/*
 * Tachyum compare-and-exchange (caxb/caxh/caxw/caxl) regression test.
 *
 * caxX is the odd one out in the UNIT_ATOMIC family: it takes two register
 * sources besides the address (PROTO_RRARX, not PROTO_RRAR like
 * aadd/asub/aor/axor/aand/xchg/amax/amin), and its two outcomes -- match
 * (store happens) vs mismatch (store is skipped) -- are two genuinely
 * different code paths in tachyum_insn_translate_atomic_change() /
 * tcg_gen_atomic_cmpxchg_tl(), not just different operands to the same path.
 * Neither test-atomic-minmax.c nor test-atomic-fetchop.c exercises this
 * instruction at all, so both outcomes, at all four widths, had zero
 * coverage before this file.
 *
 * ISA semantics (see the comment on tachyum_insn_translate_atomic_change()):
 *   caxX Rd, [Ra], Rb, Rx
 *     Rx = value expected in memory (compared against [Ra])
 *     Rb = new value to store if [Ra] == Rx
 *     Rd = previous memory value, zero-extended, returned unconditionally
 *          (the caller detects success by comparing Rd to Rx itself)
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define DEF_CAX(mnem)                                                        \
    static inline uint64_t do_##mnem(volatile void *addr, uint64_t newval,   \
                                      uint64_t expected)                     \
    {                                                                        \
        uint64_t old;                                                       \
        __asm__ __volatile__(#mnem " %0, [%1], %2, %3"                      \
                             : "=r"(old)                                    \
                             : "r"(addr), "r"(newval), "r"(expected)         \
                             : "memory");                                   \
        return old;                                                        \
    }

DEF_CAX(caxb) DEF_CAX(caxh) DEF_CAX(caxw) DEF_CAX(caxl)

typedef uint64_t (*cax_fn)(volatile void *, uint64_t, uint64_t);

struct testcase {
    const char *name;
    cax_fn      fn;
    int         width;
    uint64_t    init;      /* initial in-memory value (low `width` bytes) */
    uint64_t    newval;    /* Rb: value to store on a match */
    uint64_t    expected;  /* Rx: value compared against memory */
    uint64_t    exp_mem;   /* expected in-memory value afterwards */
    uint64_t    exp_old;   /* expected RD: old value, zero-extended, always */
};

/* Two cases per width sharing one INIT/NEW pair: MATCH compares against the
 * true current value (store happens), FAIL compares against a different
 * value (store must be skipped, memory stays at INIT either way the old
 * value returned is unconditionally INIT, zero-extended). */
#define CASES_FOR_WIDTH(W, BYTES, INIT, NEWVAL, MISMATCH, MASK)               \
    { "cax" #W "_match", do_cax##W, BYTES, (INIT), (NEWVAL), (INIT),          \
      (NEWVAL) & (MASK), (INIT) & (MASK) },                                  \
    { "cax" #W "_fail",  do_cax##W, BYTES, (INIT), (NEWVAL), (MISMATCH),      \
      (INIT) & (MASK),   (INIT) & (MASK) }

static const struct testcase cases[] = {
    CASES_FOR_WIDTH(b, 1, UINT64_C(0xC3), UINT64_C(0x5A), UINT64_C(0x00),
                     UINT64_C(0xFF)),
    CASES_FOR_WIDTH(h, 2, UINT64_C(0x89AB), UINT64_C(0x1234), UINT64_C(0x0000),
                     UINT64_C(0xFFFF)),
    CASES_FOR_WIDTH(w, 4, UINT64_C(0x89ABCDEF), UINT64_C(0x12345678),
                     UINT64_C(0x00000000), UINT64_C(0xFFFFFFFF)),
    CASES_FOR_WIDTH(l, 8, UINT64_C(0x0123456789ABCDEF),
                     UINT64_C(0xFEDCBA9876543210), UINT64_C(0), UINT64_MAX),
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
        memcpy(&slot, &tc->init, tc->width);

        uint64_t old = tc->fn(&slot, tc->newval, tc->expected);

        uint64_t got_mem = 0;
        memcpy(&got_mem, &slot, tc->width);

        uint64_t sentinel = UINT64_C(0xA5A5A5A5A5A5A5A5);
        uint64_t hi_got = 0, hi_exp = 0;
        int hi = 8 - tc->width;
        memcpy(&hi_got, (char *)&slot + tc->width, hi);
        memcpy(&hi_exp, (char *)&sentinel + tc->width, hi);

        int ok = (got_mem == tc->exp_mem) && (old == tc->exp_old) &&
                 (hi_got == hi_exp);

        printf("%-11s init=0x%016llx new=0x%016llx exp=0x%016llx : "
               "mem=0x%016llx (exp 0x%016llx) old=0x%016llx (exp 0x%016llx) %s\n",
               tc->name,
               (unsigned long long)tc->init, (unsigned long long)tc->newval,
               (unsigned long long)tc->expected,
               (unsigned long long)got_mem, (unsigned long long)tc->exp_mem,
               (unsigned long long)old, (unsigned long long)tc->exp_old,
               ok ? "PASS" : "FAIL");

        if (!ok) {
            failures++;
            if (hi_got != hi_exp) {
                printf("            !! wrong-width store: high bytes clobbered "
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
