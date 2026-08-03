/*
 * Unpredicated (p0) full-vector store, system-mode side (issue #439).
 *
 * translate_VST()'s p0 arm copies the register out in VEC_CHUNK_MEMOP-wide
 * chunks, and that width is a compile-time choice: MO_128 in system mode, where
 * every guest memop pays a TLB lookup and halving their number is worth ~30% on
 * a store-heavy loop, and MO_64 in linux-user, where there is no TLB walk to
 * amortise and the wider chunk is pure cost.  The two builds therefore run
 * *different* code here, so tests/tcg/tachyum/test-vst-p0.c -- which runs under
 * qemu-tachyum -- cannot reach the MO_128 arm at all.  This is that arm's test.
 *
 * It checks what the chunk width can actually break: the bytes that land, and
 * where.  A store must write exactly the live vector at the base it was given
 * and nothing else -- whatever the element view the mnemonic names, and at any
 * base the instruction accepts.  The interesting bases are the ones that are
 * element-aligned but not chunk-aligned: a chunk that demanded its own natural
 * alignment would fault on them, and one that mis-scaled its per-chunk offset
 * would land the bytes somewhere else.
 *
 * The alignment *requirement* is not re-checked here.  Its placement -- on the
 * first chunk, never on the register read -- is the same source line in both
 * builds, and test-vst-p0.c already pins it where catching the fault is cheap.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   vst  [Rb], Pp, Wd    PROTO_ROPW
 * Vectors move through the byte view (b<n>).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <minilib.h>

/* Widest vector is VLEN 1024 = 128 bytes. */
#define VBYTES 128

/* Room for a 128-byte store at any offset the sweep uses, plus a margin. */
#define BUF_BYTES 512

#define FILL 0xA5   /* pre-fill: "this location was not written" */

/*
 * UVCR.VL: 3 = 1024b, 2 = 512b, 1 = 256b.  VL 0 and 4..5 are reserved and a
 * write of one faults, so 3..1 is the whole implemented range.
 */
#define VL_MAX 3

static unsigned char src[VBYTES];
static unsigned char buf[BUF_BYTES] __attribute__((aligned(64)));
static unsigned char want[BUF_BYTES];

static int failures;

static void fill(unsigned char *p, unsigned n, unsigned char v)
{
    while (n--) {
        *p++ = v;
    }
}

static void copy(unsigned char *d, const unsigned char *s, unsigned n)
{
    while (n--) {
        *d++ = *s++;
    }
}

/* Index of the first mismatching byte, or -1. */
static int first_diff(const unsigned char *a, const unsigned char *b,
                      unsigned n)
{
    unsigned i;

    for (i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return (int)i;
        }
    }
    return -1;
}

/*
 * Every block scribbles on v0 and runs at the requested vector width, then puts
 * the width back before returning.
 */
#define VCLOBBER "v0", "memory"

#define GEN_VST_P0(sfx, view)                                           \
    static void vst_p0_##sfx(int vl, void *to)                          \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "mts uvcr, %[vl]\n\t"                                       \
            "vld b0, p0, [%[src]]\n\t"                                  \
            "vst [%[to]], p0, " view "0\n\t"                            \
            "mts uvcr, %[full]\n\t"                                     \
            : : [to] "r"(to), [src] "r"(src),                           \
                [vl] "r"((unsigned long)vl),                            \
                [full] "r"((unsigned long)VL_MAX)                       \
            : VCLOBBER);                                                \
    }

GEN_VST_P0(b, "b") GEN_VST_P0(h, "h") GEN_VST_P0(w, "w") GEN_VST_P0(l, "l")

typedef void store_fn(int vl, void *to);

/*
 * Offsets to store at, per element view.  Every one is a multiple of the
 * element size -- all vst requires of the base -- and the list deliberately
 * includes bases that are multiples of neither 8 nor 16, so neither chunk width
 * is naturally aligned there.
 */
static const struct {
    const char *name;
    store_fn *run;
    unsigned char offs[8];
    unsigned noffs;
} views[] = {
    { "b", vst_p0_b, { 0, 1, 3, 7, 8, 15, 16, 33 }, 8 },
    { "h", vst_p0_h, { 0, 2, 6, 8, 14, 16, 34 },    7 },
    { "w", vst_p0_w, { 0, 4, 8, 12, 16, 36 },       6 },
    { "l", vst_p0_l, { 0, 8, 16, 24, 40 },          5 },
};

#define NVIEWS (sizeof views / sizeof views[0])

/*
 * Bytes the live vector holds at width vl, read back from UVCR rather than
 * probed with a store: this is a test *of* the store, so a store that wrote too
 * few bytes must not get to shrink the expectation to match itself.
 */
static unsigned live_bytes(int vl)
{
    unsigned long uvcr;

    __asm__ __volatile__(
        "mts uvcr, %[vl]\n\t"
        "mfs %[out], uvcr\n\t"
        "mts uvcr, %[full]\n\t"
        : [out] "=r"(uvcr)
        : [vl] "r"((unsigned long)vl), [full] "r"((unsigned long)VL_MAX));

    if ((uvcr & 7) != (unsigned long)vl) {
        ml_printf("FAIL: UVCR.VL read back as %d, wrote %d\n",
                  (int)(uvcr & 7), vl);
        failures++;
        return 0;
    }
    return 16u << vl;       /* VL 1..3 -> 256b, 512b, 1024b */
}

int main(void)
{
    unsigned i;
    int vl;

    for (i = 0; i < sizeof src; i++) {
        src[i] = (unsigned char)(0x11 * (i & 7) + i);
    }

    /*
     * Sweep the implemented vector widths.  A full-width-only run cannot tell a
     * loop bounded by env->vec_size from one bounded by the compile-time
     * register size -- at VLEN 1024 they are the same number.
     */
    for (vl = VL_MAX; vl >= 1; vl--) {
        unsigned vbytes = live_bytes(vl);
        unsigned v;

        if (!vbytes) {
            continue;
        }

        for (v = 0; v < NVIEWS; v++) {
            unsigned o;

            for (o = 0; o < views[v].noffs; o++) {
                unsigned off = views[v].offs[o];
                int bad;

                fill(buf, BUF_BYTES, FILL);
                fill(want, BUF_BYTES, FILL);
                copy(want + off, src, vbytes);

                views[v].run(vl, buf + off);

                bad = first_diff(buf, want, BUF_BYTES);
                if (bad >= 0) {
                    ml_printf("FAIL: VL=%d vst %s p0 to buf+%d: byte %d is "
                              "0x%x, expected 0x%x\n", vl, views[v].name,
                              (int)off, bad, (int)buf[bad], (int)want[bad]);
                    failures++;
                }
            }
        }
    }

    if (failures) {
        ml_printf("FAIL: %d check(s) failed\n", failures);
        return 1;
    }
    ml_printf("PASS\n");
    return 0;
}
