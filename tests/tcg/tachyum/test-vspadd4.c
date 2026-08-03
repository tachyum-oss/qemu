/*
 * Tachyum 4-element saturating product-add, 8-bit to 32-bit shape:
 * vspadd/vspadds/vspaddus w, p, b, b[, w] (VSPADD4_1, VSPADD_K_W_B and
 * their S/US variants).
 *
 * Each 32-bit destination lane is the saturating sum of the four byte
 * products of its sub-lanes plus an accumulator lane:
 *
 *   d[i] = sat(a[4i]*b[4i] + a[4i+1]*b[4i+1] + a[4i+2]*b[4i+2]
 *              + a[4i+3]*b[4i+3] + c[i])
 *
 * QEMU's inline expansion of this shape multiplied lane 3 twice and never
 * multiplied lane 4 (a copy-pasted mul in GEN_FN_VSPADD_4E_E), computing
 * a1*b1 + a2*b2 + (a3*b3)*b3 + a4 + c instead (issue #460).  The operands
 * here keep every b byte away from 0 and 1, so both slips shift the result
 * and either alone fails the test.
 *
 * The 5-operand X encoding (separate accumulator register) and the
 * 4-operand K encoding (destination is the accumulator) go through the
 * same emitter; both are run over the same operands and checked against
 * the same model.
 *
 * Extension and saturation limit per mnemonic (from the translator):
 *   vspadd    a,b zero-extended,        limit 0x7FFFFFFF
 *   vspadds   a,b sign-extended,        limit 0xFFFFFFFF
 *   vspaddus  a zero-, b sign-extended, limit 0xFFFFFFFF
 * The accumulator lane is read zero-extended.  Saturation clamps when the
 * 64-bit sum reaches the limit; the clamp pattern drives the sum far past
 * it through the accumulator, where every mnemonic unambiguously
 * saturates.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   vspadd Wd, Pp, Ba, Bb, Wx    PROTO_WPBBX  (VSPADD4_1)
 *   vspadd Wd, Pp, Ba, Bb       PROTO_WPBB_b (VSPADD_K_W_B)
 * Vector registers are loaded/stored via the byte view (b<n>) with vld/vst.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128                      /* widest vector */
#define NLANE  (VBYTES / 4)             /* 32-bit destination lanes */

/* X form: accumulator in w3, destination left unseeded. */
#define GEN_X(name, insn)                                                     \
    static void name(void *out, const void *a, const void *b,                 \
                     const void *acc)                                         \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[b]]\n\t"                                         \
            "vld  b3, p0, [%[acc]]\n\t"                                       \
            #insn " w0, p0, b1, b2, w3\n\t"                                   \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [b] "r"(b), [acc] "r"(acc)        \
            : "memory", "v0", "v1", "v2", "v3");                              \
    }

/* K form: the destination register is the accumulator. */
#define GEN_K(name, insn)                                                     \
    static void name(void *out, const void *a, const void *b,                 \
                     const void *acc)                                         \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld  b1, p0, [%[a]]\n\t"                                         \
            "vld  b2, p0, [%[b]]\n\t"                                         \
            "vld  b0, p0, [%[acc]]\n\t"                                       \
            #insn " w0, p0, b1, b2\n\t"                                       \
            "vst  [%[out]], p0, b0\n\t"                                       \
            : : [out] "r"(out), [a] "r"(a), [b] "r"(b), [acc] "r"(acc)        \
            : "memory", "v0", "v1", "v2");                                    \
    }

GEN_X(vspadd_x,   vspadd)
GEN_K(vspadd_k,   vspadd)
GEN_X(vspadds_x,  vspadds)
GEN_K(vspadds_k,  vspadds)
GEN_X(vspaddus_x, vspaddus)
GEN_K(vspaddus_k, vspaddus)

typedef void (*padd_fn)(void *, const void *, const void *, const void *);

typedef struct {
    const char *name;
    padd_fn x, k;
    int sign_a, sign_b;
    int64_t limit;
} variant_t;

static const variant_t variants[] = {
    { "vspadd",   vspadd_x,   vspadd_k,   0, 0, 0x7FFFFFFF },
    { "vspadds",  vspadds_x,  vspadds_k,  1, 1, 0xFFFFFFFF },
    { "vspaddus", vspaddus_x, vspaddus_k, 0, 1, 0xFFFFFFFF },
};

static int failures;
static unsigned long checks;

static uint32_t lane_get(const uint8_t *p, unsigned i)
{
    uint32_t v;

    memcpy(&v, p + i * 4, 4);
    return v;
}

/* The rule under test. */
static uint32_t padd_model(const variant_t *v, const uint8_t *a,
                           const uint8_t *b, const uint32_t *c, unsigned lane)
{
    int64_t sum = c[lane];

    for (unsigned k = 0; k < 4; k++) {
        int64_t x = v->sign_a ? (int8_t)a[lane * 4 + k] : a[lane * 4 + k];
        int64_t y = v->sign_b ? (int8_t)b[lane * 4 + k] : b[lane * 4 + k];

        sum += x * y;
    }
    if (sum >= v->limit) {
        sum = v->limit;
    }
    return (uint32_t)sum;
}

static void run(const variant_t *v, unsigned pat, const uint8_t *a,
                const uint8_t *b, const uint32_t *c)
{
    _Alignas(128) uint8_t ox[VBYTES], ok[VBYTES];

    memset(ox, 0xAA, sizeof ox);
    memset(ok, 0x55, sizeof ok);
    v->x(ox, a, b, c);
    v->k(ok, a, b, c);

    for (unsigned lane = 0; lane < NLANE; lane++) {
        uint32_t exp = padd_model(v, a, b, c, lane);
        uint32_t gx = lane_get(ox, lane);
        uint32_t gk = lane_get(ok, lane);

        checks++;
        if (gx != exp || gk != exp) {
            failures++;
            printf("FAIL %-8s pat %u lane %u : X %08" PRIx32 " K %08" PRIx32
                   " exp %08" PRIx32 "\n", v->name, pat, lane, gx, gk, exp);
            return;                     /* one report per vector */
        }
    }
}

int main(void)
{
    _Alignas(128) uint8_t a[VBYTES], b[VBYTES];
    _Alignas(128) uint32_t c[NLANE];
    unsigned pat, k;

    /*
     * Four operand patterns: a small-value ramp (every product distinct,
     * no saturation), a mixed-sign fill (negative products for the
     * sign-extending mnemonics), a pseudorandom fill over the full byte
     * range, and a saturating case where the accumulator alone pushes the
     * sum past every limit.  The first three keep the correct sum well
     * below the limits so a wrong lane product can't hide behind the
     * clamp.
     */
    for (pat = 0; pat < 4; pat++) {
        for (k = 0; k < VBYTES; k++) {
            switch (pat) {
            case 0: a[k] = 2 + (k % 13);        b[k] = 3 + (k % 11);  break;
            case 1: a[k] = (uint8_t)(k * 7 - 100);
                    b[k] = (uint8_t)(k * 5 + 131);                    break;
            case 2: a[k] = (uint8_t)(k * 31 + 17);
                    b[k] = (uint8_t)(k * 43 + 202);                   break;
            default: a[k] = 0x7F;               b[k] = 0x7F;          break;
            }
        }
        /*
         * Patterns 1 and 2 can generate b bytes of 0 or 1, which would
         * mute one of the two slips; nudge those away.
         */
        for (k = 0; k < VBYTES; k++) {
            if (b[k] < 2) {
                b[k] += 2;
            }
        }
        for (k = 0; k < NLANE; k++) {
            c[k] = pat == 3 ? 0xFFFFFFF0 : k * 0x1010 + 5;
        }
        for (unsigned i = 0; i < sizeof(variants) / sizeof(variants[0]); i++) {
            run(&variants[i], pat, a, b, c);
        }
    }

    if (failures) {
        printf("FAILED: %d of %lu checks\n", failures, checks);
        return 1;
    }
    printf("OK: %lu checks\n", checks);
    return 0;
}
