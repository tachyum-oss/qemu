/*
 * Matrix load/store, system-mode side (issues #417 and #458).
 *
 * mld/mst are translated inline: one guest instruction expands to a per-element
 * TCG sequence over the whole 1024-bit vector, up to 128 elements of it.  In
 * system mode every one of those elements is a TLB-checked access with a
 * slow-path stub of its own, so a single matrix instruction generates far more
 * host code here than under qemu-tachyum -- and a translation block has a hard
 * 64k host-code limit, past which QEMU aborts rather than executing anything.
 * The linux-user test (tests/tcg/tachyum/test-matrix-ldst-pred.c) cannot reach
 * that; this one runs the widest cases where the expansion is largest.
 *
 * What it checks is the same as there, against a model computed in C: element
 * (y, x) of memory lives at base + y * Ra + x * elem_size and holds register
 * element x + y * cols, or y + x * rows for the transposed forms, with the
 * predicate following the *register* element -- element idx is active when
 * predicate bit idx * elem_size is set.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   mld32  Bd, Pp, [Rb, Ra]      PROTO_BPRR -- Rb base, Ra row stride
 *   mst32  [Rb, Ra], Pp, Bd      PROTO_RRPB
 *   vltz   Pd, Pp, Ba            PROTO_PPB  -- one predicate bit per byte
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <minilib.h>

/* Matrix instructions are defined only at UVCR.VL = 3, a 1024-bit vector. */
#define VL_MAX 3
#define VBYTES 128
#define BUFSZ  512
#define FILL   0xA5    /* pre-fill: "this location was not written" */

enum { P0, PZ, MM, M0, NMODES };
static const char *const mode_name[NMODES] = { "p0", "p1", "m1", "m0" };

static signed char   pat[VBYTES];       /* p1 <- vltz pat, one bit per byte */
static unsigned char init[VBYTES];      /* register seed (merging mode) */
static unsigned char vec[VBYTES];       /* register source for the stores */
static unsigned char mem[BUFSZ] __attribute__((aligned(VBYTES)));
static unsigned char out[VBYTES];
static unsigned char want[BUFSZ];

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

#define VCLOBBER "v0", "v3", "p1", "memory"

#define MLD_ASM(mnem, view, pred)                                       \
    __asm__ __volatile__(                                               \
        "mts  uvcr, %[full]\n\t"                                        \
        "vld  b3, p0, [%[pat]]\n\t"                                     \
        "vltz p1, p0, b3\n\t"                                           \
        "vld  b0, p0, [%[init]]\n\t"                                    \
        mnem " " view "0, " pred ", [%[mem], %[g]]\n\t"                 \
        "vst  [%[out]], p0, b0\n\t"                                     \
        :                                                               \
        : [out] "r"(out), [mem] "r"(mem), [g] "r"(g),                   \
          [init] "r"(init), [pat] "r"(pat),                             \
          [full] "r"((unsigned long)VL_MAX)                             \
        : VCLOBBER)

#define MST_ASM(mnem, view, pred)                                       \
    __asm__ __volatile__(                                               \
        "mts  uvcr, %[full]\n\t"                                        \
        "vld  b3, p0, [%[pat]]\n\t"                                     \
        "vltz p1, p0, b3\n\t"                                           \
        "vld  b0, p0, [%[vec]]\n\t"                                     \
        mnem " [%[mem], %[g]], " pred ", " view "0\n\t"                 \
        :                                                               \
        : [mem] "r"(mem), [g] "r"(g), [vec] "r"(vec), [pat] "r"(pat),   \
          [full] "r"((unsigned long)VL_MAX)                             \
        : VCLOBBER)

#define GEN_MLD(id, mnem, view)                                         \
    static void mld_##id(unsigned long g, int mode)                     \
    {                                                                   \
        switch (mode) {                                                 \
        case P0: MLD_ASM(mnem, view, "p0"); break;                      \
        case PZ: MLD_ASM(mnem, view, "p1"); break;                      \
        case MM: MLD_ASM(mnem, view, "m1"); break;                      \
        default: MLD_ASM(mnem, view, "m0"); break;                      \
        }                                                               \
    }

#define GEN_MST(id, mnem, view)                                         \
    static void mst_##id(unsigned long g, int mode)                     \
    {                                                                   \
        switch (mode) {                                                 \
        case P0: MST_ASM(mnem, view, "p0"); break;                      \
        case PZ: MST_ASM(mnem, view, "p1"); break;                      \
        case MM: MST_ASM(mnem, view, "m1"); break;                      \
        default: MST_ASM(mnem, view, "m0"); break;                      \
        }                                                               \
    }

/*
 * The byte views are the 128-element cases -- the largest expansion, and the
 * ones a host-code-size limit would hit first.  The transposed forms walk the
 * register elements out of order, crossing between the two 64-bit words of the
 * predicate register and back.  The l view is here for the wide element.
 */
GEN_MLD(mld32_b, "mld32", "b")
GEN_MLD(mld8t_b, "mld8t", "b")
GEN_MLD(mld16_l, "mld16", "l")
GEN_MST(mst32_b, "mst32", "b")
GEN_MST(mst8t_b, "mst8t", "b")
GEN_MST(mst16_l, "mst16", "l")

struct mcase {
    const char *name;
    void (*run)(unsigned long g, int mode);
    int elem;
    int rowsz;
    int transposed;
};

static const struct mcase ld_cases[] = {
    { "mld32_b", mld_mld32_b, 1, 32, 0 },
    { "mld8t_b", mld_mld8t_b, 1,  8, 1 },
    { "mld16_l", mld_mld16_l, 8, 16, 0 },
};

static const struct mcase st_cases[] = {
    { "mst32_b", mst_mst32_b, 1, 32, 0 },
    { "mst8t_b", mst_mst8t_b, 1,  8, 1 },
    { "mst16_l", mst_mst16_l, 8, 16, 0 },
};

#define NCASES (sizeof ld_cases / sizeof ld_cases[0])

/* Is register element `idx` active?  m0 is handled by the callers. */
static int elem_active(int mode, int idx, int elem)
{
    return mode == P0 || pat[idx * elem] < 0;
}

static void model_load(const struct mcase *c, unsigned long g, int mode)
{
    int rows = VBYTES / c->rowsz;
    int cols = c->rowsz / c->elem;
    int y, x;

    copy(want, init, VBYTES);
    for (y = 0; y < rows; y++) {
        for (x = 0; x < cols; x++) {
            int idx = c->transposed ? y + x * rows : x + y * cols;
            const unsigned char *src = mem + y * g + (unsigned)x * c->elem;
            unsigned char *dst = want + idx * c->elem;

            if (mode == M0) {
                /* element 0 only; every other lane of the register zeroed */
                if (idx == 0) {
                    copy(dst, src, c->elem);
                } else {
                    fill(dst, c->elem, 0);
                }
            } else if (elem_active(mode, idx, c->elem)) {
                copy(dst, src, c->elem);
            } else if (mode != MM) {
                fill(dst, c->elem, 0);
            }
        }
    }
}

static void model_store(const struct mcase *c, unsigned long g, int mode)
{
    int rows = VBYTES / c->rowsz;
    int cols = c->rowsz / c->elem;
    int y, x;

    fill(want, BUFSZ, FILL);
    for (y = 0; y < rows; y++) {
        for (x = 0; x < cols; x++) {
            int idx = c->transposed ? y + x * rows : x + y * cols;
            unsigned char *dst = want + y * g + (unsigned)x * c->elem;
            const unsigned char *src = vec + idx * c->elem;

            if (mode == M0) {
                /* element 0 only, and no other address is touched */
                if (idx == 0) {
                    copy(dst, src, c->elem);
                }
            } else if (elem_active(mode, idx, c->elem)) {
                copy(dst, src, c->elem);
            } else if (mode != MM) {
                fill(dst, c->elem, 0);
            }
        }
    }
}

static void check(const char *what, const char *mode, unsigned long g,
                  const unsigned char *got, unsigned n)
{
    int d = first_diff(got, want, n);

    if (d < 0) {
        return;
    }
    failures++;
    ml_printf("FAIL %s %s stride %d: byte %d got %x want %x\n",
              what, mode, (int)g, d, (int)got[d], (int)want[d]);
}

int main(void)
{
    unsigned i;
    int mode, pass;

    for (i = 0; i < VBYTES; i++) {
        /* an irregular mask, with the two 64-bit words differing */
        pat[i] = ((i * 37 + 11) % 7 < 3) ? -1 : 1;
        init[i] = (unsigned char)(0x40 + i);
        vec[i] = (unsigned char)(0x80 + i);
    }

    for (i = 0; i < NCASES; i++) {
        const struct mcase *c = &ld_cases[i];

        for (pass = 0; pass < 2; pass++) {
            /* tight rows, then rows padded past the matrix */
            unsigned long g = c->rowsz + (pass ? 16 : 0);

            for (mode = 0; mode < NMODES; mode++) {
                unsigned b;

                for (b = 0; b < BUFSZ; b++) {
                    mem[b] = (unsigned char)(b * 3 + 1);
                }
                fill(out, VBYTES, 0);
                c->run(g, mode);
                model_load(c, g, mode);
                check(c->name, mode_name[mode], g, out, VBYTES);
            }
        }
    }

    for (i = 0; i < NCASES; i++) {
        const struct mcase *c = &st_cases[i];

        for (pass = 0; pass < 2; pass++) {
            unsigned long g = c->rowsz + (pass ? 16 : 0);

            for (mode = 0; mode < NMODES; mode++) {
                fill(mem, BUFSZ, FILL);
                c->run(g, mode);
                model_store(c, g, mode);
                check(c->name, mode_name[mode], g, mem, BUFSZ);
            }
        }
    }

    ml_printf(failures ? "FAILED\n" : "PASS\n");
    return 0;
}
