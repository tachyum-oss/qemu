/*
 * Tachyum matrix load/store predication test.
 *
 * mld/mst walk a 1024-bit vector as a rows x cols matrix: element (y, x) of
 * memory lives at base + y * Ra + x * elem_size, and holds register element
 *
 *      idx = x + y * cols          (mld16/mld32, mst16/mst32)
 *      idx = y + x * rows          (the transposed forms, ...8t/...16t/...32t)
 *
 * with rows = vec_size / S and cols = S / elem_size, where S is the row size
 * baked into the mnemonic (8, 16 or 32 bytes).
 *
 * The predicate is byte-granular and follows the *register* element: element
 * idx is active when predicate bit idx * elem_size is set.  For a transposed
 * form that walk is not monotonic in idx, which is what this test is really
 * about -- a translator that caches one 64-bit chunk of the predicate register
 * and reloads it only when it reaches a chunk-aligned element tests the wrong
 * bits for every element of a transposed access after the first row.
 *
 * The three predication modes of a masked *store* (see store_zeroes_inactive()
 * in target/tachyum/predicate.h): p1..p7 write 0 at an inactive lane's address,
 * m1..m7 leave it alone, and m0 stores element 0 and touches nothing else.  A
 * masked *load* writes a register, where m0 does zero the remaining lanes.
 *
 * Operand syntax (from the binutils PROTO_ tables):
 *   mld16  Bd, Pp, [Rb, Ra]      PROTO_BPRR -- Rb base, Ra row stride
 *   mst16  [Rb, Ra], Pp, Bd      PROTO_RRPB
 *   vltz   Pd, Pp, Ba            PROTO_PPB  -- one predicate bit per byte
 *
 * Matrix instructions are defined only at UVCR.VL = 3 (1024-bit), so unlike the
 * other predication tests this one does not sweep the vector width.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VBYTES 128              /* 1024-bit vector */
#define BUFSZ  512              /* memory window, incl. slack past the matrix */
#define FILL   0xAA             /* "this location was not written" */

enum { P0, PZ, MM, M0, NMODES };
static const char *const mode_name[NMODES] = { "p0", "p1", "m1", "m0" };

/*
 * p1 is built from the sign bits of pat[] through the byte view of vltz, so
 * predicate bit j is set exactly when pat[j] < 0 -- full byte-granular control
 * over the mask, including a different pattern in each of its two 64-bit words.
 */
static _Alignas(VBYTES) int8_t   pat[VBYTES];
static _Alignas(VBYTES) uint8_t  init[VBYTES];   /* register seed (merge mode) */
static _Alignas(VBYTES) uint8_t  vec[VBYTES];    /* register source for stores */
static _Alignas(VBYTES) uint8_t  mem[BUFSZ];     /* guest memory under test */
static _Alignas(VBYTES) uint8_t  out[VBYTES];    /* register dump */
static uint8_t want[BUFSZ];

static int failures;

#define VCLOBBER "v0", "v3", "p1", "memory"

#define MLD_ASM(mnem, view, pred)                                       \
    __asm__ __volatile__(                                               \
        "vld  b3, p0, [%[pat]]\n\t"                                     \
        "vltz p1, p0, b3\n\t"                                           \
        "vld  b0, p0, [%[init]]\n\t"                                    \
        mnem " " view "0, " pred ", [%[mem], %[g]]\n\t"                 \
        "vst  [%[out]], p0, b0\n\t"                                     \
        :                                                               \
        : [out] "r"(out), [mem] "r"(mem), [g] "r"(g),                   \
          [init] "r"(init), [pat] "r"(pat)                              \
        : VCLOBBER)

#define MST_ASM(mnem, view, pred)                                       \
    __asm__ __volatile__(                                               \
        "vld  b3, p0, [%[pat]]\n\t"                                     \
        "vltz p1, p0, b3\n\t"                                           \
        "vld  b0, p0, [%[vec]]\n\t"                                     \
        mnem " [%[mem], %[g]], " pred ", " view "0\n\t"                 \
        :                                                               \
        : [mem] "r"(mem), [g] "r"(g), [vec] "r"(vec), [pat] "r"(pat)    \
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

/* Every view of every matrix load ... */
GEN_MLD(mld16_b,  "mld16",  "b") GEN_MLD(mld16_h,  "mld16",  "h")
GEN_MLD(mld16_w,  "mld16",  "w") GEN_MLD(mld16_l,  "mld16",  "l")
GEN_MLD(mld32_b,  "mld32",  "b") GEN_MLD(mld32_h,  "mld32",  "h")
GEN_MLD(mld32_w,  "mld32",  "w") GEN_MLD(mld32_l,  "mld32",  "l")
GEN_MLD(mld8t_b,  "mld8t",  "b") GEN_MLD(mld8t_h,  "mld8t",  "h")
GEN_MLD(mld8t_w,  "mld8t",  "w") GEN_MLD(mld8t_l,  "mld8t",  "l")
GEN_MLD(mld16t_b, "mld16t", "b") GEN_MLD(mld16t_h, "mld16t", "h")
GEN_MLD(mld16t_w, "mld16t", "w") GEN_MLD(mld16t_l, "mld16t", "l")
GEN_MLD(mld32t_b, "mld32t", "b") GEN_MLD(mld32t_h, "mld32t", "h")
GEN_MLD(mld32t_w, "mld32t", "w") GEN_MLD(mld32t_l, "mld32t", "l")

/* ... and of every matrix store. */
GEN_MST(mst16_b,  "mst16",  "b") GEN_MST(mst16_h,  "mst16",  "h")
GEN_MST(mst16_w,  "mst16",  "w") GEN_MST(mst16_l,  "mst16",  "l")
GEN_MST(mst32_b,  "mst32",  "b") GEN_MST(mst32_h,  "mst32",  "h")
GEN_MST(mst32_w,  "mst32",  "w") GEN_MST(mst32_l,  "mst32",  "l")
GEN_MST(mst8t_b,  "mst8t",  "b") GEN_MST(mst8t_h,  "mst8t",  "h")
GEN_MST(mst8t_w,  "mst8t",  "w") GEN_MST(mst8t_l,  "mst8t",  "l")
GEN_MST(mst16t_b, "mst16t", "b") GEN_MST(mst16t_h, "mst16t", "h")
GEN_MST(mst16t_w, "mst16t", "w") GEN_MST(mst16t_l, "mst16t", "l")
GEN_MST(mst32t_b, "mst32t", "b") GEN_MST(mst32t_h, "mst32t", "h")
GEN_MST(mst32t_w, "mst32t", "w") GEN_MST(mst32t_l, "mst32t", "l")

struct mcase {
    const char *name;
    void (*run)(unsigned long g, int mode);
    int elem;                   /* element size in bytes */
    int rowsz;                  /* S: row size for the plain forms, column   */
                                /*    size for the transposed ones           */
    int transposed;
};

#define LD_CASE(id, e, s, t) { #id, mld_##id, e, s, t }
#define ST_CASE(id, e, s, t) { #id, mst_##id, e, s, t }

static const struct mcase ld_cases[] = {
    LD_CASE(mld16_b,  1, 16, 0), LD_CASE(mld16_h,  2, 16, 0),
    LD_CASE(mld16_w,  4, 16, 0), LD_CASE(mld16_l,  8, 16, 0),
    LD_CASE(mld32_b,  1, 32, 0), LD_CASE(mld32_h,  2, 32, 0),
    LD_CASE(mld32_w,  4, 32, 0), LD_CASE(mld32_l,  8, 32, 0),
    LD_CASE(mld8t_b,  1,  8, 1), LD_CASE(mld8t_h,  2,  8, 1),
    LD_CASE(mld8t_w,  4,  8, 1), LD_CASE(mld8t_l,  8,  8, 1),
    LD_CASE(mld16t_b, 1, 16, 1), LD_CASE(mld16t_h, 2, 16, 1),
    LD_CASE(mld16t_w, 4, 16, 1), LD_CASE(mld16t_l, 8, 16, 1),
    LD_CASE(mld32t_b, 1, 32, 1), LD_CASE(mld32t_h, 2, 32, 1),
    LD_CASE(mld32t_w, 4, 32, 1), LD_CASE(mld32t_l, 8, 32, 1),
};

static const struct mcase st_cases[] = {
    ST_CASE(mst16_b,  1, 16, 0), ST_CASE(mst16_h,  2, 16, 0),
    ST_CASE(mst16_w,  4, 16, 0), ST_CASE(mst16_l,  8, 16, 0),
    ST_CASE(mst32_b,  1, 32, 0), ST_CASE(mst32_h,  2, 32, 0),
    ST_CASE(mst32_w,  4, 32, 0), ST_CASE(mst32_l,  8, 32, 0),
    ST_CASE(mst8t_b,  1,  8, 1), ST_CASE(mst8t_h,  2,  8, 1),
    ST_CASE(mst8t_w,  4,  8, 1), ST_CASE(mst8t_l,  8,  8, 1),
    ST_CASE(mst16t_b, 1, 16, 1), ST_CASE(mst16t_h, 2, 16, 1),
    ST_CASE(mst16t_w, 4, 16, 1), ST_CASE(mst16t_l, 8, 16, 1),
    ST_CASE(mst32t_b, 1, 32, 1), ST_CASE(mst32t_h, 2, 32, 1),
    ST_CASE(mst32t_w, 4, 32, 1), ST_CASE(mst32t_l, 8, 32, 1),
};

/* Is register element `idx` active?  m0 is handled by the callers. */
static int elem_active(int mode, int idx, int elem)
{
    return mode == P0 || pat[idx * elem] < 0;
}

static void model_load(const struct mcase *c, unsigned long g, int mode)
{
    int rows = VBYTES / c->rowsz;
    int cols = c->rowsz / c->elem;

    memcpy(want, init, VBYTES);
    for (int y = 0; y < rows; y++) {
        for (int x = 0; x < cols; x++) {
            int idx = c->transposed ? y + x * rows : x + y * cols;
            const uint8_t *src = mem + y * g + (unsigned)x * c->elem;
            uint8_t *dst = want + idx * c->elem;

            if (mode == M0) {
                /* element 0 only; every other lane of the register zeroed */
                if (idx == 0) {
                    memcpy(dst, src, c->elem);
                } else {
                    memset(dst, 0, c->elem);
                }
            } else if (elem_active(mode, idx, c->elem)) {
                memcpy(dst, src, c->elem);
            } else if (mode != MM) {
                memset(dst, 0, c->elem);
            }
        }
    }
}

static void model_store(const struct mcase *c, unsigned long g, int mode)
{
    int rows = VBYTES / c->rowsz;
    int cols = c->rowsz / c->elem;

    memset(want, FILL, BUFSZ);
    for (int y = 0; y < rows; y++) {
        for (int x = 0; x < cols; x++) {
            int idx = c->transposed ? y + x * rows : x + y * cols;
            uint8_t *dst = want + y * g + (unsigned)x * c->elem;
            const uint8_t *src = vec + idx * c->elem;

            if (mode == M0) {
                /* element 0 only, and no other address is touched */
                if (idx == 0) {
                    memcpy(dst, src, c->elem);
                }
            } else if (elem_active(mode, idx, c->elem)) {
                memcpy(dst, src, c->elem);
            } else if (mode != MM) {
                memset(dst, 0, c->elem);
            }
        }
    }
}

static void check(const char *what, const char *mode, unsigned long g,
                  const uint8_t *got, unsigned n)
{
    if (!memcmp(got, want, n)) {
        return;
    }
    failures++;
    printf("FAIL %-8s %-3s stride %2lu\n", what, mode, g);
    for (unsigned i = 0, shown = 0; i < n && shown < 8; i++) {
        if (got[i] != want[i]) {
            printf("     [%3u] got %02x want %02x\n", i, got[i], want[i]);
            shown++;
        }
    }
}

int main(void)
{
    for (int j = 0; j < VBYTES; j++) {
        /* an irregular mask, with the two 64-bit words differing */
        pat[j] = ((j * 37 + 11) % 7 < 3) ? -1 : 1;
        init[j] = 0x40 + j;
        vec[j] = 0x80 + j;
    }

    for (unsigned i = 0; i < sizeof ld_cases / sizeof ld_cases[0]; i++) {
        const struct mcase *c = &ld_cases[i];

        for (int pass = 0; pass < 2; pass++) {
            /* tight rows, then rows padded past the matrix */
            unsigned long g = c->rowsz + (pass ? 16 : 0);

            for (int mode = 0; mode < NMODES; mode++) {
                for (int b = 0; b < BUFSZ; b++) {
                    mem[b] = (uint8_t)(b * 3 + 1);
                }
                memset(out, 0, sizeof out);
                c->run(g, mode);
                model_load(c, g, mode);
                check(c->name, mode_name[mode], g, out, VBYTES);
            }
        }
    }

    for (unsigned i = 0; i < sizeof st_cases / sizeof st_cases[0]; i++) {
        const struct mcase *c = &st_cases[i];

        for (int pass = 0; pass < 2; pass++) {
            unsigned long g = c->rowsz + (pass ? 16 : 0);

            for (int mode = 0; mode < NMODES; mode++) {
                memset(mem, FILL, sizeof mem);
                c->run(g, mode);
                model_store(c, g, mode);
                check(c->name, mode_name[mode], g, mem, BUFSZ);
            }
        }
    }

    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all matrix load/store predication checks passed\n");
    return 0;
}
