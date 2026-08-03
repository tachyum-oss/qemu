/*
 * Tachyum vector ops must operate on exactly the lanes that exist at the
 * current UVCR.VL -- issue #459.
 *
 * A vector register is stored at the compile-time maximum (VLEN 1024, 128
 * bytes) but only the low env->vec_size bytes exist at UVCR.VL < 3.  Helpers
 * that loop to the compile-time element count instead of the runtime one get
 * this wrong in two different ways, and this test pins both without needing a
 * per-op value model:
 *
 *   write side -- "tail preserved"
 *       Bytes at or above the current width must come back exactly as they
 *       were.  A predicated op used to compute into them (a zeroing `vadd w0,
 *       p1, ...` at VL=1 wrote real sums 96 bytes past the end of the vector),
 *       which the guest sees the moment it widens UVCR.VL again -- nothing
 *       clears the tail on a width change.
 *
 *   read side -- "tail independent"
 *       Live lanes must not depend on what is in the tail.  The lane-crossing
 *       ops indexed from the compile-time size, so at VL=1 `vshf` permuted the
 *       wrong elements and `vziph` took its "high half" from byte 64 of the
 *       storage rather than byte 16 of the vector -- wrong values in live
 *       lanes, not merely a dirty tail.
 *
 * Running the same op twice over identical live data but *different* tail
 * bytes catches the read side; comparing each run's tail against its own fill
 * catches the write side.  Neither check needs to know what the op computes,
 * so one table covers the whole family.
 *
 * Every expectation here was cross-checked against gdbsim
 * (tachyum-linux-gnu-run), which compiles one executor per UVCR.VL and so
 * cannot touch the tail at all -- it is the reference for what a narrow vector
 * width means.  Before the fix this test reported 19881 failures; after it,
 * none.
 *
 * gdbsim itself fails 836 of these checks, all of them on vnaesenc / vnaesencf
 * / vnaesdec / vnaesdecf.  That is a bug on its side, not a disagreement about
 * the rule: those four executors declare their scratch at the storage size
 * (SLEN_arr_uqi), fill only the current width, and then commit
 * sizeof(uqi_arr) -- so uninitialised stack lands in the register tail
 * (sim/tachyum/exec-core-vec-int.inc:4291).  The neighbouring vnaeskeyg and
 * vnaesimc use a 16-byte scratch per block and are clean.  Filed as
 * binutils-gdb#561; do not "fix" QEMU to match.
 *
 * Operand syntax comes from the binutils PROTO_ tables, same as
 * test-vint-pred.c.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128              /* widest vector: VLEN 1024 */
#define VL_MAX 3

/* UVCR.VL 1/2/3 = 256/512/1024 bits */
#define VL_BYTES(vl) (32u << ((vl) - 1))

static uint8_t old_in[VBYTES] __attribute__((aligned(128)));
static uint8_t a_in[VBYTES]   __attribute__((aligned(128)));
static uint8_t b_in[VBYTES]   __attribute__((aligned(128)));
static int32_t sign[VBYTES / 4] __attribute__((aligned(128)));
static uint8_t out[VBYTES]    __attribute__((aligned(128)));
static uint8_t pout[VBYTES]   __attribute__((aligned(128)));

static int failures;
static unsigned long checks;

/*
 * Sources and destination are loaded at the *full* width before narrowing, so
 * the tail starts from a known pattern; the predicate is then built at the
 * narrow width, the op runs, and the width goes back so the dump sees all 128
 * bytes.  The restore also keeps the compiler's own vector code (and any
 * vectorised libc routine) from ever running at a narrow width, which it was
 * not compiled for.
 */
#define VCLOBBER "v0", "v1", "v2", "v3", "v5", "p1", "r30", "memory"

#define PRELUDE                                 \
    "vld  b0, p0, [%[old]]\n\t"                 \
    "vld  b1, p0, [%[a]]\n\t"                   \
    "vld  b2, p0, [%[b]]\n\t"                   \
    "vld  b3, p0, [%[sign]]\n\t"                \
    "li   r30, 5\n\t"                           \
    "mts  uvcr, %[vl]\n\t"                      \
    "vltz p1, p0, w3\n\t"

#define EPILOGUE                                \
    "mts  uvcr, %[full]\n\t"                    \
    "vst  [%[out]], p0, b0\n\t"                 \
    "pmov x5, p1\n\t"                           \
    "vst  [%[pd]], p0, b5\n\t"

#define GEN_ONE(name, mode, pre, post)                                  \
    static void name##_##mode(int vl)                                   \
    {                                                                   \
        __asm__ __volatile__(PRELUDE                                    \
            pre #mode post "\n\t"                                       \
            EPILOGUE                                                    \
            : : [out] "r"(out), [pd] "r"(pout), [old] "r"(old_in),      \
                [a] "r"(a_in), [b] "r"(b_in), [sign] "r"(sign),         \
                [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)    \
            : VCLOBBER);                                                \
    }

#define GEN_OP(name, pre, post)                                         \
    GEN_ONE(name, p0, pre, post)                                        \
    GEN_ONE(name, p1, pre, post)                                        \
    GEN_ONE(name, m1, pre, post)                                        \
    GEN_ONE(name, m0, pre, post)

/* arithmetic / logic: exercises the predicated commit arms */
GEN_OP(vadd,    "vadd w0, ",   ", w1, w2")
GEN_OP(vaddb,   "vadd b0, ",   ", b1, b2")
GEN_OP(vaddh,   "vadd h0, ",   ", h1, h2")
GEN_OP(vaddl,   "vadd l0, ",   ", l1, l2")
GEN_OP(vabs,    "vabs w0, ",   ", w1")
GEN_OP(vshli,   "vshl w0, ",   ", w1, 5")
GEN_OP(vshlr,   "vshl w0, ",   ", w1, r30")
GEN_OP(vandm,   "vandm w0, ",  ", w1, 11")
GEN_OP(vmadd,   "vmadd w0, ",  ", w1, w2")
GEN_OP(vmadds,  "vmadds w0, ", ", w1, w2")
GEN_OP(vmaddu,  "vmaddu w0, ", ", w1, w2")
GEN_OP(vavg,    "vavg w0, ",   ", w1, w2")
GEN_OP(vrbit,   "vrbit w0, ",  ", w1")
GEN_OP(vconfl,  "vconfl w0, ", ", w1")
GEN_OP(vshler,  "vshle w0, ",  ", w1, r30")
GEN_OP(vshlei,  "vshle w0, ",  ", w1, 3")

/* lane-crossing: these read across the register, so the read side matters */
GEN_OP(vshf,    "vshf w0, ",   ", w1, w2")
GEN_OP(vshfb,   "vshf b0, ",   ", b1, b2")
GEN_OP(vshfh,   "vshf h0, ",   ", h1, h2")
GEN_OP(vshfl64, "vshf l0, ",   ", l1, l2")
GEN_OP(vshfl,   "vshfl w0, ",  ", w1, w2")
GEN_OP(vshfz,   "vshfz w0, ",  ", w1, w2")
GEN_OP(vshflz,  "vshflz w0, ", ", w1, w2")
GEN_OP(vshfq,   "vshfq w0, ",  ", w1, w2, 3")
GEN_OP(vzip,    "vzip w0, ",   ", w1, w2")
GEN_OP(vzipb,   "vzip b0, ",   ", b1, b2")
GEN_OP(vziph,   "vziph w0, ",  ", w1, w2")
GEN_OP(vziphb,  "vziph b0, ",  ", b1, b2")
GEN_OP(vzipl,   "vzipl w0, ",  ", w1, w2")
GEN_OP(vziplh,  "vziplh w0, ", ", w1, w2")
GEN_OP(vevn,    "vevn w0, ",   ", w1, w2")
GEN_OP(vevnl,   "vevnl w0, ",  ", w1, w2")
GEN_OP(vodd,    "vodd w0, ",   ", w1, w2")
GEN_OP(voddl,   "voddl w0, ",  ", w1, w2")
GEN_OP(vrev,    "vrev w0, ",   ", w1")
GEN_OP(vreve,   "vreve w0, ",  ", w1")
GEN_OP(vcmprs,  "vcmprs w0, ", ", w1")
GEN_OP(vxpnd,   "vxpnd w0, ",  ", w1")

/* width-changing: source and destination element sizes differ */
GEN_OP(vpck,    "vpck h0, ",   ", w1, w2")
GEN_OP(vpckl,   "vpckl h0, ",  ", w1, w2")
GEN_OP(vpcks,   "vpcks h0, ",  ", w1, w2")
GEN_OP(vunpk,   "vunpk w0, ",  ", h1")
GEN_OP(vunpkh,  "vunpkh w0, ", ", h1")
GEN_OP(vunpks,  "vunpks w0, ", ", h1")

/* predicate-producing compares: the result lands in p1, dumped via pmov */
GEN_ONE(vlt,  p0, "vlt p1, ",  ", w1, w2")
GEN_ONE(vltz, p0, "vltz p1, ", ", w1")

/*
 * The crypto helpers take no predicate, so they get their own generator.  Both
 * shapes are here: the single-block forms compute on the low 128 bits and clear
 * the rest of the vector (which must stop at the width, not at the storage),
 * and the wide vn* forms iterate 128-bit blocks (which must stop there too).
 */
#define GEN_NOPRED(name, insn)                                          \
    static void name(int vl)                                            \
    {                                                                   \
        __asm__ __volatile__(PRELUDE insn "\n\t" EPILOGUE               \
            : : [out] "r"(out), [pd] "r"(pout), [old] "r"(old_in),      \
                [a] "r"(a_in), [b] "r"(b_in), [sign] "r"(sign),         \
                [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)    \
            : VCLOBBER);                                                \
    }

GEN_NOPRED(vsha256m1,   "vsha256m1 w0, w1, w2")
GEN_NOPRED(vnsha256m1,  "vnsha256m1 w0, w1, w2")
GEN_NOPRED(vsha256m2,   "vsha256m2 w0, w1, w2")
GEN_NOPRED(vnsha256m2,  "vnsha256m2 w0, w1, w2")
GEN_NOPRED(vsha256r2,   "vsha256r2 w0, w1, w2, w3")
GEN_NOPRED(vnsha256r2,  "vnsha256r2 w0, w1, w2, w3")
GEN_NOPRED(vsha256r2h,  "vsha256r2h w0, w1, w2, w3")
GEN_NOPRED(vnsha256r2h, "vnsha256r2h w0, w1, w2, w3")
GEN_NOPRED(vaesenc,     "vaesenc b0, b1, b2")
GEN_NOPRED(vnaesenc,    "vnaesenc b0, b1, b2")
GEN_NOPRED(vaesencf,    "vaesencf b0, b1, b2")
GEN_NOPRED(vnaesencf,   "vnaesencf b0, b1, b2")
GEN_NOPRED(vaesdec,     "vaesdec b0, b1, b2")
GEN_NOPRED(vnaesdec,    "vnaesdec b0, b1, b2")
GEN_NOPRED(vaesdecf,    "vaesdecf b0, b1, b2")
GEN_NOPRED(vnaesdecf,   "vnaesdecf b0, b1, b2")
GEN_NOPRED(vaeskeyg,    "vaeskeyg b0, b1, 3")
GEN_NOPRED(vnaeskeyg,   "vnaeskeyg b0, b1, 3")
GEN_NOPRED(vaesimc,     "vaesimc b0, b1")
GEN_NOPRED(vnaesimc,    "vnaesimc b0, b1")

typedef void (*op_fn)(int);

static const struct op_case {
    const char *name;
    op_fn f[4];
} cases[] = {
#define C(n) { #n, { n##_p0, n##_p1, n##_m1, n##_m0 } }
    C(vadd), C(vaddb), C(vaddh), C(vaddl), C(vabs), C(vshli), C(vshlr),
    C(vandm), C(vmadd), C(vmadds), C(vmaddu), C(vavg), C(vrbit), C(vconfl),
    C(vshler), C(vshlei),
    C(vshf), C(vshfb), C(vshfh), C(vshfl64), C(vshfl), C(vshfz), C(vshflz),
    C(vshfq), C(vzip), C(vzipb), C(vziph), C(vziphb), C(vzipl), C(vziplh),
    C(vevn), C(vevnl), C(vodd), C(voddl), C(vrev), C(vreve), C(vcmprs),
    C(vxpnd),
    C(vpck), C(vpckl), C(vpcks), C(vunpk), C(vunpkh), C(vunpks),
#undef C
};
#define NCASES (sizeof cases / sizeof cases[0])

static const char *const mode_name[4] = { "p0", "p1", "m1", "m0" };

/* unpredicated ops: one function, no mode sweep */
static const struct nopred_case {
    const char *name;
    op_fn f;
} nopred_cases[] = {
#define C(n) { #n, n }
    C(vsha256m1), C(vnsha256m1), C(vsha256m2), C(vnsha256m2),
    C(vsha256r2), C(vnsha256r2), C(vsha256r2h), C(vnsha256r2h),
    C(vaesenc), C(vnaesenc), C(vaesencf), C(vnaesencf),
    C(vaesdec), C(vnaesdec), C(vaesdecf), C(vnaesdecf),
    C(vaeskeyg), C(vnaeskeyg), C(vaesimc), C(vnaesimc),
#undef C
};
#define NNOPRED (sizeof nopred_cases / sizeof nopred_cases[0])

/*
 * Live bytes are identical between the two runs of a case; only the bytes at
 * or above the current width differ, so anything an op does with the tail
 * shows up as a difference in the result's live region.
 */
static void seed(unsigned vecbytes, uint8_t tail)
{
    for (unsigned i = 0; i < VBYTES; i++) {
        int live = i < vecbytes;

        old_in[i] = live ? 0xC5 : tail;
        a_in[i]   = live ? (uint8_t)(0x10 + i) : tail;
        b_in[i]   = live ? (uint8_t)(0x80 - i) : tail;
    }
    for (unsigned i = 0; i < VBYTES / 4; i++) {
        int live = i * 4 < vecbytes;

        sign[i] = live ? ((i & 1) ? -1 : 1) : (tail & 0x80 ? -1 : 1);
    }
}

static void fail(const char *what, const char *op, const char *mode, int vl,
                 unsigned off, unsigned got, unsigned exp)
{
    if (failures++ < 20) {
        printf("FAIL %-18s %-8s %-2s VL=%d byte %3u: got %02x want %02x\n",
               what, op, mode, vl, off, got, exp);
    }
}

/* one op, one mode, one width: run twice and apply both invariants */
static void check_fn(const char *name, const char *mode, op_fn fn, int vl)
{
    unsigned vecbytes = VL_BYTES(vl);
    uint8_t run_a[VBYTES], run_b[VBYTES], pred_a[VBYTES], pred_b[VBYTES];

    seed(vecbytes, 0x00);
    fn(vl);
    memcpy(run_a, out, VBYTES);
    memcpy(pred_a, pout, VBYTES);

    seed(vecbytes, 0xA5);
    fn(vl);
    memcpy(run_b, out, VBYTES);
    memcpy(pred_b, pout, VBYTES);

    for (unsigned i = 0; i < VBYTES; i++) {
        checks++;
        if (i < vecbytes) {
            /* read side: a live lane may not depend on the tail */
            if (run_a[i] != run_b[i]) {
                fail("live-lane-vs-tail", name, mode, vl, i,
                     run_b[i], run_a[i]);
            }
        } else {
            /* write side: the tail is not ours to touch */
            if (run_a[i] != 0x00) {
                fail("tail-clobbered", name, mode, vl, i,
                     run_a[i], 0x00);
            }
            if (run_b[i] != 0xA5) {
                fail("tail-clobbered", name, mode, vl, i,
                     run_b[i], 0xA5);
            }
        }
    }

    /*
     * The predicate register gets the same treatment: it is byte-granular, so
     * the lanes that exist occupy the low vecbytes bits, i.e. vecbytes/8
     * bytes of the pmov'd image.
     */
    for (unsigned i = 0; i < vecbytes / 8; i++) {
        checks++;
        if (pred_a[i] != pred_b[i]) {
            fail("pred-vs-tail", name, mode, vl, i,
                 pred_b[i], pred_a[i]);
        }
    }
}

static void check_pred_op(const char *name, op_fn fn, int vl)
{
    unsigned vecbytes = VL_BYTES(vl);
    uint8_t pred_a[VBYTES], pred_b[VBYTES];

    seed(vecbytes, 0x00);
    fn(vl);
    memcpy(pred_a, pout, VBYTES);

    seed(vecbytes, 0xA5);
    fn(vl);
    memcpy(pred_b, pout, VBYTES);

    for (unsigned i = 0; i < vecbytes / 8; i++) {
        checks++;
        if (pred_a[i] != pred_b[i]) {
            fail("pred-vs-tail", name, "p0", vl, i, pred_b[i], pred_a[i]);
        }
    }
}

int main(void)
{
    for (int vl = 1; vl <= VL_MAX; vl++) {
        for (unsigned c = 0; c < NCASES; c++) {
            for (unsigned m = 0; m < 4; m++) {
                check_fn(cases[c].name, mode_name[m], cases[c].f[m], vl);
            }
        }
        for (unsigned c = 0; c < NNOPRED; c++) {
            check_fn(nopred_cases[c].name, "--", nopred_cases[c].f, vl);
        }
        check_pred_op("vlt", vlt_p0, vl);
        check_pred_op("vltz", vltz_p0, vl);
    }

    printf("%s: %lu checks, %d failures\n",
           failures ? "FAILED" : "ok", checks, failures);
    return failures != 0;
}
