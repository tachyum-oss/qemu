/*
 * Tachyum scalar add/sub-with-carry family.
 *
 * addc/subc produce the sum, addco/subco produce only the carry-out; each has a
 * register and an immediate form, and addco/subco additionally have a NOCIN
 * form that drops the carry-in operand (issue #451).  QEMU now expands the
 * carry-in variants through tcg_gen_addcio_i64(), which lowers to a host
 * add-with-carry, so this test pins down the semantics that rewrite has to
 * preserve.
 *
 * The interesting failure modes:
 *
 *  - carry-in normalisation.  The ISA takes the carry-in as a W-view register
 *    but only bit 0 means anything.  tcg_gen_addcio_i64()'s host-carry lowering
 *    starts with `addco discard, ci, -1`, which sets the carry for *any*
 *    non-zero ci, while its no-adc fallback just adds ci to the sum -- so an
 *    unmasked carry-in would agree with the model on some hosts and not others.
 *    Every carry-in value below therefore carries junk above bit 0.
 *  - subtract borrow polarity.  subco's carry-out is an inverted borrow:
 *    a >= b with carry-in set, a > b without.  The NOCIN form is the
 *    carry-in-set case (no borrow in), which is the opposite default from
 *    addco's NOCIN.
 *  - the immediate operand slot differs by direction: `addc Rd, Ra, imm, Wx`
 *    puts the immediate second (the addend), `subc Rd, imm, Rb, Wx` puts it
 *    first (the minuend).  Getting these backwards is silent for symmetric
 *    operand pairs, so the pair table below is deliberately asymmetric.
 *
 * Expectations come from a C model of the same rules, so the binary is
 * self-checking under any qemu-tachyum.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

/* ---- register forms ---------------------------------------------------- */

static uint64_t addc_r(uint64_t a, uint64_t b, uint64_t c)
{
    uint64_t r;
    __asm__("addc %0, %1, %2, %w3" : "=r"(r) : "r"(a), "r"(b), "r"(c));
    return r;
}

static uint64_t subc_r(uint64_t a, uint64_t b, uint64_t c)
{
    uint64_t r;
    __asm__("subc %0, %1, %2, %w3" : "=r"(r) : "r"(a), "r"(b), "r"(c));
    return r;
}

static uint64_t addco_r(uint64_t a, uint64_t b, uint64_t c)
{
    uint64_t r;
    __asm__("addco %z0, %1, %2, %w3" : "=r"(r) : "r"(a), "r"(b), "r"(c));
    return r;
}

static uint64_t subco_r(uint64_t a, uint64_t b, uint64_t c)
{
    uint64_t r;
    __asm__("subco %z0, %1, %2, %w3" : "=r"(r) : "r"(a), "r"(b), "r"(c));
    return r;
}

static uint64_t addco_nocin_r(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("addco %z0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t subco_nocin_r(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("subco %z0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

/* ---- immediate forms --------------------------------------------------- */

/*
 * The immediate is an assembly-time literal, so each one needs its own
 * function.  addc/addco take it as the addend (operand 3), subc/subco as the
 * minuend (operand 2).
 */
#define IMM_FORMS(tag, lit)                                                   \
    static uint64_t addc_i_##tag(uint64_t a, uint64_t c)                      \
    {                                                                         \
        uint64_t r;                                                           \
        __asm__("addc %0, %1, " #lit ", %w2" : "=r"(r) : "r"(a), "r"(c));     \
        return r;                                                             \
    }                                                                         \
    static uint64_t subc_i_##tag(uint64_t b, uint64_t c)                      \
    {                                                                         \
        uint64_t r;                                                           \
        __asm__("subc %0, " #lit ", %1, %w2" : "=r"(r) : "r"(b), "r"(c));     \
        return r;                                                             \
    }                                                                         \
    static uint64_t addco_i_##tag(uint64_t a, uint64_t c)                     \
    {                                                                         \
        uint64_t r;                                                           \
        __asm__("addco %z0, %1, " #lit ", %w2" : "=r"(r) : "r"(a), "r"(c));   \
        return r;                                                             \
    }                                                                         \
    static uint64_t subco_i_##tag(uint64_t b, uint64_t c)                     \
    {                                                                         \
        uint64_t r;                                                           \
        __asm__("subco %z0, " #lit ", %1, %w2" : "=r"(r) : "r"(b), "r"(c));   \
        return r;                                                             \
    }                                                                         \
    static uint64_t addco_i_nocin_##tag(uint64_t a)                           \
    {                                                                         \
        uint64_t r;                                                           \
        __asm__("addco %z0, %1, " #lit : "=r"(r) : "r"(a));                   \
        return r;                                                             \
    }                                                                         \
    static uint64_t subco_i_nocin_##tag(uint64_t b)                           \
    {                                                                         \
        uint64_t r;                                                           \
        __asm__("subco %z0, " #lit ", %1" : "=r"(r) : "r"(b));                \
        return r;                                                             \
    }

/*
 * Zero, both signs, and the simm18 end points -- sign extension of the field
 * is what makes the negative literals interesting.
 */
IMM_FORMS(zero,  0)
IMM_FORMS(one,   1)
IMM_FORMS(mone, -1)
IMM_FORMS(pmax,  131071)
IMM_FORMS(nmin, -131072)

struct imm_case {
    const char *name;
    int64_t val;
    uint64_t (*addc)(uint64_t, uint64_t);
    uint64_t (*subc)(uint64_t, uint64_t);
    uint64_t (*addco)(uint64_t, uint64_t);
    uint64_t (*subco)(uint64_t, uint64_t);
    uint64_t (*addco_nocin)(uint64_t);
    uint64_t (*subco_nocin)(uint64_t);
};

#define IMM_ENT(tag, lit)                                                     \
    { #lit, (int64_t)(lit), addc_i_##tag, subc_i_##tag, addco_i_##tag,        \
      subco_i_##tag, addco_i_nocin_##tag, subco_i_nocin_##tag }

static const struct imm_case imms[] = {
    IMM_ENT(zero,  0),
    IMM_ENT(one,   1),
    IMM_ENT(mone, -1),
    IMM_ENT(pmax,  131071),
    IMM_ENT(nmin, -131072),
};
#define NIMM (sizeof imms / sizeof imms[0])

/* ---- the model --------------------------------------------------------- */

/* addc: a + b + (c & 1). */
static uint64_t m_addc(uint64_t a, uint64_t b, uint64_t c)
{
    return a + b + (c & 1);
}

/* subc: a - b - borrow, where the borrow is the *inverse* of the carry-in. */
static uint64_t m_subc(uint64_t a, uint64_t b, uint64_t c)
{
    return a - b - (1 - (c & 1));
}

/* addco: did a + b + (c & 1) carry out of bit 63? */
static uint64_t m_addco(uint64_t a, uint64_t b, uint64_t c)
{
    uint64_t ab = a + b;

    return (ab < a) || (ab + (c & 1)) < ab;
}

/* subco: carry-out is the inverted borrow of a - b - (1 - (c & 1)). */
static uint64_t m_subco(uint64_t a, uint64_t b, uint64_t c)
{
    return (c & 1) ? (a >= b) : (a > b);
}

/* ---- operands ---------------------------------------------------------- */

static const uint64_t vals[] = {
    0ULL,
    1ULL,
    2ULL,
    0x7FFFFFFFFFFFFFFFULL,
    0x8000000000000000ULL,
    0xFFFFFFFFFFFFFFFEULL,
    0xFFFFFFFFFFFFFFFFULL,
    0x00000000FFFFFFFFULL,
    0x0000000100000000ULL,
    0x0123456789ABCDEFULL,
};
#define NVAL (sizeof vals / sizeof vals[0])

/*
 * Carry-ins.  Every entry has junk above bit 0 so that a lowering which fails
 * to mask the carry-in down to {0,1} disagrees with the model somewhere.
 */
static const uint64_t cins[] = {
    0x0000000000000000ULL,      /* 0 */
    0x0000000000000001ULL,      /* 1 */
    0x00000000FFFFFFFEULL,      /* 0, with every other bit of the W view set */
    0x00000000FFFFFFFFULL,      /* 1, likewise */
    0xFFFFFFFF00000002ULL,      /* 0, junk above the W view too */
    0xDEADBEEF00000003ULL,      /* 1, likewise */
};
#define NCIN (sizeof cins / sizeof cins[0])

static unsigned long checks, failures;

static void check(const char *what, uint64_t got, uint64_t exp,
                  uint64_t a, uint64_t b, uint64_t c)
{
    checks++;
    if (got != exp) {
        failures++;
        printf("FAIL %-14s a=0x%016" PRIx64 " b=0x%016" PRIx64
               " cin=0x%016" PRIx64 " : 0x%016" PRIx64
               " (exp 0x%016" PRIx64 ")\n", what, a, b, c, got, exp);
    }
}

int main(void)
{
    unsigned i, j, k, n;

    for (i = 0; i < NVAL; i++) {
        for (j = 0; j < NVAL; j++) {
            uint64_t a = vals[i], b = vals[j];

            for (k = 0; k < NCIN; k++) {
                uint64_t c = cins[k];

                check("addc", addc_r(a, b, c), m_addc(a, b, c), a, b, c);
                check("subc", subc_r(a, b, c), m_subc(a, b, c), a, b, c);
                check("addco", addco_r(a, b, c), m_addco(a, b, c), a, b, c);
                check("subco", subco_r(a, b, c), m_subco(a, b, c), a, b, c);

                for (n = 0; n < NIMM; n++) {
                    const struct imm_case *ic = &imms[n];
                    uint64_t v = (uint64_t)ic->val;

                    /* addc/addco: immediate is the addend, `a` the register. */
                    check("addc.i", ic->addc(a, c), m_addc(a, v, c), a, v, c);
                    check("addco.i", ic->addco(a, c), m_addco(a, v, c),
                          a, v, c);
                    /* subc/subco: immediate is the minuend, `b` the reg. */
                    check("subc.i", ic->subc(b, c), m_subc(v, b, c), v, b, c);
                    check("subco.i", ic->subco(b, c), m_subco(v, b, c),
                          v, b, c);
                }
            }

            /*
             * NOCIN drops the carry-in operand, and the two directions take
             * *different* implicit values: addco assumes no carry in (0),
             * subco assumes no borrow in (carry 1).
             */
            check("addco.nocin", addco_nocin_r(a, b), m_addco(a, b, 0),
                  a, b, 0);
            check("subco.nocin", subco_nocin_r(a, b), m_subco(a, b, 1),
                  a, b, 1);

            for (n = 0; n < NIMM; n++) {
                const struct imm_case *ic = &imms[n];
                uint64_t v = (uint64_t)ic->val;

                check("addco.i.nocin", ic->addco_nocin(a), m_addco(a, v, 0),
                      a, v, 0);
                check("subco.i.nocin", ic->subco_nocin(b), m_subco(v, b, 1),
                      v, b, 1);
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
