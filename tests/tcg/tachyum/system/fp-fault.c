/*
 * FP exceptions are faults, not traps (issue #432).
 *
 * An enabled FP exception aborts the instruction rather than completing it.
 * Three things follow, and none of them can be checked after the fact -- by
 * the time control is back in the case, the restarted instruction has written
 * its destination for real -- so the handler in fp-fault-cases.S snapshots the
 * machine at the instant of the fault and this checks the snapshot:
 *
 *   destination unmodified   the instruction did not complete, so the register
 *                            still holds what it held before.  This is the one
 *                            the vector helpers got wrong: they write
 *                            env->vfpr[dst] lane by lane and only afterwards
 *                            ask whether an enabled exception fired.
 *
 *   sticky flags updated     the status update survives the fault.  The
 *                            causing bit must be in FCSR *and* whatever was
 *                            already sticky must still be there -- hence the
 *                            deliberately pre-seeded FCSR.I in every case,
 *                            which catches a fix that overwrites the sticky
 *                            flags instead of OR-ing into them.
 *
 *   cause recorded in ESR    the bits this instruction produced land in
 *                            xESR[11:6] (CV..CI).  E[5:0] and EL[18:12] are
 *                            not modeled and are not checked.
 *
 * Plus the two that make "fault" mean anything at all: the reported PC is the
 * faulting instruction (issue #350 -- a PC one frame too deep would resume
 * somewhere else entirely), and the instruction is restartable.  The restart
 * is not a separate case: every case resumes through it, because the handler's
 * only way back is to disarm the enables and return to the same PC.
 *
 * A clean run prints nothing but the final PASS.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <minilib.h>

/* target/tachyum/cpu_registers.h: enum TachyumVectNum */
#define V_FP_FAULT	10

/* FIELD(FCSR, ...) -- enables VE..IE at [5:0], sticky flags V..I at [17:12]. */
#define FCSR_VE		(1UL << 0)
#define FCSR_ZE		(1UL << 2)
#define FCSR_IE		(1UL << 5)
#define FCSR_V		(1UL << 12)
#define FCSR_Z		(1UL << 14)
#define FCSR_I		(1UL << 17)

/* FIELD(xESR, ...) -- causes CV..CI at [11:6]. */
#define ESR_CV		(1UL << 6)
#define ESR_CZ		(1UL << 8)
#define ESR_CAUSE_MASK	0xfc0UL

#define VBYTES		128	/* widest vector */
#define SENTINEL	0xa5	/* "untouched destination" byte pattern */
#define PD_SENTINEL	0xa5a5a5a5a5a5a5a5UL	/* the same, for a predicate */

/* float32 bit patterns */
#define F32_ZERO	0x00000000U
#define F32_ONE		0x3f800000U
#define F32_MINUS_ONE	0xbf800000U
#define F32_INF		0x7f800000U
#define F32_MINUS_INF	0xff800000U
#define F32_SNAN	0x7f800001U	/* signaling: raises invalid in both the
					   signaling and the quiet compare */

/* Shared with fp-fault-cases.S -- see the register contract in its header. */
unsigned char fp_sentinel[VBYTES] __attribute__((aligned(VBYTES)));
unsigned char fp_a[VBYTES]        __attribute__((aligned(VBYTES)));
unsigned char fp_b[VBYTES]        __attribute__((aligned(VBYTES)));
unsigned char fp_result[VBYTES]   __attribute__((aligned(VBYTES)));
unsigned char fp_trap_vd[VBYTES]  __attribute__((aligned(VBYTES)));

/* Predicate destination, for the compare cases (#433). */
unsigned long fp_pd_seed[2];
unsigned long fp_pd_result[2];

extern unsigned long fp_trap_pc;
extern unsigned long fp_trap_isr;
extern unsigned long fp_trap_esr;
extern unsigned long fp_trap_fcsr;
extern unsigned long fp_trap_count;
extern unsigned long fp_trap_pd_lo;
extern unsigned long fp_trap_pd_hi;

void fp_install_handler(void);

void fp_case_vdiv_inv(unsigned long fcsr);
void fp_case_vdiv_dz(unsigned long fcsr);
void fp_case_vsqrt_inv(unsigned long fcsr);
void fp_case_vmul_inv(unsigned long fcsr);
void fp_case_fdiv_inv(unsigned long fcsr);
void fp_case_vlt_inv(unsigned long fcsr);
void fp_case_fadif_snan(unsigned long fcsr);
void fp_case_vadif_snan(unsigned long fcsr);
void fp_case_fadif_inf(unsigned long fcsr);
void fp_case_vadif_inf(unsigned long fcsr);
void fp_case_fasum_snan(unsigned long fcsr);
void fp_case_vasum_snan(unsigned long fcsr);
void fp_case_fasum_inf(unsigned long fcsr);
void fp_case_vasum_inf(unsigned long fcsr);

extern char fp_insn_vdiv_inv[], fp_insn_vdiv_dz[], fp_insn_vsqrt_inv[];
extern char fp_insn_vmul_inv[], fp_insn_fdiv_inv[], fp_insn_vlt_inv[];
extern char fp_insn_fadif_snan[], fp_insn_vadif_snan[];
extern char fp_insn_fadif_inf[], fp_insn_vadif_inf[];
extern char fp_insn_fasum_snan[], fp_insn_vasum_snan[];
extern char fp_insn_fasum_inf[], fp_insn_vasum_inf[];

/*
 * Which register the case writes, and so which snapshot proves the faulting
 * instruction left its destination alone.
 */
enum fp_dest {
    DEST_VEC,			/* v1, snapshotted with VST */
    DEST_PRED,			/* p2, snapshotted with PXTR (#433) */
};

struct fp_case {
    const char *name;
    void (*run)(unsigned long fcsr);
    const char *insn;		/* the PC the fault has to report */
    unsigned long enables;	/* FCSR trap enables to arm */
    unsigned int a, b;		/* float32 operands, broadcast to every lane */
    unsigned long cause;	/* expected xESR cause bit */
    unsigned long sticky;	/* expected FCSR sticky flag */
    enum fp_dest dest;
};

static const struct fp_case cases[] = {
    { "vdiv/invalid",  fp_case_vdiv_inv,  fp_insn_vdiv_inv,  FCSR_VE,
      F32_ZERO,      F32_ZERO, ESR_CV, FCSR_V, DEST_VEC },
    { "vdiv/divzero",  fp_case_vdiv_dz,   fp_insn_vdiv_dz,   FCSR_ZE,
      F32_ONE,       F32_ZERO, ESR_CZ, FCSR_Z, DEST_VEC },
    { "vsqrt/invalid", fp_case_vsqrt_inv, fp_insn_vsqrt_inv, FCSR_VE,
      F32_MINUS_ONE, F32_ZERO, ESR_CV, FCSR_V, DEST_VEC },
    { "vmul/invalid",  fp_case_vmul_inv,  fp_insn_vmul_inv,  FCSR_VE,
      F32_INF,       F32_ZERO, ESR_CV, FCSR_V, DEST_VEC },
    { "fdiv/invalid",  fp_case_fdiv_inv,  fp_insn_fdiv_inv,  FCSR_VE,
      F32_ZERO,      F32_ZERO, ESR_CV, FCSR_V, DEST_VEC },
    /* Predicate destination: sNaN < 1.0 raises invalid (#433). */
    { "vlt/invalid",   fp_case_vlt_inv,   fp_insn_vlt_inv,   FCSR_VE,
      F32_SNAN,      F32_ONE,  ESR_CV, FCSR_V, DEST_PRED },
    /*
     * Scalar and vector forms of the same op, adjacent on purpose (#431).
     * fadif/fasum reached their NaN and infinity answers by returning ahead of
     * CHECK(), so the scalar delivered no fault where the vector already did;
     * the pairs are what pins the two together.  Every one of these raises
     * invalid: an sNaN operand does, and so do infinities that cancel --
     * |inf - inf| for adif, and (+inf) + (-inf) for asum.
     */
    { "fadif/snan",    fp_case_fadif_snan, fp_insn_fadif_snan, FCSR_VE,
      F32_SNAN,      F32_ONE,       ESR_CV, FCSR_V, DEST_VEC },
    { "vadif/snan",    fp_case_vadif_snan, fp_insn_vadif_snan, FCSR_VE,
      F32_SNAN,      F32_ONE,       ESR_CV, FCSR_V, DEST_VEC },
    { "fadif/inf",     fp_case_fadif_inf,  fp_insn_fadif_inf,  FCSR_VE,
      F32_INF,       F32_INF,       ESR_CV, FCSR_V, DEST_VEC },
    { "vadif/inf",     fp_case_vadif_inf,  fp_insn_vadif_inf,  FCSR_VE,
      F32_INF,       F32_INF,       ESR_CV, FCSR_V, DEST_VEC },
    { "fasum/snan",    fp_case_fasum_snan, fp_insn_fasum_snan, FCSR_VE,
      F32_SNAN,      F32_ONE,       ESR_CV, FCSR_V, DEST_VEC },
    { "vasum/snan",    fp_case_vasum_snan, fp_insn_vasum_snan, FCSR_VE,
      F32_SNAN,      F32_ONE,       ESR_CV, FCSR_V, DEST_VEC },
    { "fasum/inf",     fp_case_fasum_inf,  fp_insn_fasum_inf,  FCSR_VE,
      F32_INF,       F32_MINUS_INF, ESR_CV, FCSR_V, DEST_VEC },
    { "vasum/inf",     fp_case_vasum_inf,  fp_insn_vasum_inf,  FCSR_VE,
      F32_INF,       F32_MINUS_INF, ESR_CV, FCSR_V, DEST_VEC },
};

#define NCASES (sizeof(cases) / sizeof(cases[0]))

/*
 * A clean run prints only PASS, so a case list that lost its entries would
 * look exactly like a passing one.
 */
_Static_assert(NCASES == 14, "case list lost entries");

/* The minilib has no string.h, and __builtin_memset lowers to a call. */
static void fill8(unsigned char *dst, unsigned char val)
{
    unsigned i;

    for (i = 0; i < VBYTES; i++) {
        dst[i] = val;
    }
}

static void fill32(unsigned char *dst, unsigned int val)
{
    unsigned i;

    for (i = 0; i < VBYTES; i += 4) {
        dst[i + 0] = (unsigned char)(val);
        dst[i + 1] = (unsigned char)(val >> 8);
        dst[i + 2] = (unsigned char)(val >> 16);
        dst[i + 3] = (unsigned char)(val >> 24);
    }
}

static int differs(const unsigned char *a, const unsigned char *b)
{
    unsigned i;

    for (i = 0; i < VBYTES; i++) {
        if (a[i] != b[i]) {
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    int failures = 0;
    unsigned i;

    fp_install_handler();

    for (i = 0; i < NCASES; i++) {
        const struct fp_case *c = &cases[i];
        unsigned long fcsr;

        fill8(fp_sentinel, SENTINEL);
        fill8(fp_result, 0);
        fill8(fp_trap_vd, 0);
        fp_pd_seed[0] = fp_pd_seed[1] = PD_SENTINEL;
        fp_pd_result[0] = fp_pd_result[1] = 0;
        fp_trap_pd_lo = fp_trap_pd_hi = 0;
        fill32(fp_a, c->a);
        fill32(fp_b, c->b);

        fp_trap_pc = 0;
        fp_trap_isr = 0;
        fp_trap_esr = 0;
        fp_trap_fcsr = 0;
        fp_trap_count = 0;

        /*
         * FCSR.I is seeded sticky on purpose: the fault must leave it set
         * alongside the bit it raised, which is what pins "OR into the sticky
         * flags" rather than "replace them".
         */
        c->run(c->enables | FCSR_I);

        if (fp_trap_count != 1) {
            ml_printf("%s: FAIL: %d faults, expected 1\n",
                      c->name, (int)fp_trap_count);
            failures++;
            continue;
        }
        if ((fp_trap_isr & 0xff) != V_FP_FAULT) {
            ml_printf("%s: FAIL: vector %d, expected %d (V_FP_FAULT)\n",
                      c->name, (int)(fp_trap_isr & 0xff), V_FP_FAULT);
            failures++;
        }
        if (fp_trap_pc != (unsigned long)c->insn) {
            ml_printf("%s: FAIL: faulted at 0x%lx, expected the instruction "
                      "at 0x%lx\n", c->name, fp_trap_pc,
                      (unsigned long)c->insn);
            failures++;
        }

        /* The instruction did not complete: its destination is untouched. */
        if (c->dest == DEST_VEC) {
            if (differs(fp_trap_vd, fp_sentinel)) {
                ml_printf("%s: FAIL: destination written by a faulting "
                          "instruction (lane 0 = 0x%x, expected 0x%x)\n",
                          c->name, (unsigned)fp_trap_vd[0], SENTINEL);
                failures++;
            }
        } else if (fp_trap_pd_lo != PD_SENTINEL ||
                   fp_trap_pd_hi != PD_SENTINEL) {
            ml_printf("%s: FAIL: destination predicate written by a faulting "
                      "instruction (0x%lx:0x%lx, expected 0x%lx:0x%lx)\n",
                      c->name, fp_trap_pd_hi, fp_trap_pd_lo,
                      PD_SENTINEL, PD_SENTINEL);
            failures++;
        }

        /* The status update survives the fault, and does not erase itself. */
        fcsr = fp_trap_fcsr;
        if (!(fcsr & c->sticky)) {
            ml_printf("%s: FAIL: FCSR 0x%lx lacks the sticky flag 0x%lx the "
                      "fault was raised for\n", c->name, fcsr, c->sticky);
            failures++;
        }
        if (!(fcsr & FCSR_I)) {
            ml_printf("%s: FAIL: FCSR 0x%lx lost the pre-existing sticky "
                      "FCSR.I\n", c->name, fcsr);
            failures++;
        }

        /* The bits this instruction produced are recorded in xESR[11:6]. */
        if ((fp_trap_esr & ESR_CAUSE_MASK) != c->cause) {
            ml_printf("%s: FAIL: ESR cause 0x%lx, expected 0x%lx\n",
                      c->name, fp_trap_esr & ESR_CAUSE_MASK, c->cause);
            failures++;
        }

        /*
         * And it restarted: the handler's only way out was to disarm the
         * enables and return to the same PC, so reaching here with the
         * destination written means the instruction ran to completion the
         * second time.
         */
        if (c->dest == DEST_VEC) {
            if (!differs(fp_result, fp_sentinel)) {
                ml_printf("%s: FAIL: destination still the sentinel after "
                          "the restart -- the instruction never completed\n",
                          c->name);
                failures++;
            }
        } else if (fp_pd_result[0] == PD_SENTINEL &&
                   fp_pd_result[1] == PD_SENTINEL) {
            ml_printf("%s: FAIL: destination predicate still the sentinel "
                      "after the restart -- the instruction never "
                      "completed\n", c->name);
            failures++;
        }
    }

    if (failures) {
        ml_printf("FAILURE: %d checks failed across %d cases\n",
                  failures, (int)NCASES);
    } else {
        ml_printf("PASS\n");
    }

    return failures;
}
