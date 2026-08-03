/*
 * Tachyum xv* vector-FP FMA/mul (abs-on-operand-B) instruction regression test.
 *
 * The xv* family are the abs-on-B variants of the vector-FP va* ops: each
 * applies fasb() (floating abs) to operand B before the multiply, so
 *
 *     xvamul  Fd = Fa * |Fb|
 *     xvamadd Fd = Fa * |Fb| + Fx
 *
 * (Note this differs from the *scalar* famadd, which abs-es its first multiply
 * operand -- see target/tachyum/fpu_helper.c helper_famadd_s.  The vector xv*
 * form abs-es operand B; that asymmetry is exactly what this test pins.)
 *
 * Self-checking against hard-coded expectations.  All operands are small
 * integer-valued floats/doubles, so every product and sum is exactly
 * representable in f32/f64 -- no rounding is involved and a bit-exact compare
 * is legitimate.  Several lanes are exercised (including negative A and B) so
 * the test also confirms the op is genuinely vectorised and that abs lands on
 * B, not A.  See issue #323 (seed for the in-tree tcg harness) / the xv* work.
 *
 * Register/operand syntax (from the binutils opcode PROTO_ tables):
 *   xvamul  Fd, Pp, Fa, Fb        PROTO_FPFF / DPDD  (f-view = f32, d-view = f64)
 *   xvamadd Fd, Pp, Fa, Fb, Fx    PROTO_FPFFX / DPDDX
 * Vector registers are loaded/stored via the byte view (b<n>) with vld/vst; the
 * predicate p0 is all-true at process start under qemu-user, so no pmask setup
 * is needed.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/*
 * Enough lanes to cover the widest vector (VLEN 1024 = 128 bytes = 32 f32 /
 * 16 f64 lanes); vld/vst move env->vec_size bytes, and unused lanes stay 0.
 */
#define FLANES 32
#define DLANES 16

/* xvamul.f : out[i] = a[i] * |b[i]|  (f32) */
static void xvamul_f(float *out, const float *a, const float *b)
{
    __asm__ __volatile__(
        "vld    b1, p0, [%1]\n\t"
        "vld    b2, p0, [%2]\n\t"
        "xvamul f0, p0, f1, f2\n\t"
        "vst    [%0], p0, b0\n\t"
        : : "r"(out), "r"(a), "r"(b) : "memory");
}

/* xvamul.d : out[i] = a[i] * |b[i]|  (f64) */
static void xvamul_d(double *out, const double *a, const double *b)
{
    __asm__ __volatile__(
        "vld    b1, p0, [%1]\n\t"
        "vld    b2, p0, [%2]\n\t"
        "xvamul d0, p0, d1, d2\n\t"
        "vst    [%0], p0, b0\n\t"
        : : "r"(out), "r"(a), "r"(b) : "memory");
}

/* xvamadd.f : out[i] = a[i] * |b[i]| + x[i]  (f32) */
static void xvamadd_f(float *out, const float *a, const float *b, const float *x)
{
    __asm__ __volatile__(
        "vld     b1, p0, [%1]\n\t"
        "vld     b2, p0, [%2]\n\t"
        "vld     b3, p0, [%3]\n\t"
        "xvamadd f0, p0, f1, f2, f3\n\t"
        "vst     [%0], p0, b0\n\t"
        : : "r"(out), "r"(a), "r"(b), "r"(x) : "memory");
}

/* xvamadd.d : out[i] = a[i] * |b[i]| + x[i]  (f64) */
static void xvamadd_d(double *out, const double *a, const double *b, const double *x)
{
    __asm__ __volatile__(
        "vld     b1, p0, [%1]\n\t"
        "vld     b2, p0, [%2]\n\t"
        "vld     b3, p0, [%3]\n\t"
        "xvamadd d0, p0, d1, d2, d3\n\t"
        "vst     [%0], p0, b0\n\t"
        : : "r"(out), "r"(a), "r"(b), "r"(x) : "memory");
}

static int failures;

static void check_f(const char *name, int lane, float got, float exp)
{
    int ok = (got == exp);
    printf("%-10s lane %-2d : %g (exp %g) %s\n",
           name, lane, (double)got, (double)exp, ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

static void check_d(const char *name, int lane, double got, double exp)
{
    int ok = (got == exp);
    printf("%-10s lane %-2d : %g (exp %g) %s\n",
           name, lane, got, exp, ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

int main(void)
{
    /* 128-byte aligned so a full-width vld/vst never crosses into adjacent
     * storage; a large enough footprint that any implemented vec_size fits. */
    _Alignas(128) float  fa[FLANES], fb[FLANES], fx[FLANES], fo[FLANES];
    _Alignas(128) double da[DLANES], db[DLANES], dx[DLANES], dout[DLANES];

    memset(fa, 0, sizeof fa); memset(fb, 0, sizeof fb);
    memset(fx, 0, sizeof fx); memset(fo, 0, sizeof fo);
    memset(da, 0, sizeof da); memset(db, 0, sizeof db);
    memset(dx, 0, sizeof dx); memset(dout, 0, sizeof dout);

    /*
     * f32 lanes -- deliberately mix signs of A and B so abs-on-B is the only
     * rule that reproduces every expected value:
     *   lane0:  2 * | -3| =  6
     *   lane1: -2 * | -2| = -4   (A stays negative -> abs is NOT on A)
     *   lane2:  1.5 * |4| =  6
     *   lane3: -3 * |  5| = -15
     */
    fa[0] =  2; fb[0] = -3;   /*  6 */
    fa[1] = -2; fb[1] = -2;   /* -4 */
    fa[2] =  1.5f; fb[2] = 4; /*  6 */
    fa[3] = -3; fb[3] = 5;    /* -15 */
    xvamul_f(fo, fa, fb);
    check_f("xvamul.f", 0, fo[0],  6);
    check_f("xvamul.f", 1, fo[1], -4);
    check_f("xvamul.f", 2, fo[2],  6);
    check_f("xvamul.f", 3, fo[3], -15);

    /* f64 lanes: 4*|-5|=20 ; -1*|-8|=-8 */
    da[0] =  4; db[0] = -5;   /* 20 */
    da[1] = -1; db[1] = -8;   /* -8 */
    xvamul_d(dout, da, db);
    check_d("xvamul.d", 0, dout[0], 20);
    check_d("xvamul.d", 1, dout[1], -8);

    /*
     * f32 FMA: out = A*|B| + X
     *   lane0:  2*|-3| + 5 = 11
     *   lane1:  3*| 2| - 4 =  2
     *   lane2: -2*|-3| + 1 = -5
     */
    memset(fo, 0, sizeof fo);
    fa[0] =  2; fb[0] = -3; fx[0] =  5;   /* 11 */
    fa[1] =  3; fb[1] =  2; fx[1] = -4;   /*  2 */
    fa[2] = -2; fb[2] = -3; fx[2] =  1;   /* -5 */
    fa[3] =  0; fb[3] =  0; fx[3] =  0;   /* clear lane3 leftovers */
    xvamadd_f(fo, fa, fb, fx);
    check_f("xvamadd.f", 0, fo[0], 11);
    check_f("xvamadd.f", 1, fo[1],  2);
    check_f("xvamadd.f", 2, fo[2], -5);

    /* f64 FMA: 2*|-3| + 5 = 11 */
    dx[0] = 5; da[0] = 2; db[0] = -3;
    da[1] = 0; db[1] = 0;  /* clear lane1 leftovers from xvamul.d */
    xvamadd_d(dout, da, db, dx);
    check_d("xvamadd.d", 0, dout[0], 11);

    if (failures) {
        printf("FAILED: %d case(s)\n", failures);
        return 1;
    }
    printf("OK\n");
    return 0;
}
