/*
 * Tachyum atomic fetch-and-op (aadd/asub/aor/axor/aand/xchg) regression test.
 *
 * test-atomic-minmax.c already covers the {smax,smin,umax,umin} corner of the
 * UNIT_ATOMIC family across all four widths.  This test fills in the rest of
 * the fetch-and-op matrix: {aadd,asub,aor,axor,aand,xchg} x {b,h,w,l} -- 24
 * cases with no prior systematic coverage, so a translate.c bug specific to
 * (say) axorh's memop/width wiring had nothing pinning it.
 *
 * Each case picks operands with the top bit of the access width set, so a
 * missing zero-extend on the RD write (analogous to the ext32u-on-_W-write
 * bug class already fixed elsewhere in this port, issue #325) would surface
 * as a mismatched `old` value instead of silently passing.
 *
 * <mnem> Rd, [Ra], Rb   Rd = old value (zero-extended), [Ra] = op(old, Rb)
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define DEF_ATOMIC(mnem)                                                      \
    static inline uint64_t do_##mnem(volatile void *addr, uint64_t val)      \
    {                                                                        \
        uint64_t old;                                                       \
        __asm__ __volatile__(#mnem " %0, [%1], %2"                          \
                             : "=r"(old)                                    \
                             : "r"(addr), "r"(val)                          \
                             : "memory");                                   \
        return old;                                                        \
    }

DEF_ATOMIC(aaddb) DEF_ATOMIC(aaddh) DEF_ATOMIC(aaddw) DEF_ATOMIC(aaddl)
DEF_ATOMIC(asubb) DEF_ATOMIC(asubh) DEF_ATOMIC(asubw) DEF_ATOMIC(asubl)
DEF_ATOMIC(aorb)  DEF_ATOMIC(aorh)  DEF_ATOMIC(aorw)  DEF_ATOMIC(aorl)
DEF_ATOMIC(axorb) DEF_ATOMIC(axorh) DEF_ATOMIC(axorw) DEF_ATOMIC(axorl)
DEF_ATOMIC(aandb) DEF_ATOMIC(aandh) DEF_ATOMIC(aandw) DEF_ATOMIC(aandl)
DEF_ATOMIC(xchgb) DEF_ATOMIC(xchgh) DEF_ATOMIC(xchgw) DEF_ATOMIC(xchgl)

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

/* One block per width: INIT/VAL both have the width's top bit set so
 * add/sub wrap within the width, and or/xor/and exercise every bit. */
#define CASES_FOR_WIDTH(W, BYTES, INIT, VAL, MASK)                           \
    { "aadd" #W, do_aadd##W, BYTES, (INIT), (VAL),                          \
      ((INIT) + (VAL)) & (MASK), (INIT) & (MASK) },                         \
    { "asub" #W, do_asub##W, BYTES, (INIT), (VAL),                          \
      ((INIT) - (VAL)) & (MASK), (INIT) & (MASK) },                         \
    { "aor"  #W, do_aor##W,  BYTES, (INIT), (VAL),                          \
      ((INIT) | (VAL)) & (MASK), (INIT) & (MASK) },                         \
    { "axor" #W, do_axor##W, BYTES, (INIT), (VAL),                          \
      ((INIT) ^ (VAL)) & (MASK), (INIT) & (MASK) },                         \
    { "aand" #W, do_aand##W, BYTES, (INIT), (VAL),                          \
      ((INIT) & (VAL)) & (MASK), (INIT) & (MASK) },                         \
    { "xchg" #W, do_xchg##W, BYTES, (INIT), (VAL),                          \
      (VAL) & (MASK),           (INIT) & (MASK) }

static const struct testcase cases[] = {
    CASES_FOR_WIDTH(b, 1, UINT64_C(0xC3), UINT64_C(0x5A), UINT64_C(0xFF)),
    CASES_FOR_WIDTH(h, 2, UINT64_C(0x89AB), UINT64_C(0x1234), UINT64_C(0xFFFF)),
    CASES_FOR_WIDTH(w, 4, UINT64_C(0x89ABCDEF), UINT64_C(0x12345678),
                     UINT64_C(0xFFFFFFFF)),
    CASES_FOR_WIDTH(l, 8, UINT64_C(0x0123456789ABCDEF),
                     UINT64_C(0xFEDCBA9876543210), UINT64_MAX),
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

        uint64_t old = tc->fn(&slot, tc->val);

        uint64_t got_mem = 0;
        memcpy(&got_mem, &slot, tc->width);

        uint64_t sentinel = UINT64_C(0xA5A5A5A5A5A5A5A5);
        uint64_t hi_got = 0, hi_exp = 0;
        int hi = 8 - tc->width;
        memcpy(&hi_got, (char *)&slot + tc->width, hi);
        memcpy(&hi_exp, (char *)&sentinel + tc->width, hi);

        int ok = (got_mem == tc->exp_mem) && (old == tc->exp_old) &&
                 (hi_got == hi_exp);

        printf("%-6s init=0x%016llx val=0x%016llx : mem=0x%016llx (exp 0x%016llx) "
               "old=0x%016llx (exp 0x%016llx) %s\n",
               tc->name,
               (unsigned long long)tc->init, (unsigned long long)tc->val,
               (unsigned long long)got_mem, (unsigned long long)tc->exp_mem,
               (unsigned long long)old, (unsigned long long)tc->exp_old,
               ok ? "PASS" : "FAIL");

        if (!ok) {
            failures++;
            if (hi_got != hi_exp) {
                printf("       !! wrong-width store: high bytes clobbered "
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
