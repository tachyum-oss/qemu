/*
 * Tachyum vclz/vctz/vcpo/vpar test (issue #461 item 1a).
 *
 * The bit-count vectors now reach their _mask_zero/_mask_merge helper for
 * *every* predicate, p0 included -- the p0 arm used to be a scalar per-lane
 * expansion.  is_elem_selected() answers true for p0 before consulting the
 * mask, so predicate register 0's (guest-writable) contents must never act as
 * a mask; that and the per-mode lane rules are what this pins, against a C
 * model, at every element size and VL:
 *
 *   p0   every lane computed
 *   pN   zeroing: inactive lanes -> 0
 *   mN   merging: inactive lanes keep the destination
 *   m0   element 0 computed, every other lane -> 0 (register-destination rule)
 *
 * Zero-valued elements ride along to pin the x == 0 answers (clz/ctz = the
 * element's width).
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   vclz  Bd, Pp, Bs     PROTO_BPB    (h/w/l views likewise; vctz/vcpo/vpar same)
 *   vltz  Pd, Pp, Bs     -- builds p1, one bit per byte, from sign[]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128
#define VL_MAX 3
#define FILL 0xA5

static unsigned char va[VBYTES];       /* source elements */
static unsigned char seed[VBYTES];     /* destination seed, for merge */
static signed char sign[VBYTES];       /* p1 pattern: bit j = sign[j] < 0 */
static unsigned char out[VBYTES];

static int failures;

#define VCLOBBER "v1", "v2", "v3", "p1", "memory"
#define WIDTH_IN [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)

/*
 * v2 is seeded (merge needs something to preserve), p1 is built from sign[],
 * then the op runs under `pred` and v2 is dumped through the byte view.
 */
#define GEN_OP(op, sfx, view, mode, pred)                               \
    static void op##_##sfx##_##mode(int vl)                             \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts  uvcr, %[vl]\n\t"                                      \
            "vld  b3, p0, [%[sign]]\n\t"                                \
            "vltz p1, p0, b3\n\t"                                       \
            "vld  b2, p0, [%[seed]]\n\t"                                \
            "vld  b1, p0, [%[va]]\n\t"                                  \
            #op " " view "2, " pred ", " view "1\n\t"                   \
            "vst  [%[out]], p0, b2\n\t"                                 \
            "mts  uvcr, %[full]\n\t"                                    \
            : : [out] "r"(out), [va] "r"(va), [seed] "r"(seed),         \
                [sign] "r"(sign), WIDTH_IN                              \
            : VCLOBBER);                                                \
    }

#define GEN_OP_MODES(op, sfx, view)     \
    GEN_OP(op, sfx, view, p0, "p0")     \
    GEN_OP(op, sfx, view, p1, "p1")     \
    GEN_OP(op, sfx, view, m1, "m1")     \
    GEN_OP(op, sfx, view, m0, "m0")

#define GEN_OP_ALL(op) \
    GEN_OP_MODES(op, b, "b") GEN_OP_MODES(op, h, "h") \
    GEN_OP_MODES(op, w, "w") GEN_OP_MODES(op, l, "l")

GEN_OP_ALL(vclz) GEN_OP_ALL(vctz) GEN_OP_ALL(vcpo) GEN_OP_ALL(vpar)

enum bc_op { CLZ, CTZ, CPO, PAR };
enum bc_mode { P0, P1, M1, M0 };

static uint64_t model_op(enum bc_op op, uint64_t x, unsigned bits)
{
    switch (op) {
    case CLZ: return x ? __builtin_clzll(x) - (64 - bits) : bits;
    case CTZ: return x ? __builtin_ctzll(x) : bits;
    case CPO: return __builtin_popcountll(x);
    case PAR: return __builtin_popcountll(x) & 1;
    }
    return 0;
}

static uint64_t read_le(const unsigned char *p, unsigned es)
{
    uint64_t v = 0;

    for (unsigned k = 0; k < es; k++) {
        v |= (uint64_t)p[k] << (8 * k);
    }
    return v;
}

static void write_le(unsigned char *p, uint64_t v, unsigned es)
{
    for (unsigned k = 0; k < es; k++) {
        p[k] = (unsigned char)(v >> (8 * k));
    }
}

static void run_one(const char *label, int vl, enum bc_op op, unsigned es,
                    enum bc_mode mode, void (*run)(int))
{
    unsigned vbytes = 32u << (vl - 1);
    unsigned char want[VBYTES];

    memset(out, FILL, sizeof(out));
    run(vl);

    for (unsigned i = 0; i < vbytes / es; i++) {
        int active;

        switch (mode) {
        case P0: active = 1; break;
        case M0: active = (i == 0); break;
        default: active = sign[i * es] < 0; break;
        }
        if (active) {
            write_le(want + i * es,
                     model_op(op, read_le(va + i * es, es), 8 * es), es);
        } else if (mode == M1) {
            memcpy(want + i * es, seed + i * es, es);
        } else {
            memset(want + i * es, 0, es);
        }
    }

    if (memcmp(out, want, vbytes)) {
        failures++;
        printf("FAIL [VL=%d] %s\n", vl, label);
        for (unsigned i = 0, shown = 0; i < vbytes && shown < 8; i++) {
            if (out[i] != want[i]) {
                printf("     [%4u] got %02x want %02x\n", i, out[i], want[i]);
                shown++;
            }
        }
    }
}

#define RUN_MODES(opc, OPC, sfx, es)                                     \
    do {                                                                 \
        run_one(#opc "." #sfx " p0", vl, OPC, es, P0, opc##_##sfx##_p0); \
        run_one(#opc "." #sfx " p1", vl, OPC, es, P1, opc##_##sfx##_p1); \
        run_one(#opc "." #sfx " m1", vl, OPC, es, M1, opc##_##sfx##_m1); \
        run_one(#opc "." #sfx " m0", vl, OPC, es, M0, opc##_##sfx##_m0); \
    } while (0)

int main(void)
{
    for (unsigned i = 0; i < VBYTES; i++) {
        /* A varied pattern with genuine zero elements up to the l view. */
        va[i] = (i % 24 < 8) ? 0 : (unsigned char)(i * 37 + 1);
        seed[i] = (unsigned char)(0xC0 + i);
        sign[i] = (i % 16 < 8) ? -1 : 0;
    }

    for (int vl = 1; vl <= VL_MAX; vl++) {
        RUN_MODES(vclz, CLZ, b, 1); RUN_MODES(vclz, CLZ, h, 2);
        RUN_MODES(vclz, CLZ, w, 4); RUN_MODES(vclz, CLZ, l, 8);
        RUN_MODES(vctz, CTZ, b, 1); RUN_MODES(vctz, CTZ, h, 2);
        RUN_MODES(vctz, CTZ, w, 4); RUN_MODES(vctz, CTZ, l, 8);
        RUN_MODES(vcpo, CPO, b, 1); RUN_MODES(vcpo, CPO, h, 2);
        RUN_MODES(vcpo, CPO, w, 4); RUN_MODES(vcpo, CPO, l, 8);
        RUN_MODES(vpar, PAR, b, 1); RUN_MODES(vpar, PAR, h, 2);
        RUN_MODES(vpar, PAR, w, 4); RUN_MODES(vpar, PAR, l, 8);
    }

    if (failures) {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
