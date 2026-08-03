/*
 * Tachyum vlde/vste unpredicated (p0) byte-swapped vector ld/st test
 * (issue #461 item 4).
 *
 * The p0 arms used to access one element at a time (MO_16/MO_32 guest
 * accesses, one TLB lookup each) and now go word at a time: MO_64 chunks with
 * the per-element byte swap done in register ops.  Chunking must not move
 * anything a guest can see, so this pins, at every VL and view:
 *
 *   bytes      vlde loads exactly the live vector with each element's bytes
 *              reversed; vste stores the same image.  Checked against a C
 *              byte-reversal model through a plain (little-endian) vst/vld of
 *              the register's byte view.
 *
 *   bases      the requirement on the base is the *element's* alignment.
 *              Element-aligned bases that are not 8-aligned (h at +2/+6, w at
 *              +4) must keep working -- a chunk demanding its own natural
 *              alignment would fault on them.  An element-misaligned base
 *              must still fault, before anything is written.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   vlde  Hd, Pp, [Ro]     PROTO_HPRO   (W/L views likewise)
 *   vste  [Ro], Pp, Hd     PROTO_ROPH
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128              /* widest vector: VLEN 1024 */
#define VL_MAX 3                /* UVCR.VL: 3 = 1024b, 2 = 512b, 1 = 256b */
#define MARGIN 64
#define FILL 0xA5

static _Alignas(64) unsigned char src[VBYTES + MARGIN];
static _Alignas(64) unsigned char dst[VBYTES + 2 * MARGIN];
static unsigned char want[VBYTES + 2 * MARGIN];

static int failures;

/* See test-vst-p0: the width change must not outlive the asm block. */
#define VCLOBBER "v0", "memory"
#define WIDTH_IN [vl] "r"((uint64_t)vl), [full] "r"((uint64_t)VL_MAX)

/* vlde from `from`, then dump the register bytes little-endian to `to`. */
#define GEN_VLDE(view)                                                  \
    static void vlde_##view(int vl, const void *from, void *to)         \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts  uvcr, %[vl]\n\t"                                      \
            "vlde " #view "0, p0, [%[from]]\n\t"                        \
            "vst  [%[to]], p0, b0\n\t"                                  \
            "mts  uvcr, %[full]\n\t"                                    \
            : : [from] "r"(from), [to] "r"(to), WIDTH_IN                \
            : VCLOBBER);                                                \
    }

/* Load the register bytes little-endian from `from`, vste to `to`. */
#define GEN_VSTE(view)                                                  \
    static void vste_##view(int vl, const void *from, void *to)         \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts  uvcr, %[vl]\n\t"                                      \
            "vld  b0, p0, [%[from]]\n\t"                                \
            "vste [%[to]], p0, " #view "0\n\t"                          \
            "mts  uvcr, %[full]\n\t"                                    \
            : : [from] "r"(from), [to] "r"(to), WIDTH_IN                \
            : VCLOBBER);                                                \
    }

GEN_VLDE(h) GEN_VLDE(w) GEN_VLDE(l)
GEN_VSTE(h) GEN_VSTE(w) GEN_VSTE(l)

typedef void ldst_fn(int vl, const void *from, void *to);

/* Per-element byte reversal of n bytes -- its own inverse. */
static void swap_model(unsigned char *out, const unsigned char *in,
                       unsigned n, unsigned es)
{
    for (unsigned e = 0; e < n / es; e++) {
        for (unsigned k = 0; k < es; k++) {
            out[e * es + k] = in[e * es + (es - 1 - k)];
        }
    }
}

static void check(const char *what, int vl, long off,
                  const unsigned char *got, const unsigned char *expected,
                  unsigned n)
{
    if (!memcmp(got, expected, n)) {
        return;
    }
    failures++;
    printf("FAIL [VL=%d +%ld] %s\n", vl, off, what);
    for (unsigned i = 0, shown = 0; i < n && shown < 8; i++) {
        if (got[i] != expected[i]) {
            printf("     [%4u] got %02x want %02x\n", i, got[i], expected[i]);
            shown++;
        }
    }
}

static void check_vlde(const char *what, ldst_fn *fn, int vl, unsigned es,
                       long off)
{
    unsigned vb = 32u << (vl - 1);

    memset(dst, FILL, sizeof(dst));
    fn(vl, src + off, dst + MARGIN);

    /* Register bytes = element-reversed source; the vst dump appends the
     * untouched lanes above the live width, which stay whatever they were --
     * only compare the live vb bytes and the FILL fences around them. */
    memset(want, FILL, sizeof(want));
    swap_model(want + MARGIN, src + off, vb, es);
    check(what, vl, off, dst, want, MARGIN + vb);
}

static void check_vste(const char *what, ldst_fn *fn, int vl, unsigned es,
                       long off)
{
    unsigned vb = 32u << (vl - 1);

    memset(dst, FILL, sizeof(dst));
    fn(vl, src, dst + MARGIN + off);

    memset(want, FILL, sizeof(want));
    swap_model(want + MARGIN + off, src, vb, es);
    check(what, vl, off, dst, want, sizeof(dst));
}

static sigjmp_buf fault_jmp;

static void on_fault(int sig)
{
    siglongjmp(fault_jmp, sig);
}

/* Element-misaligned bases fault; a faulting vste has written nothing. */
static void check_misaligned(const char *what, ldst_fn *fn, long off,
                             int is_store)
{
    memset(dst, FILL, sizeof(dst));
    if (sigsetjmp(fault_jmp, 1) == 0) {
        /* At VL_MAX so the skipped width-restore leaves UVCR correct. */
        if (is_store) {
            fn(VL_MAX, src, dst + MARGIN + off);
        } else {
            fn(VL_MAX, src + off, dst + MARGIN);
        }
        printf("FAIL: %s at +%ld did not fault\n", what, off);
        failures++;
        return;
    }
    if (is_store) {
        for (long i = 0; i < (long)sizeof(dst); i++) {
            if (dst[i] != FILL) {
                printf("FAIL: faulting %s wrote dst[%ld] = %02x\n",
                       what, i, dst[i]);
                failures++;
                return;
            }
        }
    }
}

int main(void)
{
    static const long h_offs[] = {0, 2, 6}, w_offs[] = {0, 4}, l_offs[] = {0, 8};

    for (unsigned i = 0; i < sizeof(src); i++) {
        src[i] = (unsigned char)(i * 7 + 3);
    }

    for (int vl = 1; vl <= VL_MAX; vl++) {
        for (unsigned i = 0; i < 3; i++) {
            check_vlde("vlde.h", vlde_h, vl, 2, h_offs[i]);
            check_vste("vste.h", vste_h, vl, 2, h_offs[i]);
        }
        for (unsigned i = 0; i < 2; i++) {
            check_vlde("vlde.w", vlde_w, vl, 4, w_offs[i]);
            check_vste("vste.w", vste_w, vl, 4, w_offs[i]);
            check_vlde("vlde.l", vlde_l, vl, 8, l_offs[i]);
            check_vste("vste.l", vste_l, vl, 8, l_offs[i]);
        }
    }

    signal(SIGBUS, on_fault);
    signal(SIGSEGV, on_fault);
    check_misaligned("vlde.h", vlde_h, 1, 0);
    check_misaligned("vlde.w", vlde_w, 2, 0);
    check_misaligned("vlde.l", vlde_l, 4, 0);
    check_misaligned("vste.h", vste_h, 1, 1);
    check_misaligned("vste.w", vste_w, 2, 1);
    check_misaligned("vste.l", vste_l, 4, 1);

    if (failures) {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
