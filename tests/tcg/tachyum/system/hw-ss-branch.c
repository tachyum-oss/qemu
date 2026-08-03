/*
 * Architected single-step over register-indirect branches.
 *
 * A register-indirect branch translator that ends its block with a terminal
 * exit_tb before setting DISAS_JUMP makes tb_stop's DISAS_JUMP arm
 * unreachable, which silently disables both block chaining and the V_SSTEP
 * generation for architected single-step (issue #337).  Nothing in the build
 * catches that, so this exercises it directly: arm CSR.SS, execute one
 * indirect branch, and require that exactly one V_SSTEP trap fires with the
 * trapped PC at the branch target.
 *
 * The trap is the architected one taken through the IVT (hw_ss / V_SSTEP), not
 * gdbstub single-step, which goes through a different path entirely.
 *
 * A clean run prints nothing but the final PASS, which is the whole of
 * hw-ss-branch.ref: the cases stay silent unless they fail, and a failure
 * names itself.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <minilib.h>

/* target/tachyum/cpu_registers.h: enum TachyumVectNum */
#define V_SSTEP        6

/* Recorded by the interruption handler in boot.S. */
extern unsigned long ss_trap_pc;
extern unsigned long ss_trap_isr;
extern unsigned long ss_trap_count;

/* Each case arms single-step and executes exactly one indirect branch. */
void ss_case_jsrr(void);
void ss_case_jsrm(void);
void ss_case_jsrxi(void);
void ss_case_jmpr(void);
void ss_case_jmpm(void);
void ss_case_jmpxi(void);
void ss_case_ret(void);
void ss_case_ret0(void);

/*
 * Where each of those branches has to land.  These come from the assembly
 * rather than from the case itself: a case that reported its own landing site
 * would agree with itself wherever control ended up.  See hw-ss-cases.S.
 */
extern char ss_jsrr_leaf[], ss_jsrm_leaf[], ss_jsrxi_leaf[];
extern char ss_jmpr_target[], ss_jmpm_target[], ss_jmpxi_target[];
extern char ss_ret_target[], ss_ret0_target[];

struct ss_case {
    const char *name;
    void (*run)(void);
    const char *target;
};

static const struct ss_case cases[] = {
    { "jsrr",  ss_case_jsrr,  ss_jsrr_leaf },
    { "jsrm",  ss_case_jsrm,  ss_jsrm_leaf },
    { "jsrxi", ss_case_jsrxi, ss_jsrxi_leaf },
    { "jmpr",  ss_case_jmpr,  ss_jmpr_target },
    { "jmpm",  ss_case_jmpm,  ss_jmpm_target },
    { "jmpxi", ss_case_jmpxi, ss_jmpxi_target },
    { "ret",   ss_case_ret,   ss_ret_target },
    { "ret0",  ss_case_ret0,  ss_ret0_target },
};

/*
 * A clean run prints only PASS, so an empty case list would look exactly like
 * a passing one.
 */
_Static_assert(sizeof(cases) / sizeof(cases[0]) == 8, "case list lost entries");

int main(void)
{
    int failures = 0;
    unsigned i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        unsigned long target, trapped, isr, count;

        ss_trap_pc = 0;
        ss_trap_isr = 0;
        ss_trap_count = 0;

        cases[i].run();
        target = (unsigned long)cases[i].target;

        trapped = ss_trap_pc;
        isr = ss_trap_isr;
        count = ss_trap_count;

        if (count != 1) {
            ml_printf("%s: FAIL: %d single-step traps, expected 1\n",
                      cases[i].name, (int)count);
            failures++;
            continue;
        }
        if ((isr & 0xff) != V_SSTEP) {
            ml_printf("%s: FAIL: vector %d, expected %d (V_SSTEP)\n",
                      cases[i].name, (int)(isr & 0xff), V_SSTEP);
            failures++;
            continue;
        }
        if (trapped != target) {
            ml_printf("%s: FAIL: trapped at 0x%lx, expected branch target "
                      "0x%lx\n", cases[i].name, trapped, target);
            failures++;
            continue;
        }
    }

    if (failures) {
        ml_printf("FAILURE: %d of %d cases failed\n", failures,
                  (int)(sizeof(cases) / sizeof(cases[0])));
    } else {
        ml_printf("PASS\n");
    }

    return failures;
}
