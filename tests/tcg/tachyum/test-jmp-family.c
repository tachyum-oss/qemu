/*
 * The indirect JMP family: target formation for every addressing form.
 *
 * target/tachyum/translate.c drives JMP/JSR from one skeleton (gen_jmp_jsr())
 * parameterised by a descriptor per opcode -- how the target is formed, which
 * 32-bit extension the index register gets, and whether the target is a 64- or
 * a 32-bit memory word.  Compiled code exercises almost none of that: a sweep
 * of the sysroot libraries finds only jsrl/jmpl [rA+off] and jsrl [rA*n+rB],
 * so the whole jmpw word-indexed family, the sign- and zero-extended index
 * forms and jmprel have no coverage at all from the rest of the suite.  A
 * wrong scale, a missing extension or a 64-bit load where a 32-bit one belongs
 * would go unnoticed.
 *
 * Each probe jumps through one form into a landing pad; pad k returns k, so a
 * mis-formed address either returns the wrong token or does not return at all.
 * The pads are picked so the test discriminates rather than merely lands:
 *
 *   - plain forms are given a clean index, so an extension that should not
 *     happen would corrupt it;
 *   - the *s (sign) forms are given a negative 32-bit index, which only
 *     reaches its pad if the value really is sign-extended;
 *   - the zero-extending and scaled-index forms are given an index with dirty
 *     high bits, which only reaches its pad if the extension discards them.
 *
 * Not covered: jmpl/jmpw/jsrl [pc+disp] (INSN_JMPLPC, INSN_JMPWPC,
 * INSN_JSRLPC).  The assembler rejects every spelling of that operand form
 * with "relocation required", so it cannot be written from source at all.
 *
 * These are all non-linking jumps, which keeps the test ABI-agnostic: the link
 * register is untouched, so a pad reached from a probe can simply "ret" back
 * into C under lp64-flat and lp64-rw alike.  The JSR half of the family is
 * covered by every other test in the suite -- ordinary calls are jsr/jsrr, and
 * glibc's PLT uses jsrl [rA+off] and jsrl [rA*n+rB].  What a JSR's link write
 * and register-window push have done when its target load faults is a
 * system-mode question (CSR.WE is never set in linux-user) and lives in
 * tests/tcg/tachyum/system/jsr-rwin.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define NPADS 8

/*
 * Where the incoming arguments live and where a return value goes are the two
 * things that differ between lp64-flat and lp64-rw (see test-clone3.c).
 */
#ifdef __TACHYUM_ABI_LP64_RW__
#define TAKE_ARGS   "\tmov r4, r8\n\tmov r5, r9\n"
#define ORET        "r8"
#else
#define TAKE_ARGS   "\tmov r4, r24\n\tmov r5, r25\n"
#define ORET        "r24"
#endif

/*
 * Pad k returns k, and each starts its own 16-byte group because that is where
 * an indirect branch is expected to land.  A pad is two instructions and the
 * assembler fills the rest of the group with NOPs, so an address that lands
 * short runs into the next pad and returns the wrong token rather than
 * crashing -- either way the check fires.
 */
#define PAD(k)                                                                \
    "\t.balign 16\n"                                                          \
    "\t.globl jf_pad" #k "\n"                                                 \
    "\t.type  jf_pad" #k ", %function\n"                                      \
    "jf_pad" #k ":\n"                                                         \
    "\tli " ORET ", " #k "\n"                                                 \
    "\tret\n"                                                                 \
    "\t.size jf_pad" #k ", .-jf_pad" #k "\n"

/*
 * One probe per addressing form.  INSN is the instruction under test; it is
 * placed first in its own 16-byte group and the group is padded out after it.
 */
#define PROBE(name, insn)                                                     \
    "\t.balign 16\n"                                                          \
    "\t.globl " #name "\n"                                                    \
    "\t.type  " #name ", %function\n"                                         \
    #name ":\n"                                                               \
    TAKE_ARGS                                                                 \
    "\t.balign 16\n"                                                          \
    "\t.globl " #name "_site\n"                                               \
    #name "_site:\n"                                                          \
    "\t" insn "\n"                                                            \
    "\t.balign 16\n"                                                          \
    "\t.size " #name ", .-" #name "\n"

__asm__(
    "\t.text\n"
    PAD(0) PAD(1) PAD(2) PAD(3) PAD(4) PAD(5) PAD(6) PAD(7)

    /* [rA + disp] -- 64-bit target word */
    PROBE(jf_jmpm,     "jmpl [r4+0]")
    PROBE(jf_jmpm_off, "jmpl [r4+16]")

    /* [(rA << 3) + disp] -- implicit scale, 64-bit target word */
    PROBE(jf_jmpxi,    "jmpl [r4*8+0]")
    PROBE(jf_jmpsxi,   "jmpl [s4*8+0]")
    PROBE(jf_jmpzxi,   "jmpl [z4*8+0]")

    /* [(rA << scale) + rB] -- explicit scale, 64-bit target word */
    PROBE(jf_jmplr,    "jmpl [r4*8+r5]")
    PROBE(jf_jmpls,    "jmpl [s4*8+r5]")
    PROBE(jf_jmplz,    "jmpl [z4*8+r5]")

    /* the same four shapes again, but loading a 32-bit target word */
    PROBE(jf_jmpw,     "jmpw [r4+0]")
    PROBE(jf_jmpw_off, "jmpw [r4+16]")
    PROBE(jf_jmpwxi,   "jmpw [r4*4+0]")
    PROBE(jf_jmpwsxi,  "jmpw [s4*4+0]")
    PROBE(jf_jmpwzxi,  "jmpw [z4*4+0]")
    PROBE(jf_jmpwr,    "jmpw [r4*4+r5]")
    PROBE(jf_jmpws,    "jmpw [s4*4+r5]")
    PROBE(jf_jmpwz,    "jmpw [z4*4+r5]")

    /* rA + pc, where pc is the address of the jmprel itself */
    PROBE(jf_jmprel,   "jmprel r4")
    PROBE(jf_jmprels,  "jmprel s4")
);

extern void jf_pad0(void), jf_pad1(void), jf_pad2(void), jf_pad3(void);
extern void jf_pad4(void), jf_pad5(void), jf_pad6(void), jf_pad7(void);

extern long jf_jmpm(long), jf_jmpm_off(long);
extern long jf_jmpxi(long), jf_jmpsxi(long), jf_jmpzxi(long);
extern long jf_jmplr(long, long), jf_jmpls(long, long), jf_jmplz(long, long);
extern long jf_jmpw(long), jf_jmpw_off(long);
extern long jf_jmpwxi(long), jf_jmpwsxi(long), jf_jmpwzxi(long);
extern long jf_jmpwr(long, long), jf_jmpws(long, long), jf_jmpwz(long, long);
extern long jf_jmprel(long), jf_jmprels(long);

/* The address of the jmprel instruction, which is its own pc base. */
extern char jf_jmprel_site[], jf_jmprels_site[];

/* 64-byte alignment makes the /8 and /4 index arithmetic below exact. */
static uint64_t tbl64[NPADS] __attribute__((aligned(64)));
static uint32_t tbl32[NPADS] __attribute__((aligned(64)));

static int failures;

static void expect(const char *what, long got, long want)
{
    int ok = got == want;

    printf("%-40s got %-3ld exp %-3ld : %s\n", what, got, want,
           ok ? "PASS" : "FAIL");
    if (!ok) {
        failures++;
    }
}

/* A 64-bit value whose low 32 bits are v and whose high bits are junk. */
static long dirty(uint32_t v)
{
    return (long)(0xdeadbeef00000000ULL | v);
}

int main(void)
{
    void (*pads[NPADS])(void) = {
        jf_pad0, jf_pad1, jf_pad2, jf_pad3,
        jf_pad4, jf_pad5, jf_pad6, jf_pad7,
    };
    uintptr_t base64, base32;
    int i;

    for (i = 0; i < NPADS; i++) {
        uintptr_t pad = (uintptr_t)pads[i];

        /*
         * jmpw loads a 32-bit word and zero-extends it into the PC, so the
         * word-indexed half of the family can only be exercised when the text
         * really does sit below 4 GiB.  Static binaries do; say so rather than
         * fail if that ever stops being true.
         */
        if (pad > UINT32_MAX) {
            printf("text above 4 GiB (%p) -- cannot test the jmpw forms\n",
                   pads[i]);
            return 1;
        }
        tbl64[i] = pad;
        tbl32[i] = (uint32_t)pad;
    }

    base64 = (uintptr_t)tbl64;
    base32 = (uintptr_t)tbl32;

    /* [rA + disp]: the address is the slot itself. */
    expect("jmpl [rA+0]",     jf_jmpm((long)(base64 + 5 * 8)), 5);
    expect("jmpl [rA+16]",    jf_jmpm_off((long)(base64 + 3 * 8 - 16)), 3);
    expect("jmpw [rA+0]",     jf_jmpw((long)(base32 + 5 * 4)), 5);
    expect("jmpw [rA+16]",    jf_jmpw_off((long)(base32 + 3 * 4 - 16)), 3);

    /*
     * [(rA << 3) + 0]: rA is the slot address divided by the scale, so a wrong
     * scale misses the table entirely.  The extended forms get the same value
     * with the high half dirtied -- only a real extension recovers it.  Bit 31
     * is clear here (the text is far below 2 GiB), so sxi and zxi agree; they
     * are told apart from the plain form, not from each other.
     */
    expect("jmpl [rA*8+0]",   jf_jmpxi((long)((base64 + 2 * 8) / 8)), 2);
    expect("jmpl [sA*8+0]",   jf_jmpsxi(dirty((base64 + 2 * 8) / 8)), 2);
    expect("jmpl [zA*8+0]",   jf_jmpzxi(dirty((base64 + 2 * 8) / 8)), 2);
    expect("jmpw [rA*4+0]",   jf_jmpwxi((long)((base32 + 2 * 4) / 4)), 2);
    expect("jmpw [sA*4+0]",   jf_jmpwsxi(dirty((base32 + 2 * 4) / 4)), 2);
    expect("jmpw [zA*4+0]",   jf_jmpwzxi(dirty((base32 + 2 * 4) / 4)), 2);

    /*
     * [(rA << scale) + rB]: rB is the middle of the table, so a negative index
     * is still in bounds.  The signed forms are handed 32-bit -1 and must walk
     * *back* one slot, which no other extension does.
     */
    expect("jmpl [rA*8+rB]",  jf_jmplr(3, (long)(base64 + 4 * 8)), 7);
    expect("jmpl [sA*8+rB]",  jf_jmpls(dirty(0xffffffffU),
                                       (long)(base64 + 4 * 8)), 3);
    expect("jmpl [zA*8+rB]",  jf_jmplz(dirty(3), (long)(base64 + 4 * 8)), 7);
    expect("jmpw [rA*4+rB]",  jf_jmpwr(3, (long)(base32 + 4 * 4)), 7);
    expect("jmpw [sA*4+rB]",  jf_jmpws(dirty(0xffffffffU),
                                       (long)(base32 + 4 * 4)), 3);
    expect("jmpw [zA*4+rB]",  jf_jmpwz(dirty(3), (long)(base32 + 4 * 4)), 7);

    /*
     * jmprel adds the register to the address of the jmprel instruction
     * itself -- not to the TB entry PC, which is what issue #449 was about.
     * The displacement is computed against the instruction's own symbol, so a
     * wrong base lands nowhere near a pad.
     */
    expect("jmprel rA",       jf_jmprel((long)((uintptr_t)jf_pad6 -
                                               (uintptr_t)jf_jmprel_site)), 6);
    expect("jmprel sA",       jf_jmprels((long)(int32_t)
                                         ((uintptr_t)jf_pad1 -
                                          (uintptr_t)jf_jmprels_site)), 1);

    printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}
