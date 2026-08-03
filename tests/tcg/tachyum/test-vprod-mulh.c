/*
 * Tachyum widening-multiply / pairwise-product sweep (issue #461 items 1b+2).
 *
 * vmulh/vmulhs, vmulx/vmulxs, vprod/vprods/vprodus, vsprod, and the
 * vpadd/vspadd accumulate families (X and _K forms) used to translate to
 * per-lane scalar IR with branch-based saturation; they are one unpredicated
 * helper call each now.  Everything here is checked against a C model, at
 * every element geometry and VL, with operands that exercise sign extension,
 * wraparound and both sides of every saturation limit.
 *
 * The saturation model transcribes the semantics the old IR emitters pinned
 * down, including the deliberately odd wiring: the plain vspadd/vsprod forms
 * read unsigned yet clamp at the *signed* maximum of the element (so does
 * every 32-bit clamp), while the vspadds forms read signed and clamp at the
 * element's unsigned maximum.  The 64-bit forms detect overflow with the
 * staged wrapping compare x >= limit - y, applied product-to-product and
 * then sum-to-accumulator -- lane grouping (a1+a2, a3+a4) per the #460 fix.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   vmulh  Bd, Pp, Ba, Bb        PROTO_BPBB   (h/w/l views likewise)
 *   vprod  Hd, Pp, Ba, Bb        PROTO_HPBB   (view pair picks the geometry)
 *   vpadd  Hd, Pp, Ba, Bb, Hx    PROTO_HPBBX  (accumulates Hx)
 *   vpadd  Hd, Pp, Ba, Bb        PROTO_HPBB   (_K form: accumulates Hd)
 * The predicate operand is decoded but not honoured by these families'
 * emulation (before and after the conversion), so only p0 is used here.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128
#define VL_MAX 3
#define FILL 0xA5

static unsigned char va[VBYTES], vb[VBYTES];
static unsigned char seed[VBYTES];     /* v0 pre-seed = _K accumulator */
static unsigned char acc[VBYTES];      /* v3 = X-operand accumulator */
static unsigned char out[VBYTES];

static int failures;

#define VCLOBBER "v0", "v1", "v2", "v3", "memory"
#define WIDTH_IN [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)

#define ASM_HEAD                                \
            "mts  uvcr, %[vl]\n\t"              \
            "vld  b0, p0, [%[seed]]\n\t"        \
            "vld  b1, p0, [%[va]]\n\t"          \
            "vld  b2, p0, [%[vb]]\n\t"          \
            "vld  b3, p0, [%[acc]]\n\t"
#define ASM_TAIL                                \
            "vst  [%[out]], p0, b0\n\t"         \
            "mts  uvcr, %[full]\n\t"
#define ASM_INS                                                         \
            : : [out] "r"(out), [va] "r"(va), [vb] "r"(vb),             \
                [seed] "r"(seed), [acc] "r"(acc), WIDTH_IN              \
            : VCLOBBER

/* op v0, p0, v1, v2 -- same or widening views, no accumulator. */
#define GEN_2SRC(op, sfx, dv, sv)                                       \
    static void op##_##sfx(int vl)                                      \
    {                                                                   \
        __asm__ __volatile__(ASM_HEAD                                   \
            #op " " dv "0, p0, " sv "1, " sv "2\n\t"                    \
            ASM_TAIL ASM_INS);                                          \
    }

/* op v0, p0, v1, v2, v3 -- accumulating the X operand. */
#define GEN_3SRC(op, sfx, dv, sv)                                       \
    static void op##_##sfx(int vl)                                      \
    {                                                                   \
        __asm__ __volatile__(ASM_HEAD                                   \
            #op " " dv "0, p0, " sv "1, " sv "2, " dv "3\n\t"           \
            ASM_TAIL ASM_INS);                                          \
    }

/* op v0, p0, v1, v2 (_K form) -- accumulating the destination. */
#define GEN_KSRC(op, sfx, dv, sv)                                       \
    static void op##_k_##sfx(int vl)                                    \
    {                                                                   \
        __asm__ __volatile__(ASM_HEAD                                   \
            #op " " dv "0, p0, " sv "1, " sv "2\n\t"                    \
            ASM_TAIL ASM_INS);                                          \
    }

#define GEN_MULH(op) \
    GEN_2SRC(op, b, "b", "b") GEN_2SRC(op, h, "h", "h") \
    GEN_2SRC(op, w, "w", "w") GEN_2SRC(op, l, "l", "l")
GEN_MULH(vmulh) GEN_MULH(vmulhs)

#define GEN_WIDE2(op) \
    GEN_2SRC(op, h_b, "h", "b") GEN_2SRC(op, w_h, "w", "h") \
    GEN_2SRC(op, l_w, "l", "w")
#define GEN_WIDE4(op) \
    GEN_2SRC(op, w_b, "w", "b") GEN_2SRC(op, l_h, "l", "h")
GEN_WIDE2(vmulx) GEN_WIDE2(vmulxs)
GEN_WIDE2(vprod) GEN_WIDE4(vprod)
GEN_WIDE2(vprods) GEN_WIDE4(vprods)
GEN_WIDE2(vprodus) GEN_WIDE4(vprodus)
GEN_WIDE2(vsprod)

#define GEN_ACC2(op) \
    GEN_3SRC(op, h_b, "h", "b") GEN_3SRC(op, w_h, "w", "h") \
    GEN_3SRC(op, l_w, "l", "w") \
    GEN_KSRC(op, h_b, "h", "b") GEN_KSRC(op, w_h, "w", "h") \
    GEN_KSRC(op, l_w, "l", "w")
#define GEN_ACC4(op) \
    GEN_3SRC(op, w_b, "w", "b") GEN_3SRC(op, l_h, "l", "h") \
    GEN_KSRC(op, w_b, "w", "b") GEN_KSRC(op, l_h, "l", "h")
GEN_ACC2(vpadd) GEN_ACC4(vpadd)
GEN_ACC2(vpadds) GEN_ACC4(vpadds)
GEN_ACC2(vpaddus) GEN_ACC4(vpaddus)
GEN_ACC2(vspadd) GEN_ACC4(vspadd)
GEN_ACC2(vspadds) GEN_ACC4(vspadds)
GEN_ACC2(vspaddus) GEN_ACC4(vspaddus)

/* ---- C model ---- */

enum kind { MULH, MULX, PROD, SPROD, PADD, SPADD };
enum sgn { UU, SS, US };            /* read signedness of (a, b) */
enum accsel { ACC_NONE, ACC_X, ACC_K };

/* sw-wide element at index idx, extended to 64 bits per its signedness. */
static uint64_t rd(const unsigned char *p, unsigned idx, unsigned sw, int sgn)
{
    uint64_t v = 0;

    for (unsigned k = 0; k < sw / 8; k++) {
        v |= (uint64_t)p[idx * sw / 8 + k] << (8 * k);
    }
    if (sgn && (v >> (sw - 1)) & 1 && sw < 64) {
        v |= ~(uint64_t)0 << sw;
    }
    return v;
}

static uint64_t rd_raw(const unsigned char *p, unsigned idx, unsigned ew)
{
    return rd(p, idx, ew, 0);
}

static void wr(unsigned char *p, unsigned idx, unsigned ew, uint64_t v)
{
    for (unsigned k = 0; k < ew / 8; k++) {
        p[idx * ew / 8 + k] = (unsigned char)(v >> (8 * k));
    }
}

/*
 * One output lane.  ew/sw in bits; n sub-elements per lane; limit != 0 for
 * the saturating kinds.  The 64-bit saturating forms use the staged wrapping
 * compares; everything narrower saturates on the exact int64 sum.
 */
static uint64_t model_lane(enum kind kind, enum sgn sgn, unsigned ew,
                           unsigned sw, unsigned i, uint64_t limit,
                           uint64_t c, int has_c)
{
    int sa = (sgn == SS), sb = (sgn != UU);
    unsigned n = ew / sw;

    if (kind == MULH) {
        /* Extend each operand to 128 bits per its own signedness. */
        uint64_t a = rd(va, i, ew, sa), b = rd(vb, i, ew, sb);
        unsigned __int128 ea = sa ? (unsigned __int128)(__int128)(int64_t)a
                                  : (unsigned __int128)a;
        unsigned __int128 eb = sb ? (unsigned __int128)(__int128)(int64_t)b
                                  : (unsigned __int128)b;
        return (uint64_t)((ea * eb) >> ew);
    }
    if (kind == MULX) {
        return rd(va, 2 * i, sw, sa) * rd(vb, 2 * i, sw, sb);
    }

    if (ew == 64 && (kind == SPROD || kind == SPADD)) {
        /* Staged overflow detection, in the emitters' lane grouping. */
        uint64_t p[4], s12, s34, s;

        for (unsigned k = 0; k < n; k++) {
            p[k] = rd(va, n * i + k, sw, sa) * rd(vb, n * i + k, sw, sb);
        }
        if (n == 2) {
            if ((int64_t)p[0] >= (int64_t)(p[1] - limit)) {
                return limit;
            }
            s = p[0] + p[1];
        } else {
            s12 = p[0] + p[1];
            s34 = p[2] + p[3];
            if ((int64_t)s12 >= (int64_t)(s34 - limit)) {
                return limit;
            }
            s = s12 + s34;
        }
        if (!has_c) {
            return s;
        }
        if ((int64_t)s >= (int64_t)(c - limit)) {
            return limit;
        }
        return s + c;
    }

    uint64_t s = has_c ? c : 0;

    for (unsigned k = 0; k < n; k++) {
        s += rd(va, n * i + k, sw, sa) * rd(vb, n * i + k, sw, sb);
    }
    if (kind == SPROD || kind == SPADD) {
        s = (int64_t)s < (int64_t)limit ? s : limit;
    }
    return s;
}

static void run_one(const char *label, int vl, void (*run)(int),
                    enum kind kind, enum sgn sgn, unsigned ew, unsigned sw,
                    uint64_t limit, enum accsel accsel)
{
    unsigned vbytes = 32u << (vl - 1);
    unsigned char want[VBYTES];

    memset(out, FILL, sizeof(out));
    run(vl);

    for (unsigned i = 0; i < vbytes / (ew / 8); i++) {
        uint64_t c = 0;

        if (accsel == ACC_X) {
            c = rd_raw(acc, i, ew);
        } else if (accsel == ACC_K) {
            c = rd_raw(seed, i, ew);
        }
        wr(want, i, ew,
           model_lane(kind, sgn, ew, sw, i, limit, c, accsel != ACC_NONE));
    }

    if (memcmp(out, want, vbytes)) {
        failures++;
        printf("FAIL [VL=%d] %s\n", vl, label);
        for (unsigned i = 0, shown = 0; i < vbytes && shown < 8; i++) {
            if (out[i] != want[i]) {
                printf("     [%4u] got %02x want %02x\n",
                       i, out[i], want[i]);
                shown++;
            }
        }
    }
}

#define I64MAX 0x7FFFFFFFFFFFFFFFULL
#define U64MAX 0xFFFFFFFFFFFFFFFFULL

int main(void)
{
    for (unsigned i = 0; i < VBYTES; i++) {
        /* Extremes early and often: saturation and sign edges must trip. */
        static const unsigned char spice[8] =
            { 0xFF, 0x80, 0x7F, 0x00, 0xFE, 0x81, 0x01, 0xC3 };
        va[i] = (i % 3) ? spice[i % 8] : (unsigned char)(i * 61 + 7);
        vb[i] = (i % 5) ? spice[(i + 3) % 8] : (unsigned char)(i * 23 + 11);
        seed[i] = (unsigned char)(0x90 + i);
        acc[i] = (i % 7) ? 0xFF : (unsigned char)(i * 13);
    }

    for (int vl = 1; vl <= VL_MAX; vl++) {
        run_one("vmulh.b", vl, vmulh_b, MULH, UU, 8, 8, 0, ACC_NONE);
        run_one("vmulh.h", vl, vmulh_h, MULH, UU, 16, 16, 0, ACC_NONE);
        run_one("vmulh.w", vl, vmulh_w, MULH, UU, 32, 32, 0, ACC_NONE);
        run_one("vmulh.l", vl, vmulh_l, MULH, UU, 64, 64, 0, ACC_NONE);
        run_one("vmulhs.b", vl, vmulhs_b, MULH, SS, 8, 8, 0, ACC_NONE);
        run_one("vmulhs.h", vl, vmulhs_h, MULH, SS, 16, 16, 0, ACC_NONE);
        run_one("vmulhs.w", vl, vmulhs_w, MULH, SS, 32, 32, 0, ACC_NONE);
        run_one("vmulhs.l", vl, vmulhs_l, MULH, SS, 64, 64, 0, ACC_NONE);

        run_one("vmulx h,b", vl, vmulx_h_b, MULX, UU, 16, 8, 0, ACC_NONE);
        run_one("vmulx w,h", vl, vmulx_w_h, MULX, UU, 32, 16, 0, ACC_NONE);
        run_one("vmulx l,w", vl, vmulx_l_w, MULX, UU, 64, 32, 0, ACC_NONE);
        run_one("vmulxs h,b", vl, vmulxs_h_b, MULX, SS, 16, 8, 0, ACC_NONE);
        run_one("vmulxs w,h", vl, vmulxs_w_h, MULX, SS, 32, 16, 0, ACC_NONE);
        run_one("vmulxs l,w", vl, vmulxs_l_w, MULX, SS, 64, 32, 0, ACC_NONE);

        run_one("vprod h,b", vl, vprod_h_b, PROD, UU, 16, 8, 0, ACC_NONE);
        run_one("vprod w,h", vl, vprod_w_h, PROD, UU, 32, 16, 0, ACC_NONE);
        run_one("vprod l,w", vl, vprod_l_w, PROD, UU, 64, 32, 0, ACC_NONE);
        run_one("vprod w,b", vl, vprod_w_b, PROD, UU, 32, 8, 0, ACC_NONE);
        run_one("vprod l,h", vl, vprod_l_h, PROD, UU, 64, 16, 0, ACC_NONE);
        run_one("vprods h,b", vl, vprods_h_b, PROD, SS, 16, 8, 0, ACC_NONE);
        run_one("vprods w,h", vl, vprods_w_h, PROD, SS, 32, 16, 0, ACC_NONE);
        run_one("vprods l,w", vl, vprods_l_w, PROD, SS, 64, 32, 0, ACC_NONE);
        run_one("vprods w,b", vl, vprods_w_b, PROD, SS, 32, 8, 0, ACC_NONE);
        run_one("vprods l,h", vl, vprods_l_h, PROD, SS, 64, 16, 0, ACC_NONE);
        run_one("vprodus h,b", vl, vprodus_h_b, PROD, US, 16, 8, 0, ACC_NONE);
        run_one("vprodus w,h", vl, vprodus_w_h, PROD, US, 32, 16, 0, ACC_NONE);
        run_one("vprodus l,w", vl, vprodus_l_w, PROD, US, 64, 32, 0, ACC_NONE);
        run_one("vprodus w,b", vl, vprodus_w_b, PROD, US, 32, 8, 0, ACC_NONE);
        run_one("vprodus l,h", vl, vprodus_l_h, PROD, US, 64, 16, 0, ACC_NONE);

        run_one("vsprod h,b", vl, vsprod_h_b, SPROD, UU, 16, 8, 0x7FFF, ACC_NONE);
        run_one("vsprod w,h", vl, vsprod_w_h, SPROD, UU, 32, 16, 0x7FFFFFFF, ACC_NONE);
        run_one("vsprod l,w", vl, vsprod_l_w, SPROD, UU, 64, 32, I64MAX, ACC_NONE);

#define RUN_ACC(op, OPK, OPS, dsfx, ew, sw, limit)                            \
        do {                                                                  \
            run_one(#op " " #dsfx, vl, op##_##dsfx,                           \
                    OPK, OPS, ew, sw, limit, ACC_X);                          \
            run_one(#op "_k " #dsfx, vl, op##_k_##dsfx,                       \
                    OPK, OPS, ew, sw, limit, ACC_K);                          \
        } while (0)

        RUN_ACC(vpadd, PADD, UU, h_b, 16, 8, 0);
        RUN_ACC(vpadd, PADD, UU, w_h, 32, 16, 0);
        RUN_ACC(vpadd, PADD, UU, l_w, 64, 32, 0);
        RUN_ACC(vpadd, PADD, UU, w_b, 32, 8, 0);
        RUN_ACC(vpadd, PADD, UU, l_h, 64, 16, 0);
        RUN_ACC(vpadds, PADD, SS, h_b, 16, 8, 0);
        RUN_ACC(vpadds, PADD, SS, w_h, 32, 16, 0);
        RUN_ACC(vpadds, PADD, SS, l_w, 64, 32, 0);
        RUN_ACC(vpadds, PADD, SS, w_b, 32, 8, 0);
        RUN_ACC(vpadds, PADD, SS, l_h, 64, 16, 0);
        RUN_ACC(vpaddus, PADD, US, h_b, 16, 8, 0);
        RUN_ACC(vpaddus, PADD, US, w_h, 32, 16, 0);
        RUN_ACC(vpaddus, PADD, US, l_w, 64, 32, 0);
        RUN_ACC(vpaddus, PADD, US, w_b, 32, 8, 0);
        RUN_ACC(vpaddus, PADD, US, l_h, 64, 16, 0);

        RUN_ACC(vspadd, SPADD, UU, h_b, 16, 8, 0x7FFF);
        RUN_ACC(vspadd, SPADD, UU, w_h, 32, 16, 0x7FFFFFFF);
        RUN_ACC(vspadd, SPADD, UU, l_w, 64, 32, I64MAX);
        RUN_ACC(vspadd, SPADD, UU, w_b, 32, 8, 0x7FFFFFFF);
        RUN_ACC(vspadd, SPADD, UU, l_h, 64, 16, I64MAX);
        RUN_ACC(vspadds, SPADD, SS, h_b, 16, 8, 0xFFFF);
        RUN_ACC(vspadds, SPADD, SS, w_h, 32, 16, 0x7FFFFFFF);
        RUN_ACC(vspadds, SPADD, SS, l_w, 64, 32, U64MAX);
        RUN_ACC(vspadds, SPADD, SS, w_b, 32, 8, 0xFFFFFFFF);
        RUN_ACC(vspadds, SPADD, SS, l_h, 64, 16, U64MAX);
        RUN_ACC(vspaddus, SPADD, US, h_b, 16, 8, 0xFFFF);
        RUN_ACC(vspaddus, SPADD, US, w_h, 32, 16, 0x7FFFFFFF);
        RUN_ACC(vspaddus, SPADD, US, l_w, 64, 32, U64MAX);
        RUN_ACC(vspaddus, SPADD, US, w_b, 32, 8, 0xFFFFFFFF);
        RUN_ACC(vspaddus, SPADD, US, l_h, 64, 16, U64MAX);
    }

    if (failures) {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
