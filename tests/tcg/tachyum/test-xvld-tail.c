/*
 * Tachyum xvld<n> tail test: the lanes a fixed-size vector load does not cover
 * must read as zero.
 *
 * xvld16/32/64/128 move a constant 16, 32, 64 or 128 bytes into a vector
 * register whose live width is whatever UVCR.VL currently says.  When the
 * transfer is narrower than that width the rest of the register is defined to
 * be zeroed, not preserved -- so the instruction is two things at once, a load
 * of the low bytes and a clear of everything above them.
 *
 * The clear is the half nothing else pins down.  test-vstn-align seeds vectors
 * with these loads, but only ever stores back the same width it loaded, so the
 * tail never reaches memory and a translator that stopped zeroing it would go
 * unnoticed there.  This test stores the *whole* live register back after a
 * narrow load, over a register deliberately dirtied first, so the tail is
 * observed directly at every (transfer, VL) pair the hardware implements.
 *
 * Transfers wider than the live vector are not covered: those index register
 * lanes through vec_reg_offset()'s modulo and wrap back to lane 0, which is a
 * separate question (test-vstn-align says the same).
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   xvld<n>  Bd, [Ra]      PROTO_BRO  -- b view, so no alignment requirement
 *   xvst<n>  [Ra], Bd      PROTO_ROB
 *   mts      uvcr, Ra
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* UVCR.VL encodings: 1 = 256b, 2 = 512b, 3 = 1024b, i.e. 32, 64, 128 bytes. */
#define VL_256  1
#define VL_512  2
#define VL_1024 3

#define MAX_VEC 128             /* widest live vector, in bytes */

#define DIRT 0xA5               /* pre-load register fill: "not zeroed" */
#define STALE 0x5A              /* pre-store buffer fill: "not written" */

static _Alignas(MAX_VEC) unsigned char src[MAX_VEC];
static _Alignas(MAX_VEC) unsigned char dirt[MAX_VEC];
static _Alignas(MAX_VEC) unsigned char out[MAX_VEC];

static int failures;
static unsigned checks;

/*
 * Run at UVCR.VL `vl` with the surrounding compiled code back at full width --
 * gcc's own vector code assumes the width it was built for, so the narrowed
 * region may not extend beyond this one asm block.
 *
 * `vsize` is the live width in bytes, and doubles as the transfer size of the
 * dirty-fill load and the read-back store, both of which must span the whole
 * live register.  `n` is the transfer under test.
 */
#define GEN_CASE(n, vlenc, vsize)                                       \
    static void load_##n##_at_##vsize(void)                             \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts     uvcr, %[narrow]\n\t"                               \
            "xvld"  #vsize " b0, [%[dirt]]\n\t"                         \
            "xvld"  #n     " b0, [%[src]]\n\t"                          \
            "xvst"  #vsize " [%[out]], b0\n\t"                          \
            "mts     uvcr, %[full]\n\t"                                 \
            :                                                           \
            : [src] "r"(src), [dirt] "r"(dirt), [out] "r"(out),         \
              [narrow] "r"((unsigned long)(vlenc)),                     \
              [full] "r"((unsigned long)VL_1024)                        \
            : "v0", "memory");                                          \
    }

GEN_CASE(16,  VL_256,  32)
GEN_CASE(32,  VL_256,  32)

GEN_CASE(16,  VL_512,  64)
GEN_CASE(32,  VL_512,  64)
GEN_CASE(64,  VL_512,  64)

GEN_CASE(16,  VL_1024, 128)
GEN_CASE(32,  VL_1024, 128)
GEN_CASE(64,  VL_1024, 128)
GEN_CASE(128, VL_1024, 128)

static void check(unsigned n, unsigned vsize, void (*run)(void))
{
    unsigned i;

    memset(out, STALE, sizeof out);
    run();
    checks++;

    for (i = 0; i < n; i++) {
        if (out[i] != src[i]) {
            printf("FAIL xvld%u at VL %u bytes: byte %u loaded 0x%02x, "
                   "want 0x%02x\n", n, vsize, i, out[i], src[i]);
            failures++;
            return;
        }
    }
    for (; i < vsize; i++) {
        if (out[i] != 0) {
            printf("FAIL xvld%u at VL %u bytes: tail byte %u is 0x%02x, "
                   "want 0\n", n, vsize, i, out[i]);
            failures++;
            return;
        }
    }
}

#define CHECK(n, vsize) check(n, vsize, load_##n##_at_##vsize)

int main(void)
{
    for (unsigned i = 0; i < MAX_VEC; i++) {
        /* Never 0, so a missing load shows; never DIRT, so a stale one does. */
        src[i] = (unsigned char)(i * 7 + 1);
        dirt[i] = DIRT;
    }

    CHECK(16, 32);  CHECK(32, 32);
    CHECK(16, 64);  CHECK(32, 64);  CHECK(64, 64);
    CHECK(16, 128); CHECK(32, 128); CHECK(64, 128); CHECK(128, 128);

    if (failures) {
        printf("FAILED: %d of %u checks\n", failures, checks);
        return 1;
    }
    printf("OK: %u checks\n", checks);
    return 0;
}
