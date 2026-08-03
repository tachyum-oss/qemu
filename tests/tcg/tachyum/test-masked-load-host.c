/*
 * Masked vector loads: host-pointer fast path, page-crossing fallback and
 * fault atomicity.
 *
 * The masked loads used to read one element at a time through cpu_ld*_mmu,
 * walking the predicate with a shift of the whole 128-bit PRED_T per element,
 * and to get their all-or-nothing-under-fault behaviour by reading into a
 * scratch register committed at the very end.  They now reduce the predicate
 * to 64-bit words once, probe the active span, and -- when that span is a
 * single page of plain RAM -- read the lanes straight from the host pointer
 * probe_access() returns, depositing them into the destination register with
 * no scratch at all.  That is the same treatment the masked stores got, and it
 * has the same three places to go wrong:
 *
 *   values     the lane walk changed shape (shift-per-element to ctz over
 *              words) and the host arm reads through ld*_p at an offset from
 *              the *first active lane* rather than through cpu_ld*_mmu at an
 *              absolute address, so every element size, every family and both
 *              predication modes are checked against a C model.
 *
 *   crossing   a load straddling a page boundary cannot use a host pointer
 *              (probe_access() refuses a range spanning two pages) and falls
 *              back to the per-element path.  Both arms have to agree.
 *
 *   atomicity  the sharp one, and the reason this test exists.  Tachyum has no
 *              partial-completion semantics: a load whose span reaches an
 *              inaccessible page must fault with the destination register
 *              *unmodified*, including the lanes that lie in the accessible
 *              part.  Dropping the scratch register is exactly what could
 *              break that, so the register is read back from inside the
 *              SIGSEGV handler and compared against what it held going in.
 *
 * Predicates are built with pins rather than pmask, deliberately.  pmask only
 * produces a run of low bits, which pins the first active lane to 0 and so
 * never exercises the offset between the probed span and the vector base --
 * where a host-pointer rewrite is most likely to be off.  pins writes a
 * 64-bit word of a predicate register outright, so the masks below can start
 * high, have holes, and set bits the helper is required to ignore (the
 * predicate is byte-granular: only the bit at an element's *first* byte
 * selects it, the other step-1 bits of the group mean nothing).
 *
 * The four families differ in what they can do:
 *   vld    contiguous; host pointer
 *   vlde   contiguous, byte-swapped elements; host pointer via the be_p
 *          accessors
 *   vldd   contiguous source, *compacted* destination; host pointer, with the
 *          destination index advancing only on active lanes
 *   vlds   strided; no single span, so no host pointer -- only the word-based
 *          predicate walk
 *
 * Operand syntax (binutils PROTO_ tables):
 *   vld/vlde/vldd  Bd, Pp, [Rb]        PROTO_BPRO
 *   vlds           Bd, Pp, [Rb, Ra]    PROTO_BPRR -- Ra = stride, in elements
 *   vst            [Rb], Pp, Wd        PROTO_ROPW
 *   pins           pD, Ra, imm3        PROTO_PRU3 -- word (imm*8)%16 of pD
 * The view letter (b/h/w/l) picks the element size.  p0 is all-true at process
 * start under qemu-user, and p0/m0 are decoded to open-coded paths rather than
 * to these helpers, so every masked case here goes through p1/m1.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define VBYTES 128                      /* VLEN 1024 */

static int failures;

/*
 * One masked load, sandwiched between a p0 load that fills the destination
 * with a known pattern and a p0 store that reads it back.  Both of those are
 * unpredicated, so they take translate.c's open-coded full-vector paths and
 * not the helpers under test.
 */
#define GEN_VLD(name, mn, view, pred)                                         \
    static void name(void *out, const void *pre, const void *src,             \
                     uint64_t lo, uint64_t hi)                                \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "pins  p1, %[lo], 0\n\t"                                          \
            "pins  p1, %[hi], 1\n\t"                                          \
            "vld   b0, p0, [%[pre]]\n\t"                                      \
            mn "  " view "0, " pred ", [%[src]]\n\t"                          \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [pre] "r"(pre), [src] "r"(src),               \
                [lo] "r"(lo), [hi] "r"(hi)                                    \
            : "v0", "p1", "memory");                                          \
    }

#define GEN_VLDS(name, view, pred)                                            \
    static void name(void *out, const void *pre, const void *src,             \
                     uint64_t lo, uint64_t hi, uint64_t stride)               \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "pins  p1, %[lo], 0\n\t"                                          \
            "pins  p1, %[hi], 1\n\t"                                          \
            "vld   b0, p0, [%[pre]]\n\t"                                      \
            "vlds  " view "0, " pred ", [%[src], %[str]]\n\t"                 \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [pre] "r"(pre), [src] "r"(src),               \
                [lo] "r"(lo), [hi] "r"(hi), [str] "r"(stride)                 \
            : "v0", "p1", "memory");                                          \
    }

GEN_VLD(vld_b_m, "vld", "b", "m1")
GEN_VLD(vld_h_m, "vld", "h", "m1")
GEN_VLD(vld_w_m, "vld", "w", "m1")
GEN_VLD(vld_l_m, "vld", "l", "m1")
GEN_VLD(vld_b_z, "vld", "b", "p1")
GEN_VLD(vld_h_z, "vld", "h", "p1")
GEN_VLD(vld_w_z, "vld", "w", "p1")
GEN_VLD(vld_l_z, "vld", "l", "p1")

/* vlde has no byte form: swapping the bytes of one byte is the identity. */
GEN_VLD(vlde_h_m, "vlde", "h", "m1")
GEN_VLD(vlde_w_m, "vlde", "w", "m1")
GEN_VLD(vlde_l_m, "vlde", "l", "m1")
GEN_VLD(vlde_h_z, "vlde", "h", "p1")
GEN_VLD(vlde_w_z, "vlde", "w", "p1")
GEN_VLD(vlde_l_z, "vlde", "l", "p1")

GEN_VLD(vldd_b_m, "vldd", "b", "m1")
GEN_VLD(vldd_h_m, "vldd", "h", "m1")
GEN_VLD(vldd_w_m, "vldd", "w", "m1")
GEN_VLD(vldd_l_m, "vldd", "l", "m1")
GEN_VLD(vldd_b_z, "vldd", "b", "p1")
GEN_VLD(vldd_h_z, "vldd", "h", "p1")
GEN_VLD(vldd_w_z, "vldd", "w", "p1")
GEN_VLD(vldd_l_z, "vldd", "l", "p1")

GEN_VLDS(vlds_b_m, "b", "m1")
GEN_VLDS(vlds_h_m, "h", "m1")
GEN_VLDS(vlds_w_m, "w", "m1")
GEN_VLDS(vlds_l_m, "l", "m1")
GEN_VLDS(vlds_b_z, "b", "p1")
GEN_VLDS(vlds_h_z, "h", "p1")
GEN_VLDS(vlds_w_z, "w", "p1")
GEN_VLDS(vlds_l_z, "l", "p1")

typedef void (*vld_fn)(void *out, const void *pre, const void *src,
                       uint64_t lo, uint64_t hi);
typedef void (*vlds_fn)(void *out, const void *pre, const void *src,
                        uint64_t lo, uint64_t hi, uint64_t stride);

/* [merging][log2(element size)] */
static const vld_fn vld_fns[2][4] = {
    { vld_b_z, vld_h_z, vld_w_z, vld_l_z },
    { vld_b_m, vld_h_m, vld_w_m, vld_l_m },
};
static const vld_fn vlde_fns[2][4] = {
    { NULL, vlde_h_z, vlde_w_z, vlde_l_z },
    { NULL, vlde_h_m, vlde_w_m, vlde_l_m },
};
static const vld_fn vldd_fns[2][4] = {
    { vldd_b_z, vldd_h_z, vldd_w_z, vldd_l_z },
    { vldd_b_m, vldd_h_m, vldd_w_m, vldd_l_m },
};
static const vlds_fn vlds_fns[2][4] = {
    { vlds_b_z, vlds_h_z, vlds_w_z, vlds_l_z },
    { vlds_b_m, vlds_h_m, vlds_w_m, vlds_l_m },
};

struct mask {
    uint64_t lo, hi;
    const char *name;
};

/*
 * Masks chosen for what they do to the *span*: where it starts, whether it has
 * holes, whether it reaches the end.  The last few also set bits that are not
 * an element's first byte at the wider element sizes, which the helper must
 * ignore rather than mistake for an active lane.
 */
static const struct mask masks[] = {
    { 0,                       0,                       "empty"     },
    { 1,                       0,                       "lane0"     },
    { 0xffull,                 0,                       "low8"      },
    { ~0ull,                   0,                       "lowhalf"   },
    { 0,                       1,                       "at64"      },
    { 0,                       ~0ull,                   "highhalf"  },
    { 0xffffffffff000000ull,   0xffull,                 "mid24_71"  },
    { 0x0101010101010101ull,   0x0101010101010101ull,   "every8"    },
    { 0x1111111111111111ull,   0x1111111111111111ull,   "every4"    },
    { 0x5555555555555555ull,   0x5555555555555555ull,   "every2"    },
    { 0x8000000000000001ull,   0x8000000000000001ull,   "ends"      },
    { 0xdeadbeefcafef00dull,   0x0123456789abcdefull,   "scattered" },
    { ~0ull,                   ~0ull,                   "all"       },
};
#define N_MASKS (sizeof masks / sizeof masks[0])

static int mask_bit(const struct mask *m, unsigned bit)
{
    return bit < 64 ? (m->lo >> bit) & 1 : (m->hi >> (bit - 64)) & 1;
}

/*
 * The predicate is byte-granular: element i occupies bytes
 * [i*step, i*step+step) and is active exactly when the bit at its first byte
 * is set.  The other step-1 bits of the group are ignored.
 */
static int elem_active(const struct mask *m, unsigned i, unsigned step)
{
    return mask_bit(m, i * step);
}

/* Inactive lane: merging keeps the destination's old value, zeroing clears. */
static void inactive_elem(uint8_t *expect, const uint8_t *pre, unsigned base,
                          unsigned step, int merging)
{
    for (unsigned b = 0; b < step; b++) {
        expect[base + b] = merging ? pre[base + b] : 0;
    }
}

/* vld / vlde: destination index tracks the source position. */
static void model_vld(uint8_t *expect, const uint8_t *pre, const uint8_t *src,
                      unsigned step, const struct mask *m, int merging,
                      int swap)
{
    for (unsigned i = 0; i < VBYTES / step; i++) {
        unsigned base = i * step;

        if (!elem_active(m, i, step)) {
            inactive_elem(expect, pre, base, step, merging);
            continue;
        }
        for (unsigned b = 0; b < step; b++) {
            expect[base + b] = src[base + (swap ? step - 1 - b : b)];
        }
    }
}

/* vldd: only active lanes are read, and they are packed densely from lane 0. */
static void model_vldd(uint8_t *expect, const uint8_t *pre, const uint8_t *src,
                       unsigned step, const struct mask *m, int merging)
{
    unsigned n = VBYTES / step, d = 0;

    for (unsigned i = 0; i < n; i++) {
        if (elem_active(m, i, step)) {
            memcpy(expect + d * step, src + i * step, step);
            d++;
        }
    }
    for (; d < n; d++) {
        inactive_elem(expect, pre, d * step, step, merging);
    }
}

/* vlds: element i comes from base + i * step * stride. */
static void model_vlds(uint8_t *expect, const uint8_t *pre, const uint8_t *src,
                       unsigned step, const struct mask *m, int merging,
                       uint64_t stride)
{
    for (unsigned i = 0; i < VBYTES / step; i++) {
        unsigned base = i * step;

        if (elem_active(m, i, step)) {
            memcpy(expect + base, src + i * step * stride, step);
        } else {
            inactive_elem(expect, pre, base, step, merging);
        }
    }
}

static void check(const char *what, unsigned step, const char *mask,
                  const uint8_t *got, const uint8_t *expect)
{
    for (unsigned i = 0; i < VBYTES; i++) {
        if (got[i] != expect[i]) {
            printf("FAIL %s step=%u mask=%s byte %u: got %02x expected %02x\n",
                   what, step, mask, i, got[i], expect[i]);
            failures++;
            return;
        }
    }
}

/*
 * A 128-byte buffer aligned to 128 never crosses a page (128 divides 4096), so
 * every load out of `src` really does take the single-page host-pointer path.
 */
static _Alignas(VBYTES) uint8_t src[VBYTES];
static _Alignas(VBYTES) uint8_t pre[VBYTES];
static _Alignas(VBYTES) uint8_t out[VBYTES];
static _Alignas(VBYTES) uint8_t expect[VBYTES];

/* Enough elements for the widest stride the strided test uses. */
#define STRIDE_MAX 3
static _Alignas(VBYTES) uint8_t wide_src[VBYTES * STRIDE_MAX];

static void fill(uint8_t *p, size_t n, unsigned seed)
{
    for (size_t i = 0; i < n; i++) {
        p[i] = (uint8_t)(i * 7 + seed);
    }
}

static void test_values(void)
{
    fill(src, sizeof src, 3);
    fill(wide_src, sizeof wide_src, 29);
    fill(pre, sizeof pre, 0x5A);

    for (unsigned merging = 0; merging < 2; merging++) {
        const char *mode = merging ? "merge" : "zero";

        for (int lg = 0; lg < 4; lg++) {
            unsigned step = 1u << lg;

            for (unsigned k = 0; k < N_MASKS; k++) {
                const struct mask *m = &masks[k];
                char what[40];

                memset(out, 0xC3, sizeof out);
                model_vld(expect, pre, src, step, m, merging, 0);
                vld_fns[merging][lg](out, pre, src, m->lo, m->hi);
                snprintf(what, sizeof what, "vld %s", mode);
                check(what, step, m->name, out, expect);

                if (vlde_fns[merging][lg]) {
                    memset(out, 0xC3, sizeof out);
                    model_vld(expect, pre, src, step, m, merging, 1);
                    vlde_fns[merging][lg](out, pre, src, m->lo, m->hi);
                    snprintf(what, sizeof what, "vlde %s", mode);
                    check(what, step, m->name, out, expect);
                }

                memset(out, 0xC3, sizeof out);
                model_vldd(expect, pre, src, step, m, merging);
                vldd_fns[merging][lg](out, pre, src, m->lo, m->hi);
                snprintf(what, sizeof what, "vldd %s", mode);
                check(what, step, m->name, out, expect);

                for (uint64_t stride = 1; stride <= STRIDE_MAX; stride++) {
                    memset(out, 0xC3, sizeof out);
                    model_vlds(expect, pre, wide_src, step, m, merging, stride);
                    vlds_fns[merging][lg](out, pre, wide_src, m->lo, m->hi,
                                          stride);
                    snprintf(what, sizeof what, "vlds %s stride=%llu", mode,
                             (unsigned long long)stride);
                    check(what, step, m->name, out, expect);
                }
            }
        }
    }
}

static uint8_t *map_pages(unsigned n, int prot)
{
    void *p = mmap(NULL, (size_t)n * 4096, prot,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (p == MAP_FAILED) {
        printf("FAIL mmap: %s\n", strerror(errno));
        exit(1);
    }
    return p;
}

/*
 * A load straddling a page boundary takes the per-element fallback, because
 * probe_access() will not hand back a host pointer for a range spanning two
 * pages.  Same operands, same answer as the fast path above.  The base sits 64
 * bytes short of the boundary, so every mask whose span reaches past byte 64
 * -- most of the table -- crosses.
 */
static void test_page_crossing(void)
{
    uint8_t *pages = map_pages(2, PROT_READ | PROT_WRITE);
    uint8_t *from = pages + 4096 - 64;

    fill(pages, 2 * 4096, 11);
    fill(pre, sizeof pre, 0x5A);

    for (unsigned merging = 0; merging < 2; merging++) {
        const char *mode = merging ? "merge" : "zero";

        for (int lg = 0; lg < 4; lg++) {
            unsigned step = 1u << lg;

            for (unsigned k = 0; k < N_MASKS; k++) {
                const struct mask *m = &masks[k];
                char what[40];

                memset(out, 0xC3, sizeof out);
                model_vld(expect, pre, from, step, m, merging, 0);
                vld_fns[merging][lg](out, pre, from, m->lo, m->hi);
                snprintf(what, sizeof what, "vld %s crossing", mode);
                check(what, step, m->name, out, expect);

                memset(out, 0xC3, sizeof out);
                model_vldd(expect, pre, from, step, m, merging);
                vldd_fns[merging][lg](out, pre, from, m->lo, m->hi);
                snprintf(what, sizeof what, "vldd %s crossing", mode);
                check(what, step, m->name, out, expect);
            }
        }
    }

    munmap(pages, 2 * 4096);
}

static sigjmp_buf fault_resume;
static _Alignas(VBYTES) uint8_t fault_capture[VBYTES];

/*
 * Read the destination register back from inside the handler.  A guest signal
 * handler is entered with the guest register state the faulting instruction
 * left, so this is v0 exactly as the faulting load left it -- which is the
 * whole question.  It has to be the first thing the handler does, before the
 * compiler can find another use for v0.
 */
static void on_sigsegv(int sig)
{
    __asm__ __volatile__("vst [%[out]], p0, b0\n\t"
                         : : [out] "r"(fault_capture) : "memory");
    siglongjmp(fault_resume, 1);
}

/*
 * All-or-nothing: a load whose span reaches an inaccessible page must leave the
 * destination register exactly as it was, including the lanes that lie in the
 * mapped part.  Without the probe-before-read pass (or, on the fallback path,
 * the scratch register) the destination would come back partially overwritten.
 *
 * Two shapes, both of which must fault before touching the register:
 *   "all"  spans both pages, so the probe walks page by page and dies on the
 *          second -- the case that used to be covered by the scratch commit
 *   "at64" has its one active lane wholly inside the dead page, so the span is
 *          a single page and the single-page probe is what has to fault
 */
static void test_fault_atomicity(void)
{
    static const struct mask reaching[] = {
        { ~0ull, ~0ull, "all"  },
        { 0,     1,     "at64" },
    };
    uint8_t *pages = map_pages(2, PROT_READ | PROT_WRITE);
    uint8_t *from = pages + 4096 - 64;
    struct sigaction sa, old;

    fill(pages, 2 * 4096, 17);
    if (mprotect(pages + 4096, 4096, PROT_NONE) != 0) {
        printf("FAIL mprotect: %s\n", strerror(errno));
        failures++;
        return;
    }

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigsegv;
    sa.sa_flags = SA_NODEFER;
    sigaction(SIGSEGV, &sa, &old);

    for (unsigned merging = 0; merging < 2; merging++) {
        const char *mode = merging ? "merge" : "zero";

        for (int lg = 0; lg < 4; lg++) {
            unsigned step = 1u << lg;

            for (unsigned k = 0; k < 2; k++) {
                const struct mask *m = &reaching[k];
                const vld_fn fns[2] = { vld_fns[merging][lg],
                                        vldd_fns[merging][lg] };
                static const char *const names[2] = { "vld", "vldd" };

                for (unsigned f = 0; f < 2; f++) {
                    char what[40];
                    int faulted = 0;

                    fill(pre, sizeof pre, 0xA5);
                    memset(fault_capture, 0xC3, sizeof fault_capture);

                    if (sigsetjmp(fault_resume, 1) == 0) {
                        fns[f](out, pre, from, m->lo, m->hi);
                    } else {
                        faulted = 1;
                    }

                    if (!faulted) {
                        printf("FAIL %s %s step=%u mask=%s: load reaching an "
                               "unmapped page did not fault\n",
                               names[f], mode, step, m->name);
                        failures++;
                        continue;
                    }
                    snprintf(what, sizeof what, "%s %s fault", names[f], mode);
                    check(what, step, m->name, fault_capture, pre);
                }
            }
        }
    }

    sigaction(SIGSEGV, &old, NULL);
    mprotect(pages + 4096, 4096, PROT_READ | PROT_WRITE);
    munmap(pages, 2 * 4096);
}

int main(void)
{
    test_values();
    test_page_crossing();
    test_fault_atomicity();

    if (failures) {
        printf("FAILED: %d\n", failures);
        return 1;
    }
    printf("OK: masked loads agree across fast path, fallback and fault\n");
    return 0;
}
