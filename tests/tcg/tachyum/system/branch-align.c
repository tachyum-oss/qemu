/*
 * What an indirect branch to an unaligned target records (issue #450).
 *
 * The rule itself -- that a target with either low bit set is rejected rather
 * than fetched from -- is checked from linux-user in
 * tests/tcg/tachyum/test-branch-align.c, which can see the resulting signal but
 * nothing else.  What only system mode can see is the architectural record the
 * fault leaves behind, and that record is the whole reason the check sits at
 * the branch rather than at the fetch:
 *
 *   xISR   V_UNALGN / F_UNALGN_I with the execute bit set -- an instruction
 *          fetch alignment fault, the same encoding tachyum_check_retpc()
 *          already raises for an RFI to an unaligned return PC.
 *
 *   xIFA   the rejected target.  Not the branch: a handler that wants to know
 *          which address was refused has nowhere else to read it from.
 *
 *   xIP    the branch instruction.  Checking at the branch is what makes this
 *          possible, and it is also what fixes the priority question the issue
 *          asked about -- the fault is raised before the target is fetched, so
 *          it cannot be preceded by a fault from that fetch.
 *
 * A clean run prints nothing but the final PASS.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <minilib.h>

/* target/tachyum/cpu_registers.h: enum TachyumVectNum / enum TachyumFaultNum */
#define V_UNALGN	9
#define F_UNALGN_I	37

/* FIELD(xISR, ...) -- VECTOR at [7:0], ORDER at [15:8], X at bit 32. */
#define ISR_VECTOR(x)	((x) & 0xff)
#define ISR_ORDER(x)	(((x) >> 8) & 0xff)
#define ISR_X		(1UL << 32)

void ba_install_handler(void);
void ba_recover(void);

void ba_case_jmpr(unsigned long arg);
void ba_case_jsrr(unsigned long arg);
void ba_case_jmpm(unsigned long arg);
void ba_case_jmprel(unsigned long arg);
void ba_case_ret0(unsigned long arg);

extern char ba_insn_jmpr[], ba_insn_jsrr[], ba_insn_jmpm[];
extern char ba_insn_jmprel[], ba_insn_ret0[];

extern unsigned long ba_trap_pc;
extern unsigned long ba_trap_isr;
extern unsigned long ba_trap_ifa;
extern unsigned long ba_trap_count;

/* The word the jmpl [rA+0] case loads its target from. */
static unsigned long ba_slot;

/* How the case wants its argument, given the target it is aimed at. */
enum ba_arg {
    ARG_TARGET,		/* the target itself: register-sourced forms */
    ARG_SLOT,		/* the address of a word holding it: jmpl [rA+0] */
    ARG_DISP,		/* its displacement from the branch: jmprel */
};

struct ba_case {
    const char *name;
    void (*run)(unsigned long arg);
    const char *insn;	/* the PC the fault has to report */
    enum ba_arg arg;
};

static const struct ba_case cases[] = {
    { "jmpr rA",      ba_case_jmpr,   ba_insn_jmpr,   ARG_TARGET },
    { "jsrr rA",      ba_case_jsrr,   ba_insn_jsrr,   ARG_TARGET },
    { "jmpl [rA+0]",  ba_case_jmpm,   ba_insn_jmpm,   ARG_SLOT   },
    { "jmprel rA",    ba_case_jmprel, ba_insn_jmprel, ARG_DISP   },
    { "ret0 (r15)",   ba_case_ret0,   ba_insn_ret0,   ARG_TARGET },
};

#define NCASES (sizeof(cases) / sizeof(cases[0]))

/*
 * A clean run prints only PASS, so a case list that lost its entries would
 * look exactly like a passing one.
 */
_Static_assert(NCASES == 5, "case list lost entries");

static int failures;

/*
 * Aim one case at `target` and check the record the fault left.  `target` is
 * always misaligned; ba_recover is where the handler sends the case afterwards,
 * so run() does return.
 */
static void check(const struct ba_case *c, unsigned long target)
{
    unsigned long arg, isr;

    ba_trap_pc = 0;
    ba_trap_isr = 0;
    ba_trap_ifa = 0;
    ba_trap_count = 0;

    switch (c->arg) {
    case ARG_SLOT:
        ba_slot = target;
        arg = (unsigned long)&ba_slot;
        break;
    case ARG_DISP:
        arg = target - (unsigned long)c->insn;
        break;
    default:
        arg = target;
        break;
    }

    c->run(arg);

    if (ba_trap_count != 1) {
        ml_printf("%s -> 0x%lx: FAIL: %d faults, expected 1\n",
                  c->name, target, (int)ba_trap_count);
        failures++;
        return;
    }

    isr = ba_trap_isr;
    if (ISR_VECTOR(isr) != V_UNALGN) {
        ml_printf("%s -> 0x%lx: FAIL: vector %d, expected %d (V_UNALGN)\n",
                  c->name, target, (int)ISR_VECTOR(isr), V_UNALGN);
        failures++;
    }
    if (ISR_ORDER(isr) != F_UNALGN_I) {
        ml_printf("%s -> 0x%lx: FAIL: order %d, expected %d (F_UNALGN_I)\n",
                  c->name, target, (int)ISR_ORDER(isr), F_UNALGN_I);
        failures++;
    }
    if (!(isr & ISR_X)) {
        ml_printf("%s -> 0x%lx: FAIL: xISR 0x%lx lacks the execute bit\n",
                  c->name, target, isr);
        failures++;
    }
    if (ba_trap_ifa != target) {
        ml_printf("%s -> 0x%lx: FAIL: xIFA 0x%lx, expected the rejected "
                  "target\n", c->name, target, ba_trap_ifa);
        failures++;
    }
    if (ba_trap_pc != (unsigned long)c->insn) {
        ml_printf("%s -> 0x%lx: FAIL: xIP 0x%lx, expected the branch at "
                  "0x%lx\n", c->name, target, ba_trap_pc,
                  (unsigned long)c->insn);
        failures++;
    }
}

int main(void)
{
    /*
     * Somewhere real to point at, so a target that was wrongly accepted would
     * run code rather than wander off: only the low bits make it illegal.
     */
    unsigned long pad = (unsigned long)ba_recover;
    unsigned i, bit;

    ba_install_handler();

    for (bit = 1; bit <= 3; bit++) {
        for (i = 0; i < NCASES; i++) {
            check(&cases[i], pad | bit);
        }
    }

    if (failures) {
        ml_printf("FAILURE: %d checks failed across %d cases\n",
                  failures, (int)NCASES * 3);
    } else {
        ml_printf("PASS\n");
    }

    return failures;
}
