/*
 * Tachyum scalar set-if-AND family: saz/san (64-bit), saz4/san4 (W views),
 * their immediate forms, and the andc variant sann.
 *
 * These compute a boolean from a masked test -- rd = ((ra & rb) == 0) and
 * friends -- and are what the compiler emits for `!!(a & b)` shapes.  QEMU
 * expands them with TCG_COND_TSTEQ/TSTNE; this test pins the semantics
 * against a C model because the failure mode is nasty: a wrong condition
 * (e.g. plain EQ/NE, comparing a != b instead of testing a & b) still
 * produces a plausible 0/1, boots a kernel most of the way, and only breaks
 * code that consumes the boolean -- the 2026-08-01 regression showed up as
 * kernel string parsing walking off a page.  Direction matters twice here:
 * tcg_tst_eqne_cond() converts TST conds *to* EQ/NE, not the other way.
 *
 * Expectations come from a C model, so the binary is self-checking under any
 * qemu-tachyum.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

/* ---- register forms ---------------------------------------------------- */

static uint64_t saz_r(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("saz %z0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t san_r(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("san %z0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t saz4_r(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("saz %z0, %w1, %w2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t san4_r(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("san %z0, %w1, %w2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t sann_l(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("sann %z0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

static uint64_t sann_w(uint64_t a, uint64_t b)
{
    uint64_t r;
    __asm__("sann %z0, %w1, %w2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}

/* ---- immediate forms --------------------------------------------------- */

/* The immediate is an assembly-time literal, so each one needs its own
 * function; the I13 field is signed. */
#define IMM_FORMS(tag, lit)                                                 \
    static uint64_t sazi_##tag(uint64_t a)                                  \
    {                                                                       \
        uint64_t r;                                                         \
        __asm__("saz %z0, %1, " #lit : "=r"(r) : "r"(a));                   \
        return r;                                                           \
    }                                                                       \
    static uint64_t sani_##tag(uint64_t a)                                  \
    {                                                                       \
        uint64_t r;                                                         \
        __asm__("san %z0, %1, " #lit : "=r"(r) : "r"(a));                   \
        return r;                                                           \
    }                                                                       \
    static uint64_t saz4i_##tag(uint64_t a)                                 \
    {                                                                       \
        uint64_t r;                                                         \
        __asm__("saz %z0, %w1, " #lit : "=r"(r) : "r"(a));                  \
        return r;                                                           \
    }                                                                       \
    static uint64_t san4i_##tag(uint64_t a)                                 \
    {                                                                       \
        uint64_t r;                                                         \
        __asm__("san %z0, %w1, " #lit : "=r"(r) : "r"(a));                  \
        return r;                                                           \
    }

IMM_FORMS(1,    1)
IMM_FORMS(aaa,  0xaaa)
IMM_FORMS(m1,   -1)
IMM_FORMS(m8,   -8)

/* ---- C model ----------------------------------------------------------- */

static uint64_t m_saz(uint64_t a, uint64_t b)  { return (a & b) == 0; }
static uint64_t m_san(uint64_t a, uint64_t b)  { return (a & b) != 0; }
static uint64_t m_saz4(uint64_t a, uint64_t b) { return ((uint32_t)a & (uint32_t)b) == 0; }
static uint64_t m_san4(uint64_t a, uint64_t b) { return ((uint32_t)a & (uint32_t)b) != 0; }
static uint64_t m_sann_l(uint64_t a, uint64_t b) { return (a & ~b) != 0; }
static uint64_t m_sann_w(uint64_t a, uint64_t b) { return ((uint32_t)a & ~(uint32_t)b) != 0; }

static uint64_t m_sazi(uint64_t a, int64_t i)  { return (a & (uint64_t)i) == 0; }
static uint64_t m_sani(uint64_t a, int64_t i)  { return (a & (uint64_t)i) != 0; }
static uint64_t m_saz4i(uint64_t a, int64_t i) { return ((uint32_t)a & (uint32_t)i) == 0; }
static uint64_t m_san4i(uint64_t a, int64_t i) { return ((uint32_t)a & (uint32_t)i) != 0; }

/* ---- driver ------------------------------------------------------------ */

static int failures;

static void check(const char *what, uint64_t a, uint64_t b,
                  uint64_t got, uint64_t want)
{
    if (got != want) {
        printf("FAIL %s a=%016" PRIx64 " b=%016" PRIx64
               " got=%" PRIu64 " want=%" PRIu64 "\n", what, a, b, got, want);
        failures++;
    }
}

/*
 * The sweep deliberately includes: equal operands (a != b is false but
 * a & b != 0 -- the pair that distinguishes TSTNE from NE), disjoint bit
 * sets (a != b true but a & b == 0), values equal to the immediates used
 * above, and W-view pairs whose only overlap is in the top 32 bits.
 */
static const uint64_t vals[] = {
    0, 1, 2, 3, 0xaaa, 0x555, 0x80000000ull, 0xffffffffull,
    0x100000000ull, 0xaaaaaaaa55555555ull, 0x5555555555555555ull,
    0xaaaaaaaaaaaaaaaaull, 0x8000000000000000ull, 0xffffffffffffffffull,
    0xdeadbeef00000000ull, 0x00000000deadbeefull,
};

#define N (sizeof(vals) / sizeof(vals[0]))

int main(void)
{
    for (unsigned i = 0; i < N; i++) {
        uint64_t a = vals[i];

        for (unsigned j = 0; j < N; j++) {
            uint64_t b = vals[j];

            check("saz",  a, b, saz_r(a, b),  m_saz(a, b));
            check("san",  a, b, san_r(a, b),  m_san(a, b));
            check("saz4", a, b, saz4_r(a, b), m_saz4(a, b));
            check("san4", a, b, san4_r(a, b), m_san4(a, b));
            check("sann_l", a, b, sann_l(a, b), m_sann_l(a, b));
            check("sann_w", a, b, sann_w(a, b), m_sann_w(a, b));
        }

        check("sazi 1",     a, 1,     sazi_1(a),     m_sazi(a, 1));
        check("sani 1",     a, 1,     sani_1(a),     m_sani(a, 1));
        check("saz4i 1",    a, 1,     saz4i_1(a),    m_saz4i(a, 1));
        check("san4i 1",    a, 1,     san4i_1(a),    m_san4i(a, 1));
        check("sazi aaa",   a, 0xaaa, sazi_aaa(a),   m_sazi(a, 0xaaa));
        check("sani aaa",   a, 0xaaa, sani_aaa(a),   m_sani(a, 0xaaa));
        check("saz4i aaa",  a, 0xaaa, saz4i_aaa(a),  m_saz4i(a, 0xaaa));
        check("san4i aaa",  a, 0xaaa, san4i_aaa(a),  m_san4i(a, 0xaaa));
        check("sazi -1",    a, -1,    sazi_m1(a),    m_sazi(a, -1));
        check("sani -1",    a, -1,    sani_m1(a),    m_sani(a, -1));
        check("saz4i -1",   a, -1,    saz4i_m1(a),   m_saz4i(a, -1));
        check("san4i -1",   a, -1,    san4i_m1(a),   m_san4i(a, -1));
        check("sazi -8",    a, -8,    sazi_m8(a),    m_sazi(a, -8));
        check("sani -8",    a, -8,    sani_m8(a),    m_sani(a, -8));
        check("saz4i -8",   a, -8,    saz4i_m8(a),   m_saz4i(a, -8));
        check("san4i -8",   a, -8,    san4i_m8(a),   m_san4i(a, -8));
    }

    if (failures) {
        printf("FAILED: %d mismatches\n", failures);
        return 1;
    }
    printf("PASS\n");
    return 0;
}
