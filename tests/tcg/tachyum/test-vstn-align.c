/*
 * Tachyum xvst<n> / xvsta<n> fixed-size vector store alignment test.
 *
 * The maskless fixed-size vector transfers move a constant 16, 32, 64 or 128
 * bytes, and each one comes in two forms: xvst<n>, which requires the base to
 * carry the named element view's natural alignment, and xvsta<n>, which
 * requires the whole transfer's alignment.  Both requirements belong to the
 * base address, so the translator puts them on the first chunk of the copy.
 *
 * On the store side it used to put them on the *register read* instead, where
 * read_vec_element() drops MO_ALIGN_* on the floor -- so every one of these
 * stores accepted every base, while the xvld<n>/xvlda<n> twins faulted.
 * Nothing in a passing store's result reveals a missing check, so only a test
 * that requires the fault can hold it down; that is what this file is for.
 *
 * xvsta128 is the one deliberate gap: MemOp has no MO_ALIGN_128, so the
 * translator asks for MO_ALIGN_64 and a 64-byte-aligned base is accepted.  It
 * is checked against its load twin rather than against a literal, so the case
 * stays honest the day MO_ALIGN_128 arrives.
 *
 * The transfers here are all no wider than the live vector.  A transfer wider
 * than it indexes register lanes through vec_reg_offset()'s modulo and wraps
 * back to lane 0, which is its own question -- not this test's.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   xvst<n>   [Ra], Bd     PROTO_ROB      -- element view names the alignment
 *   xvsta<n>  [Ra], Vd     PROTO_RO16V    -- whole-transfer alignment
 *   xvld<n>   Bd, [Ra]     PROTO_VRO16    -- the load twins
 *   xvlda<n>  Vd, [Ra]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MAX_XFER 128            /* widest fixed-size transfer, in bytes */
#define BUF_BYTES 512

#define FILL 0xA5   /* pre-fill: "this location was not written" */

static _Alignas(MAX_XFER) unsigned char src[MAX_XFER];
static _Alignas(MAX_XFER) unsigned char buf[BUF_BYTES];
static unsigned char want[BUF_BYTES];

static int failures;

/*
 * One store and one load per (size, view).  The vector is seeded from src
 * through the matching fixed-size load, so a round-trip must reproduce src
 * exactly -- the store cannot be checked against a register the test has no
 * other way to name.  These loads zero the lanes past the transfer, so the
 * bytes the store then writes are src's for the whole width.
 */
#define GEN_STORE(n, sfx, view)                                         \
    static void st_##n##_##sfx(void *to)                                \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "xvld" #n " b0, [%[src]]\n\t"                               \
            "xvst" #n " [%[to]], " view "0\n\t"                         \
            : : [to] "r"(to), [src] "r"(src) : "v0", "memory");         \
    }

#define GEN_ALIGNED_STORE(n)                                            \
    static void st_##n##_a(void *to)                                    \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "xvld" #n "  b0, [%[src]]\n\t"                              \
            "xvsta" #n " [%[to]], v0\n\t"                               \
            : : [to] "r"(to), [src] "r"(src) : "v0", "memory");         \
    }

#define GEN_ALIGNED_LOAD(n)                                             \
    static void ld_##n##_a(const void *from)                            \
    {                                                                   \
        __asm__ __volatile__(                                           \
            "xvlda" #n " v0, [%[from]]\n\t"                             \
            : : [from] "r"(from) : "v0", "memory");                     \
    }

GEN_ALIGNED_STORE(16) GEN_ALIGNED_STORE(32)
GEN_ALIGNED_STORE(64) GEN_ALIGNED_STORE(128)

GEN_ALIGNED_LOAD(128)

GEN_STORE(16, b, "b") GEN_STORE(16, h, "h")
GEN_STORE(16, w, "w") GEN_STORE(16, l, "l")

GEN_STORE(64, b, "b") GEN_STORE(64, h, "h")
GEN_STORE(64, w, "w") GEN_STORE(64, l, "l")

typedef void store_fn(void *addr);
typedef void load_fn(const void *addr);

static sigjmp_buf fault_resume;

static void on_fault(int sig)
{
    siglongjmp(fault_resume, 1);
}

/* Evaluate `call`, yielding 1 if it took an alignment fault. */
#define DID_FAULT(call)                                                 \
    ({                                                                  \
        struct sigaction sa, old_bus, old_segv;                         \
        int faulted = 0;                                                \
                                                                        \
        memset(&sa, 0, sizeof sa);                                      \
        sa.sa_handler = on_fault;                                       \
        sa.sa_flags = SA_NODEFER;                                       \
        sigaction(SIGBUS, &sa, &old_bus);                               \
        sigaction(SIGSEGV, &sa, &old_segv);                             \
        if (sigsetjmp(fault_resume, 1) == 0) {                          \
            call;                                                       \
        } else {                                                        \
            faulted = 1;                                                \
        }                                                               \
        sigaction(SIGBUS, &old_bus, NULL);                              \
        sigaction(SIGSEGV, &old_segv, NULL);                            \
        faulted;                                                        \
    })

/* A rejected store must have written nothing: the check precedes the copy. */
static void expect_untouched(const char *what, unsigned off)
{
    if (memcmp(buf, want, sizeof buf)) {
        printf("FAIL %s at +%u: rejected store wrote to memory\n", what, off);
        failures++;
    }
}

/* An accepted store is a plain byte copy of the loaded vector. */
static void expect_copy(const char *what, unsigned off, unsigned xfer)
{
    if (memcmp(buf + off, src, xfer)) {
        printf("FAIL %s at +%u: wrong bytes stored\n", what, off);
        failures++;
    }
}

static void arm(unsigned off, unsigned xfer)
{
    memset(buf, FILL, sizeof buf);
    memset(want, FILL, sizeof want);
    memcpy(want + off, src, xfer);
}

static void check_rejects(const char *what, unsigned off, unsigned xfer,
                          store_fn *store)
{
    arm(off, xfer);
    memset(want + off, FILL, xfer);     /* nothing may land */

    if (!DID_FAULT(store(buf + off))) {
        printf("FAIL %s at +%u: misaligned store was accepted\n", what, off);
        failures++;
        return;
    }
    expect_untouched(what, off);
}

static void check_accepts(const char *what, unsigned off, unsigned xfer,
                          store_fn *store)
{
    arm(off, xfer);

    if (DID_FAULT(store(buf + off))) {
        printf("FAIL %s at +%u: legal base was rejected\n", what, off);
        failures++;
        return;
    }
    expect_copy(what, off, xfer);
}

/*
 * The store and its load twin must accept the same bases.  Used where the
 * requirement the translator asks for is not the architectural one -- the load
 * is then the only statement of what it currently is.
 */
static void check_agrees(const char *what, unsigned off, unsigned xfer,
                         store_fn *store, load_fn *load)
{
    int st_faulted, ld_faulted;

    arm(off, xfer);

    st_faulted = DID_FAULT(store(buf + off));
    ld_faulted = DID_FAULT(load(buf + off));

    if (st_faulted != ld_faulted) {
        printf("FAIL %s at +%u: store %s but load %s\n", what, off,
               st_faulted ? "faulted" : "did not fault",
               ld_faulted ? "faulted" : "did not fault");
        failures++;
        return;
    }
    if (st_faulted) {
        memset(want + off, FILL, xfer);
        expect_untouched(what, off);
    } else {
        expect_copy(what, off, xfer);
    }
}

int main(void)
{
    for (unsigned i = 0; i < sizeof src; i++) {
        src[i] = (unsigned char)(0x11 * (i & 7) + i);
    }

    /*
     * ---- xvsta<n>: the transfer's own alignment.  buf is MAX_XFER-aligned,
     * so an offset is legal exactly when it is a multiple of the requirement.
     */
    check_accepts("xvsta16",  0,  16,  st_16_a);
    check_accepts("xvsta16",  16, 16,  st_16_a);
    check_rejects("xvsta16",  1,  16,  st_16_a);
    check_rejects("xvsta16",  8,  16,  st_16_a);

    check_accepts("xvsta32",  0,  32,  st_32_a);
    check_accepts("xvsta32",  32, 32,  st_32_a);
    check_rejects("xvsta32",  16, 32,  st_32_a);

    check_accepts("xvsta64",  0,  64,  st_64_a);
    check_accepts("xvsta64",  64, 64,  st_64_a);
    check_rejects("xvsta64",  32, 64,  st_64_a);

    /*
     * xvsta128 asks for MO_ALIGN_64, not 128 -- MemOp has no MO_ALIGN_128 yet,
     * and the load twin has the same gap.
     */
    check_agrees("xvsta128",  0,  128, st_128_a, ld_128_a);
    check_agrees("xvsta128",  64, 128, st_128_a, ld_128_a);
    check_agrees("xvsta128",  32, 128, st_128_a, ld_128_a);

    /*
     * ---- xvst<n>: the element view names the requirement, so a base that is
     * element-aligned must be accepted however badly it suits the chunks the
     * copy is actually made of.
     */
    check_accepts("xvst16 b", 1,  16,  st_16_b);
    check_accepts("xvst16 b", 7,  16,  st_16_b);
    check_accepts("xvst16 h", 2,  16,  st_16_h);
    check_accepts("xvst16 h", 14, 16,  st_16_h);
    check_accepts("xvst16 w", 4,  16,  st_16_w);
    check_accepts("xvst16 l", 8,  16,  st_16_l);

    check_rejects("xvst16 h", 1,  16,  st_16_h);
    check_rejects("xvst16 w", 2,  16,  st_16_w);
    check_rejects("xvst16 l", 4,  16,  st_16_l);

    /* The same at a width that actually runs the chunk loop. */
    check_accepts("xvst64 b", 1,  64,  st_64_b);
    check_accepts("xvst64 h", 2,  64,  st_64_h);
    check_accepts("xvst64 w", 4,  64,  st_64_w);
    check_accepts("xvst64 l", 8,  64,  st_64_l);

    check_rejects("xvst64 h", 1,  64,  st_64_h);
    check_rejects("xvst64 w", 2,  64,  st_64_w);
    check_rejects("xvst64 l", 4,  64,  st_64_l);

    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all xvst<n>/xvsta<n> alignment checks passed\n");
    return 0;
}
