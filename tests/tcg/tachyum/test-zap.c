/*
 * Tachyum zap immediate-form exhaustive test.
 *
 * zap zeroes the bytes of its source selected by a mask: byte i is cleared
 * when bit i of the mask is set.  With an immediate mask the whole 64-bit byte
 * mask is known at translate time, so QEMU now emits a single tcg_gen_andi_i64
 * instead of calling helper_zap (issue #412, following target/alpha's
 * gen_zapnoti).  Only zap has an immediate encoding -- zapn is register-only
 * (PROTO_R_RW / PROTO_Z_WW), so there is no zapn immediate form to cover.
 *
 * The rewrite is a translate-time constant fold, so the interesting failure
 * mode is an off-by-one in the mask, an inverted sense, or a lost zero
 * extension on the _W form.  All 256 immediates are therefore exercised
 * against every source pattern, for both widths, rather than a sample: the
 * whole immediate space is only 256 values and a wrong bit position would
 * otherwise be easy to miss.
 *
 * Expectations come from a C model of the same rule, so the test is
 * self-checking; running the identical binary under a pre-change qemu-tachyum
 * (which takes the helper path) is what makes it a differential test.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   zap Rd, Ra, u8      PROTO_RRU8 -- 64-bit form  (zap_i_l)
 *   zap Zd, Wa, u8      PROTO_ZWU8 -- 32-bit form  (zap_i_w), result is the
 *                       zero-extended 32-bit value; note the destination must
 *                       be the z-view, "zap w,w,u8" has no prototype.
 * gcc's %z / %w operand modifiers select those register views.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

/*
 * One function per immediate: the mask is an assembly-time literal, so it
 * cannot come from a variable.  The hi/lo nibble pair is pasted into both the
 * function name and the literal, which keeps the table below in index order.
 */
#define ZAP_L(hi, lo)                                                         \
    static uint64_t zap_l_##hi##lo(uint64_t a)                                \
    {                                                                         \
        uint64_t r;                                                           \
        __asm__("zap %0, %1, 0x" #hi #lo : "=r"(r) : "r"(a));                 \
        return r;                                                             \
    }

#define ZAP_W(hi, lo)                                                         \
    static uint64_t zap_w_##hi##lo(uint64_t a)                                \
    {                                                                         \
        uint64_t r;                                                           \
        __asm__("zap %z0, %w1, 0x" #hi #lo : "=r"(r) : "r"(a));               \
        return r;                                                             \
    }

#define ZAP_L_ENT(hi, lo) zap_l_##hi##lo,
#define ZAP_W_ENT(hi, lo) zap_w_##hi##lo,

#define LO_NIBBLES(M, hi)                                                     \
    M(hi, 0) M(hi, 1) M(hi, 2) M(hi, 3) M(hi, 4) M(hi, 5) M(hi, 6) M(hi, 7)   \
    M(hi, 8) M(hi, 9) M(hi, a) M(hi, b) M(hi, c) M(hi, d) M(hi, e) M(hi, f)

#define ALL_IMM8(M)                                                           \
    LO_NIBBLES(M, 0) LO_NIBBLES(M, 1) LO_NIBBLES(M, 2) LO_NIBBLES(M, 3)       \
    LO_NIBBLES(M, 4) LO_NIBBLES(M, 5) LO_NIBBLES(M, 6) LO_NIBBLES(M, 7)       \
    LO_NIBBLES(M, 8) LO_NIBBLES(M, 9) LO_NIBBLES(M, a) LO_NIBBLES(M, b)       \
    LO_NIBBLES(M, c) LO_NIBBLES(M, d) LO_NIBBLES(M, e) LO_NIBBLES(M, f)

ALL_IMM8(ZAP_L)
ALL_IMM8(ZAP_W)

typedef uint64_t (*zap_fn)(uint64_t);

static const zap_fn zap_l_tab[256] = { ALL_IMM8(ZAP_L_ENT) };
static const zap_fn zap_w_tab[256] = { ALL_IMM8(ZAP_W_ENT) };

/* The rule under test: bit i of imm clears byte i. */
static uint64_t zap_model(uint64_t a, unsigned imm)
{
    uint64_t r = a;
    unsigned i;

    for (i = 0; i < 8; i++) {
        if ((imm >> i) & 1) {
            r &= ~(0xffull << (8 * i));
        }
    }
    return r;
}

static const uint64_t srcs[] = {
    0x0123456789ABCDEFULL,      /* every byte distinct */
    0xFFFFFFFFFFFFFFFFULL,      /* all ones -- a dropped byte is visible */
    0xDEADBEEFCAFEBABEULL,
    0x8000000000000080ULL,      /* only the extreme bytes set */
    0ULL,
};
#define NSRC (sizeof srcs / sizeof srcs[0])

int main(void)
{
    unsigned imm, s;
    unsigned long checks = 0, failures = 0;

    for (imm = 0; imm < 256; imm++) {
        for (s = 0; s < NSRC; s++) {
            uint64_t a = srcs[s];
            uint64_t got, exp;

            got = zap_l_tab[imm](a);
            exp = zap_model(a, imm);
            checks++;
            if (got != exp) {
                failures++;
                printf("FAIL zap.l  imm=0x%02x a=0x%016" PRIx64
                       " : 0x%016" PRIx64 " (exp 0x%016" PRIx64 ")\n",
                       imm, a, got, exp);
            }

            /*
             * The 32-bit form reads the low half and zero-extends the result,
             * so the model masks on both sides.  Immediate bits 4..7 select
             * bytes that are outside the 32-bit operand and must not affect
             * the answer -- covered here because every immediate runs.
             */
            got = zap_w_tab[imm](a);
            exp = zap_model(a & 0xffffffffULL, imm) & 0xffffffffULL;
            checks++;
            if (got != exp) {
                failures++;
                printf("FAIL zap.w  imm=0x%02x a=0x%016" PRIx64
                       " : 0x%016" PRIx64 " (exp 0x%016" PRIx64 ")\n",
                       imm, a, got, exp);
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
