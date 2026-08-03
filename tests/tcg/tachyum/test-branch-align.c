/*
 * Indirect branches enforce 4-byte alignment on their target (issue #450).
 *
 * Direct branches cannot get this wrong -- their targets are aligned to 8 or 16
 * bytes by opcode construction.  An indirect branch takes its target from a
 * register or from memory, so nothing stops a guest handing it an address with
 * the low bits set.  Prodigy rejects such a target with an instruction-fetch
 * alignment fault (V_UNALGN/F_UNALGN_I) at the branch, rather than fetching and
 * decoding a word from the unaligned address; under linux-user that arrives as
 * SIGBUS/BUS_ADRALN with the rejected target as si_addr.
 *
 * Two things are checked, and the second matters as much as the first:
 *
 *   - a target with either low bit set faults, for every way the target can be
 *     formed -- a register (jmpr, jsrr), a loaded memory word (jmpl [rA+0]),
 *     the pc-relative sum (jmprel) and the link register (ret, ret0), which are
 *     the distinct sites the translator has to check;
 *
 *   - a 4- or 8-byte aligned target that is *not* 16-byte aligned still works.
 *     Only 4 bytes are architecturally required; landing mid-group is merely
 *     slow (it always mispredicts), so a check that rounded up to the 16-byte
 *     group would break working code.
 *
 * The faulting probes clobber the link register or land nowhere, so they can
 * only be entered once and never return -- the SIGBUS handler longjmps out.
 * That is also why the aligned half uses only the two non-linking register
 * forms: every other test in the suite already returns through ret constantly.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Where the incoming arguments live and where a return value goes are the two
 * things that differ between lp64-flat and lp64-rw (see test-clone3.c).
 */
#ifdef __TACHYUM_ABI_LP64_RW__
#define TAKE_ARG0   "\tmov r4, r8\n"
#define ORET        "r8"
#else
#define TAKE_ARG0   "\tmov r4, r24\n"
#define ORET        "r24"
#endif

/*
 * Where RET takes its target from is the third ABI difference, and it is not
 * a register-naming one.  Flat: the live r15, so staging a bad target is one
 * mov.  Register windows: RET first restores r8-r23 from the frame the
 * entering JSR pushed -- sixteen ascending 8-byte slots ending at CSR.RSP, so
 * the saved r15 sits at RSP - (24-15)*8 -- and branches to the *restored*
 * r15; a mov to the live r15 is dead, and the probe would just return
 * normally (which is exactly how this test failed on the rw-abi CI job).
 * Corrupting the frame slot is also the only way a real rw program can reach
 * RET with a bad target.  Nothing needs undoing on the escape path: the
 * alignment fault itself rolls the pop back, and the frame -- corrupt slot
 * and all -- dies when the siglongjmp unwinds past it.
 */
#ifdef __TACHYUM_ABI_LP64_RW__
#define STAGE_RET_TARGET  "mfs r3, rsp\n\tadd r3, -128\n\tstl [r3 + 56], r4\n"
#else
#define STAGE_RET_TARGET  "mov r15, r4\n"
#endif

/*
 * One probe per way a target is formed.  The branch under test is placed first
 * in its own 16-byte group, so its address is a known-aligned base for the
 * jmprel form, and the group is padded out after it -- which a linking branch
 * requires anyway.
 */
#define PROBE(name, insn)                                                     \
    "\t.balign 16\n"                                                          \
    "\t.globl " #name "\n"                                                    \
    "\t.type  " #name ", %function\n"                                         \
    #name ":\n"                                                               \
    TAKE_ARG0                                                                 \
    "\t.balign 16\n"                                                          \
    "\t.globl " #name "_site\n"                                               \
    #name "_site:\n"                                                          \
    "\t" insn "\n"                                                            \
    "\t.balign 16\n"                                                          \
    "\t.size " #name ", .-" #name "\n"

__asm__(
    "\t.text\n"

    /*
     * The aligned-landing targets.  Each is a li/ret pair, so entering one
     * returns its own token and nothing falls through into the next.  ba_land8
     * sits 8 bytes into its group and ba_land4_lo 4 bytes into its own; the C
     * side checks those offsets rather than trusting them.
     */
    "\t.balign 16\n"
    "\t.globl ba_land0\n"
    "ba_land0:\n"
    "\tli " ORET ", 10\n"
    "\tret\n"
    "\t.globl ba_land8\n"
    "ba_land8:\n"
    "\tli " ORET ", 18\n"
    "\tret\n"

    "\t.balign 16\n"
    "\t.globl ba_land4\n"
    "ba_land4:\n"
    "\tret\n"
    "\t.globl ba_land4_lo\n"
    "ba_land4_lo:\n"
    "\tli " ORET ", 24\n"
    "\tret\n"

    /* target straight out of a register */
    PROBE(ba_jmpr,   "jmpr r4")
    PROBE(ba_jsrr,   "jsrr r4")

    /* target loaded from memory: r4 points at the word holding it */
    PROBE(ba_jmpm,   "jmpl [r4+0]")

    /* target is r4 plus the address of the jmprel itself */
    PROBE(ba_jmprel, "jmprel r4")

    /*
     * Target is the link register.  RET0 reads the live r15 under both ABIs
     * (it never pops); RET's staging is ABI-split, see STAGE_RET_TARGET.
     */
    PROBE(ba_ret0,   "mov r15, r4\n\tret0")
    PROBE(ba_ret,    STAGE_RET_TARGET "\tret")
);

extern long ba_jmpr(long), ba_jsrr(long), ba_jmpm(long);
extern long ba_jmprel(long), ba_ret0(long), ba_ret(long);

/* The address of the branch instruction, which is jmprel's own pc base. */
extern char ba_jmprel_site[];

extern char ba_land0[], ba_land8[], ba_land4[], ba_land4_lo[];

/* The word jmpl [rA+0] loads its target from. */
static uint64_t slot;

static int failures;
static sigjmp_buf escape;

/* Written in the handler and read after the longjmp, so genuinely volatile. */
static volatile int caught_signo;
static volatile int caught_code;
static volatile uintptr_t caught_addr;

static void on_fault(int signo, siginfo_t *si, void *uc)
{
    caught_signo = signo;
    caught_code = si->si_code;
    caught_addr = (uintptr_t)si->si_addr;
    siglongjmp(escape, 1);
}

static void fail(const char *what, const char *why)
{
    printf("%-32s : FAIL (%s)\n", what, why);
    failures++;
}

/*
 * Run one probe that is expected to fault, and check it faulted the right way.
 * `arg` is whatever the probe wants in r4; `target` is the address the branch
 * should have rejected, which is what si_addr must report.
 */
static void expect_fault(const char *what, long (*probe)(long), long arg,
                         uintptr_t target)
{
    char why[128];

    caught_signo = 0;
    if (sigsetjmp(escape, 1) == 0) {
        long got = probe(arg);

        snprintf(why, sizeof(why), "no fault, returned %ld", got);
        fail(what, why);
        return;
    }

    if (caught_signo != SIGBUS) {
        snprintf(why, sizeof(why), "got signal %d, want SIGBUS", caught_signo);
        fail(what, why);
    } else if (caught_code != BUS_ADRALN) {
        snprintf(why, sizeof(why), "si_code %d, want BUS_ADRALN (%d)",
                 caught_code, BUS_ADRALN);
        fail(what, why);
    } else if (caught_addr != target) {
        snprintf(why, sizeof(why), "si_addr 0x%lx, want 0x%lx",
                 (unsigned long)caught_addr, (unsigned long)target);
        fail(what, why);
    } else {
        printf("%-32s : PASS (SIGBUS/BUS_ADRALN at 0x%lx)\n", what,
               (unsigned long)target);
        return;
    }
}

/* Run one probe that is expected to land, and check where it landed. */
static void expect_land(const char *what, long (*probe)(long), long arg,
                        long want)
{
    char why[128];
    long got;

    caught_signo = 0;
    if (sigsetjmp(escape, 1) != 0) {
        snprintf(why, sizeof(why), "faulted with signal %d", caught_signo);
        fail(what, why);
        return;
    }

    got = probe(arg);
    if (got != want) {
        snprintf(why, sizeof(why), "returned %ld, want %ld", got, want);
        fail(what, why);
        return;
    }
    printf("%-32s : PASS (landed, returned %ld)\n", what, got);
}

/* Every probe, aimed at `target`. */
static void sweep(uintptr_t target)
{
    char what[64];
    static const struct {
        const char *name;
        long (*probe)(long);
    } reg_forms[] = {
        { "jmpr rA",     ba_jmpr },
        { "jsrr rA",     ba_jsrr },
        { "ret0 (r15)",  ba_ret0 },
        { "ret (r15)",   ba_ret  },
    };
    size_t i;

    for (i = 0; i < sizeof(reg_forms) / sizeof(reg_forms[0]); i++) {
        snprintf(what, sizeof(what), "%s -> 0x%lx", reg_forms[i].name,
                 (unsigned long)target);
        expect_fault(what, reg_forms[i].probe, (long)target, target);
    }

    slot = target;
    snprintf(what, sizeof(what), "jmpl [rA+0] -> 0x%lx", (unsigned long)target);
    expect_fault(what, ba_jmpm, (long)&slot, target);

    snprintf(what, sizeof(what), "jmprel rA -> 0x%lx", (unsigned long)target);
    expect_fault(what, ba_jmprel,
                 (long)(target - (uintptr_t)ba_jmprel_site), target);
}

int main(void)
{
    struct sigaction sa;
    uintptr_t pad = (uintptr_t)ba_land0;
    int bit;

    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGBUS, &sa, NULL) || sigaction(SIGSEGV, &sa, NULL) ||
        sigaction(SIGILL, &sa, NULL)) {
        perror("sigaction");
        return 1;
    }

    /*
     * The aligned half only means anything if the landing pads really do sit
     * where the layout above says.  Check that before relying on it.
     */
    if ((uintptr_t)ba_land8 - (uintptr_t)ba_land0 != 8) {
        fail("layout: ba_land8 at +8", "unexpected instruction sizes");
    } else {
        expect_land("jmpr rA -> pad+0 (16B)", ba_jmpr, (long)ba_land0, 10);
        expect_land("jmpr rA -> pad+8 (8B)", ba_jmpr, (long)ba_land8, 18);
        slot = (uintptr_t)ba_land8;
        expect_land("jmpl [rA+0] -> pad+8 (8B)", ba_jmpm, (long)&slot, 18);
    }

    if ((uintptr_t)ba_land4_lo - (uintptr_t)ba_land4 != 4) {
        fail("layout: ba_land4_lo at +4", "unexpected instruction sizes");
    } else {
        expect_land("jmpr rA -> pad+4 (4B)", ba_jmpr, (long)ba_land4_lo, 24);
        slot = (uintptr_t)ba_land4_lo;
        expect_land("jmpl [rA+0] -> pad+4 (4B)", ba_jmpm, (long)&slot, 24);
    }

    /* Now the same landing pad with each of the three bad low-bit patterns. */
    for (bit = 1; bit <= 3; bit++) {
        sweep(pad | bit);
    }

    printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}
