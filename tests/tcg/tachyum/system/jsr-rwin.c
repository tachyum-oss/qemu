/*
 * What a JSR has and has not done when its target load faults (issue #456).
 *
 * With CSR.WE set, a JSR does three things besides branching: it writes the
 * return address to the link register, it spills r8..r23 to CSR.RSP and
 * advances it, and -- for the flavours whose target comes from memory -- it
 * loads that target.  The order used to differ per opcode: 'jsrl [rB+off]'
 * pushed before forming the target, 'jsrl [rA*8+rB]' pushed after.  Nothing in
 * a completed JSR shows the difference, which is why it survived; it is only
 * visible when the target load faults, and only from inside the handler.
 *
 * The cases here misalign the target address so the load faults (MO_ALIGN on
 * the target load is the one fault reachable with the MMU off), and check what
 * the handler sees:
 *
 *   the window is not pushed    CSR.RSP and the windowed registers read as
 *                               they did before the JSR.  Both orders manage
 *                               this, but for different reasons: pushing late
 *                               has not pushed yet, pushing early relies on
 *                               helper_save_regs_push()'s snapshot being
 *                               replayed by do_raise_exception_err().
 *
 *   the link register is intact this is what makes the JSR restartable.  The
 *                               snapshot is armed ahead of the link write, so
 *                               the replay takes r15 back with everything
 *                               else; without that a faulting 'jsrl' leaves
 *                               the return address in r15 and a retry that
 *                               reads r15 as an operand reads the wrong thing.
 *
 *   the spill stores have landed the one guest-visible cost of pushing before
 *                               the target load: the window is in memory at
 *                               CSR.RSP by the time the load runs, so a jump
 *                               table overlapping the save area would read
 *                               post-push values.  Pathological, but this is
 *                               where it is pinned.
 *
 * and, separately, that the JSR reads its source registers before it writes
 * the link register -- 'jsrl [r15*8+rB]' addresses through the caller's r15,
 * not through the return address the same instruction is about to store there.
 *
 * A clean run prints nothing but the final PASS.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <minilib.h>

/* target/tachyum/cpu_registers.h: enum TachyumVectNum */
#define V_UNALGN	9

/* FIELD(xISR, VECTOR, 0, 8) */
#define ISR_VECTOR(isr)	((isr) & 0xff)

/* Must match jsr-rwin-cases.S. */
#define MARK15		0x1515UL
#define MARK16		0x1616UL
#define MARK24		0x2424UL
#define SLOT_POISON	0x5a5aUL
#define JSR_IDX		3UL
#define JR_RESTART	0UL
#define JR_SKIP		1UL

/* A JSR owns its whole 16-byte group, so the return address is the next one. */
#define RET_TARGET_ALIGN	16

extern unsigned long jsr_trap_pc, jsr_trap_isr, jsr_trap_ifa, jsr_trap_r15;
extern unsigned long jsr_trap_rsp, jsr_trap_r16, jsr_trap_r24;
extern unsigned long jsr_trap_slot0, jsr_trap_slot7, jsr_trap_count;
extern unsigned long jsr_resume_mode, jsr_fix_r6;
extern unsigned long jsr_rsp_before, jsr_pad_hits;
extern unsigned long jsr_target;
extern unsigned long jsr_table[4];

void jsr_install_handler(void);

void jsr_case_jsrm(void);
void jsr_case_jsrlr(void);
void jsr_case_jsrlr_ra(void);
void jsr_case_jsrm_ra(void);

extern char jsr_pad[];
extern char jsr_insn_jsrm[], jsr_insn_jsrlr[];
extern char jsr_insn_jsrlr_ra[], jsr_insn_jsrm_ra[];

static int failures;

static void check(const char *name, const char *what,
                  unsigned long got, unsigned long want)
{
    if (got != want) {
        ml_printf("FAIL %s: %s is 0x%lx, expected 0x%lx\n",
                  name, what, got, want);
        failures++;
    }
}

static void check_ne(const char *name, const char *what,
                     unsigned long got, unsigned long unwanted)
{
    if (got == unwanted) {
        ml_printf("FAIL %s: %s is still 0x%lx\n", name, what, got);
        failures++;
    }
}

/*
 * The state every faulting case must show, whatever addressing form it used.
 * 'link' is the return address the JSR writes, i.e. what the link register and
 * its spill slot would hold had the instruction got that far; 'r15' is what
 * the link register should actually read as, which for the *_ra case is the
 * operand it was seeded with rather than the marker.
 */
static void check_faulted(const char *name, const char *insn,
                          unsigned long fault_addr, unsigned long r15)
{
    unsigned long link = (unsigned long)insn + RET_TARGET_ALIGN;

    check(name, "fault count", jsr_trap_count, 1);
    check(name, "reported PC", jsr_trap_pc, (unsigned long)insn);
    check(name, "ISR vector", ISR_VECTOR(jsr_trap_isr), V_UNALGN);
    check(name, "faulting address", jsr_trap_ifa, fault_addr);

    /* Not pushed, or pushed and rolled back -- indistinguishable by design. */
    check(name, "CSR.RSP", jsr_trap_rsp, jsr_rsp_before);
    check(name, "r16", jsr_trap_r16, MARK16);
    check(name, "r24", jsr_trap_r24, MARK24);

    /* Restartable: the link write is undone with everything else. */
    check(name, "r15", jsr_trap_r15, r15);

    /* ...but the spill stores themselves are not undone. */
    check(name, "spilled r15 slot", jsr_trap_slot7, link);
    check_ne(name, "spilled r8 slot", jsr_trap_slot0, SLOT_POISON);
}

static void run(void (*fn)(void), unsigned long mode)
{
    jsr_trap_count = 0;
    jsr_pad_hits = 0;
    jsr_resume_mode = mode;
    fn();
}

int main(void)
{
    jsr_install_handler();

    jsr_target = (unsigned long)jsr_pad;
    jsr_table[JSR_IDX] = (unsigned long)jsr_pad;
    jsr_fix_r6 = (unsigned long)&jsr_target;

    /*
     * 'jsrl [rB+off]' and 'jsrl [rA*8+rB]' -- one opcode from each of the two
     * push orders the translator used to keep apart.  Both are handed a
     * misaligned &jsr_target; the handler repairs it and the JSR is retaken,
     * so reaching the pad is itself the restartability check.
     */
    run(jsr_case_jsrm, JR_RESTART);
    check_faulted("jsrl [rB+off]", jsr_insn_jsrm,
                  (unsigned long)&jsr_target + 1, MARK15);
    check("jsrl [rB+off]", "pad hits", jsr_pad_hits, 1);

    run(jsr_case_jsrlr, JR_RESTART);
    check_faulted("jsrl [rA*8+rB]", jsr_insn_jsrlr,
                  (unsigned long)&jsr_target + 1, MARK15);
    check("jsrl [rA*8+rB]", "pad hits", jsr_pad_hits, 1);

    /*
     * 'jsrl [r15*8+rB]' -- the source-read order, read straight out of the
     * effective address.  Reading r15 before writing it scales JSR_IDX;
     * reading it afterwards scales the return address instead.  The handler
     * steps over the group rather than retaking it: only one of those two
     * addresses leads anywhere, so retaking would turn a wrong address into a
     * wild branch instead of a diagnosis.
     */
    run(jsr_case_jsrlr_ra, JR_SKIP);
    check_faulted("jsrl [r15*8+rB]", jsr_insn_jsrlr_ra,
                  JSR_IDX * 8 + (unsigned long)jsr_table + 1, JSR_IDX);
    check("jsrl [r15*8+rB]", "pad hits", jsr_pad_hits, 0);

    /*
     * The same question for the other group, which has always read its sources
     * first.  Aligned, so it does not fault at all: it simply has to land.
     */
    run(jsr_case_jsrm_ra, JR_RESTART);
    check("jsrl [r15+off]", "fault count", jsr_trap_count, 0);
    check("jsrl [r15+off]", "pad hits", jsr_pad_hits, 1);

    if (failures) {
        ml_printf("FAIL: %d check(s) failed\n", failures);
        return 1;
    }

    ml_printf("PASS\n");
    return 0;
}
