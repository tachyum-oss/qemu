/*
 * Tachyum vector-gather fault/replay test -- issue #447.
 *
 * A gather takes one address per lane out of an index vector, so any lane can
 * fault on its own and the ones before it have already been loaded.  A faulting
 * instruction is restarted from the beginning once the fault is handled, so a
 * partially committed destination is only harmless while the destination and
 * the index vector are different registers: replaying then recomputes the same
 * addresses out of the same indices.
 *
 *     vgthr  Wd, Pp, [Rb, Wa]      with Wd == Wa
 *
 * is the case that is not harmless, and it is a natural allocation -- the index
 * vector is usually dead once the gather has read it.  Committing lanes as they
 * arrive overwrites the indices of the lanes already done, and the replay then
 * gathers those lanes from addresses computed out of *data*.  The fix is the
 * same all-or-nothing shape the contiguous loads (vld/vldd) already had: stage
 * the lanes and commit once, so a lane that faults leaves the destination -- and
 * therefore the index vector -- exactly as it was.
 *
 * The test arms the second of two pages PROT_NONE and points odd lanes at it,
 * so lane 1 faults with lane 0 already gathered.  The SIGSEGV handler drops the
 * protection and returns, which restarts the gather; a correct implementation
 * then produces the same result as the unfaulting run.
 *
 * To keep a mis-replay diagnosable rather than merely fatal, every element of
 * the region holds the byte offset of the *next* element.  A destination lane
 * that leaked into the index vector is therefore still a valid offset into the
 * region -- the replay reads one element too far and reports a wrong value,
 * instead of faulting somewhere unmapped.  The handler still counts faults and
 * bails out if the gather starts wandering.
 *
 * Both predication paths are covered: unpredicated (p0) gathers expand to
 * inline TCG in translate.c, predicated ones go to the vgthr helper.  In
 * zeroing mode the inactive lanes are a partial commit of their own -- they
 * write 0 over the index they are indexed by -- so the predicated path is
 * exposed twice over.
 */

#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* Widest vector = 1024 bits = 128 bytes. */
#define VBYTES 128

static int failures;

/* Runtime vector width in bytes: vld/vst move exactly env->vec_size bytes. */
static unsigned vec_bytes(void)
{
    _Alignas(VBYTES) unsigned char ones[VBYTES], buf[VBYTES];
    unsigned n = 0;

    memset(ones, 0xff, sizeof ones);
    memset(buf, 0, sizeof buf);
    __asm__ __volatile__(
        "vld b0, p0, [%[src]]\n\t"
        "vst [%[dst]], p0, b0\n\t"
        : : [dst] "r"(buf), [src] "r"(ones) : "memory", "v0");
    while (n < VBYTES && buf[n]) {
        n++;
    }
    return n;
}

/*
 * Gather stubs.  `view' is the data element view letter and selects the opcode;
 * `iview' is how the index register has to be spelled -- w for the b/h/w views
 * and l for the l view, which is what the PROTO_ tables tie the operand to.
 *
 * The _ALIAS forms gather into the register that holds the indices (v0), the
 * plain ones into a second register (v0 <- v1) and are the control: their
 * replay is idempotent whatever the commit order is, so they must be unaffected
 * by a fault either way.
 */
#define GEN_GTHR_ALIAS(name, view, iview)                                     \
    static void name(void *out, const void *base, const void *idx)            \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld   b0, p0, [%[idx]]\n\t"                                      \
            "vgthr " #view "0, p0, [%[base], " #iview "0]\n\t"                 \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [base] "r"(base), [idx] "r"(idx)              \
            : "memory", "v0");                                                \
    }

#define GEN_GTHR_PLAIN(name, view, iview)                                     \
    static void name(void *out, const void *base, const void *idx)            \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "vld   b1, p0, [%[idx]]\n\t"                                      \
            "vgthr " #view "0, p0, [%[base], " #iview "1]\n\t"                 \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [base] "r"(base), [idx] "r"(idx)              \
            : "memory", "v0", "v1");                                          \
    }

#define GEN_GTHR_ALIAS_P7(name, view, iview)                                  \
    static void name(void *out, const void *base, const void *idx,            \
                     unsigned long pmask)                                     \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "pmov  p7, %[pm]\n\t"                                             \
            "vld   b0, p0, [%[idx]]\n\t"                                      \
            "vgthr " #view "0, p7, [%[base], " #iview "0]\n\t"                 \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [base] "r"(base), [idx] "r"(idx),             \
                [pm] "r"(pmask)                                               \
            : "memory", "v0", "p7");                                          \
    }

#define GEN_GTHR_PLAIN_P7(name, view, iview)                                  \
    static void name(void *out, const void *base, const void *idx,            \
                     unsigned long pmask)                                     \
    {                                                                         \
        __asm__ __volatile__(                                                 \
            "pmov  p7, %[pm]\n\t"                                             \
            "vld   b1, p0, [%[idx]]\n\t"                                      \
            "vgthr " #view "0, p7, [%[base], " #iview "1]\n\t"                 \
            "vst   [%[out]], p0, b0\n\t"                                      \
            : : [out] "r"(out), [base] "r"(base), [idx] "r"(idx),             \
                [pm] "r"(pmask)                                               \
            : "memory", "v0", "v1", "p7");                                    \
    }

#define GEN_VIEW(view, iview)                                                 \
    GEN_GTHR_ALIAS(gthr_alias_##view, view, iview)                            \
    GEN_GTHR_PLAIN(gthr_plain_##view, view, iview)                            \
    GEN_GTHR_ALIAS_P7(gthr_alias_p7_##view, view, iview)                      \
    GEN_GTHR_PLAIN_P7(gthr_plain_p7_##view, view, iview)

GEN_VIEW(b, w)
GEN_VIEW(h, w)
GEN_VIEW(w, w)
GEN_VIEW(l, l)

typedef void (*gthr_fn)(void *out, const void *base, const void *idx);
typedef void (*gthr_p7_fn)(void *out, const void *base, const void *idx,
                           unsigned long pmask);

static const struct view {
    const char *tag;
    unsigned elsz;              /* data element size */
    unsigned isz;               /* index element size -- 4 except for l */
    gthr_fn alias, plain;
    gthr_p7_fn alias_p7, plain_p7;
} views[] = {
    { "b", 1, 4, gthr_alias_b, gthr_plain_b, gthr_alias_p7_b, gthr_plain_p7_b },
    { "h", 2, 4, gthr_alias_h, gthr_plain_h, gthr_alias_p7_h, gthr_plain_p7_h },
    { "w", 4, 4, gthr_alias_w, gthr_plain_w, gthr_alias_p7_w, gthr_plain_p7_w },
    { "l", 8, 8, gthr_alias_l, gthr_plain_l, gthr_alias_p7_l, gthr_plain_p7_l },
};

/* Little-endian element accessors over a raw buffer. */
static uint64_t rd(const void *p, unsigned i, unsigned elsz)
{
    uint64_t v = 0;

    memcpy(&v, (const unsigned char *)p + i * elsz, elsz);
    return v;
}

static void wr(void *p, unsigned i, unsigned elsz, uint64_t v)
{
    memcpy((unsigned char *)p + i * elsz, &v, elsz);
}

static uint64_t mask_to(unsigned elsz, uint64_t v)
{
    return elsz == 8 ? v : v & ((1ull << (8 * elsz)) - 1);
}

/*
 * Element j holds the byte offset of element j + 1, truncated to the element.
 * The value of a gathered lane is therefore itself a legal index, one element
 * past the one it came from -- see the header comment.
 */
static uint64_t payload(unsigned j, unsigned elsz)
{
    return mask_to(elsz, (uint64_t)(j + 1) * elsz);
}

static void check(const char *op, const char *tag, unsigned i,
                  uint64_t got, uint64_t exp)
{
    if (got != exp) {
        printf("%s.%s lane %-3u : 0x%016llx (exp 0x%016llx) FAIL\n",
               op, tag, i, (unsigned long long)got, (unsigned long long)exp);
        failures++;
    }
}

/*
 * Predicate bit layout (target/tachyum/predicate.h): lane i sits at bit
 * i * isz, the predicate following the index lane rather than the data
 * element.  pmov fills only the low 64 bits, so lanes from bit 64 up are
 * unselected however the mask is spelled.
 */
static int selected(unsigned i, unsigned isz)
{
    return i * isz < 64;
}

/* The armed page and the fault bookkeeping shared with the handler. */
static size_t page_size;
static unsigned char *guard;
static volatile int faults;

#define MAX_FAULTS 4

static void segv_handler(int sig, siginfo_t *si, void *uc)
{
    unsigned char *a = si->si_addr;

    (void)sig;
    (void)uc;

    /*
     * A fault anywhere but the one page this test armed means the gather is
     * addressing out of data it has already gathered -- which is the bug, in
     * the form where the leaked index does not happen to stay inside the
     * region.  There is nothing to unprotect and returning would spin on the
     * same address, so report and quit.
     */
    if (a < guard || a >= guard + page_size || ++faults > MAX_FAULTS) {
        static const char msg[] =
            "FAILED: gather faulted outside the armed page -- an aliased "
            "index vector was clobbered before the replay\n";

        write(STDOUT_FILENO, msg, sizeof msg - 1);
        _exit(1);
    }
    mprotect(guard, page_size, PROT_READ | PROT_WRITE);
}

/*
 * Lane i addresses element e(i): even lanes land in the first page, odd ones in
 * the armed second page.  So the first fault is lane 1, with lane 0 already
 * gathered -- the smallest partial commit that can corrupt an aliased index
 * vector.
 */
static unsigned lane_elem(unsigned i, unsigned elsz)
{
    return (i & 1) ? (unsigned)(page_size / elsz) + i : i;
}

static void fill_region(unsigned char *region, unsigned elsz)
{
    for (unsigned j = 0; j < 2 * page_size / elsz; j++) {
        wr(region, j, elsz, payload(j, elsz));
    }
}

static void arm(void)
{
    faults = 0;
    mprotect(guard, page_size, PROT_NONE);
}

/* Every case runs twice: once unfaulting, once with the second page armed. */
static void run_case(const struct view *V, const char *op, unsigned vb,
                     gthr_fn g, gthr_p7_fn g7, unsigned long pmask,
                     unsigned char *region, const void *idx, int predicated)
{
    _Alignas(VBYTES) unsigned char out[VBYTES];
    const unsigned lanes = vb / V->isz;
    const unsigned nd = vb / V->elsz;

    for (int armed = 0; armed < 2; armed++) {
        char what[64];

        snprintf(what, sizeof what, "%s%s", op, armed ? "/fault" : "");
        memset(out, 0xff, sizeof out);
        if (armed) {
            arm();
        }
        if (predicated) {
            g7(out, region, idx, pmask);
        } else {
            g(out, region, idx);
        }

        if (armed && faults == 0) {
            printf("%s.%s: armed page was never touched -- test is not "
                   "exercising the fault path\n", what, V->tag);
            failures++;
        }

        for (unsigned i = 0; i < lanes; i++) {
            uint64_t exp = 0;

            if (!predicated || selected(i, V->isz)) {
                exp = payload(lane_elem(i, V->elsz), V->elsz);
            }
            check(what, V->tag, i, rd(out, i, V->elsz), exp);
        }
        /* data elements with no index lane behind them read as 0 */
        for (unsigned i = lanes; i < nd; i++) {
            check(what, V->tag, i, rd(out, i, V->elsz), 0);
        }
    }
}

int main(void)
{
    _Alignas(VBYTES) unsigned char idx[VBYTES];
    const unsigned vb = vec_bytes();
    struct sigaction sa;
    unsigned char *region;

    page_size = sysconf(_SC_PAGESIZE);
    printf("vector width: %u bytes, page size: %zu bytes\n", vb, page_size);

    region = mmap(NULL, 2 * page_size, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (region == MAP_FAILED) {
        perror("mmap");
        return 2;
    }
    guard = region + page_size;

    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = segv_handler;
    sa.sa_flags = SA_SIGINFO;
    if (sigaction(SIGSEGV, &sa, NULL) < 0) {
        perror("sigaction");
        return 2;
    }

    for (unsigned v = 0; v < 4; v++) {
        const struct view *V = &views[v];

        fill_region(region, V->elsz);
        for (unsigned i = 0; i < VBYTES / V->isz; i++) {
            wr(idx, i, V->isz,
               (uint64_t)lane_elem(i, V->elsz) * V->elsz);
        }

        run_case(V, "vgthr/alias", vb, V->alias, NULL, 0, region, idx, 0);
        run_case(V, "vgthr", vb, V->plain, NULL, 0, region, idx, 0);
        run_case(V, "vgthr/alias/p7", vb, NULL, V->alias_p7, ~0UL,
                 region, idx, 1);
        run_case(V, "vgthr/p7", vb, NULL, V->plain_p7, ~0UL,
                 region, idx, 1);
    }

    if (failures) {
        printf("FAILED: %d case(s)\n", failures);
        return 1;
    }
    printf("OK\n");
    return 0;
}
