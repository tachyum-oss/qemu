/*
 * Tachyum matrix-instruction vector-width gating test.
 *
 * The matrix instructions -- mld/mst and the mmadd family -- are defined only
 * for a 1024-bit vector.  Their row/column geometry and the register tiling
 * the mmadd helpers are written against are fixed at that width, so at a
 * narrower UVCR.VL they have no defined behaviour; QEMU used to run them
 * anyway, touching the full 1024 bits of the register (and, for mst, of guest
 * memory) regardless of the live width -- see issue #405.  The translator now
 * rejects them below VL=3 with V_GENERAL/F_ILL_OP, which reaches user mode as
 * SIGILL.
 *
 * Each case runs the instruction under test with the width change confined to
 * the asm block, because this program's compiler-generated vector code was
 * emitted against the compile-time (1024-bit) width and computes the wrong
 * thing at a narrower one.  The SIGILL handler restores the full width before
 * anything else, since the trapping instruction never reaches its own restore.
 *
 * Operand syntax (from the binutils PROTO_ tables):
 *   mst16 [Rb, Ra], Pp, Bd    PROTO_RRPB -- Rb base, Ra row stride, Bd source
 *   mmadd Fd, Fa, Fb          PROTO_MFFF_b3 -- the accumulating (k) form
 */

#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

/* UVCR.VL encodings: 1 = 256b, 2 = 512b, 3 = 1024b. */
#define VL_256  1
#define VL_512  2
#define VL_1024 3

/* Widest vector = 1024 bits; mst16 stores it as 8 rows of 16 bytes. */
#define VBYTES  128
#define ROW_SZ  16
#define POISON  0xAA

static sigjmp_buf jb;
static volatile sig_atomic_t caught;

static void sigill_handler(int sig)
{
    /*
     * Put the width back before any compiled code runs again -- including
     * siglongjmp() itself.  The faulting asm block never reached its own
     * restore.
     */
    __asm__ __volatile__("mts uvcr, %0" : : "r"((unsigned long)VL_1024));
    caught = 1;
    siglongjmp(jb, 1);
}

/* b0 <- src (at full width), then mst16 [dst, stride], p0, b0 at UVCR.VL = vl */
static void mst16_at_vl(unsigned vl, void *dst, const void *src)
{
    __asm__ __volatile__(
        "vld    b0, p0, [%[src]]\n\t"
        "mts    uvcr, %[vl]\n\t"
        "mst16  [%[dst], %[stride]], p0, b0\n\t"
        "mts    uvcr, %[full]\n\t"
        :
        : [dst] "r"(dst), [src] "r"(src), [stride] "r"((unsigned long)ROW_SZ),
          [vl] "r"((unsigned long)vl), [full] "r"((unsigned long)VL_1024)
        : "memory");
}

/* f0 += f1 * f2 with all three sourced from zeros[], at UVCR.VL = vl */
static void mmadd_at_vl(unsigned vl, void *out, const void *zeros)
{
    __asm__ __volatile__(
        "vld    b0, p0, [%[zero]]\n\t"
        "vld    b1, p0, [%[zero]]\n\t"
        "vld    b2, p0, [%[zero]]\n\t"
        "mts    uvcr, %[vl]\n\t"
        "mmadd  f0, f1, f2\n\t"
        "mts    uvcr, %[full]\n\t"
        "vst    [%[out]], p0, b0\n\t"
        :
        : [out] "r"(out), [zero] "r"(zeros),
          [vl] "r"((unsigned long)vl), [full] "r"((unsigned long)VL_1024)
        : "memory");
}

static int failures;

static void report(const char *what, int expect_sigill)
{
    int ok = (!!caught == !!expect_sigill);
    printf("%-22s : %-10s (expected %-10s) %s\n", what,
           caught ? "SIGILL" : "ran",
           expect_sigill ? "SIGILL" : "ran", ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

#define RUN(what, expect_sigill, stmt)      \
    do {                                    \
        caught = 0;                         \
        if (sigsetjmp(jb, 1) == 0) {        \
            stmt;                           \
        }                                   \
        report(what, expect_sigill);        \
    } while (0)

static void check_bytes(const char *what, const unsigned char *got,
                        const unsigned char *exp, size_t n)
{
    int ok = (memcmp(got, exp, n) == 0);
    printf("%-22s : %s\n", what, ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

int main(void)
{
    _Alignas(VBYTES) static unsigned char src[VBYTES];
    _Alignas(VBYTES) static unsigned char dst[VBYTES];
    _Alignas(VBYTES) static unsigned char zeros[VBYTES];
    _Alignas(VBYTES) static unsigned char out[VBYTES];
    unsigned char poisoned[VBYTES];

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = sigill_handler;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGILL, &sa, NULL) != 0) {
        perror("sigaction");
        return 2;
    }

    for (int i = 0; i < VBYTES; i++) {
        src[i] = (unsigned char)(i + 1);
    }
    memset(zeros, 0, sizeof zeros);
    memset(poisoned, POISON, sizeof poisoned);

    /* VL=3: mst16 is defined here -- it must run, and store the vector. */
    memset(dst, POISON, sizeof dst);
    RUN("mst16 VL=1024", 0, mst16_at_vl(VL_1024, dst, src));
    check_bytes("mst16 VL=1024 data", dst, src, VBYTES);

    /* VL<3: mst16 must fault before it writes anything. */
    memset(dst, POISON, sizeof dst);
    RUN("mst16 VL=512", 1, mst16_at_vl(VL_512, dst, src));
    check_bytes("mst16 VL=512 no write", dst, poisoned, VBYTES);

    memset(dst, POISON, sizeof dst);
    RUN("mst16 VL=256", 1, mst16_at_vl(VL_256, dst, src));
    check_bytes("mst16 VL=256 no write", dst, poisoned, VBYTES);

    /* Same gating for the matrix multiply-add. */
    memset(out, POISON, sizeof out);
    RUN("mmadd VL=1024", 0, mmadd_at_vl(VL_1024, out, zeros));
    check_bytes("mmadd VL=1024 data", out, zeros, VBYTES);

    RUN("mmadd VL=512", 1, mmadd_at_vl(VL_512, out, zeros));
    RUN("mmadd VL=256", 1, mmadd_at_vl(VL_256, out, zeros));

    if (failures) {
        printf("FAILED: %d case(s)\n", failures);
        return 1;
    }
    printf("OK\n");
    return 0;
}
