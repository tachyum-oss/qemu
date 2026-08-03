/*
 * CSR.VW -- the "vector dirty" bit -- must be set exactly when an instruction
 * writes a vector register v2-v31 or a predicate register p2-p7.
 *
 * An OS uses CSR.VW to decide whether a context switch has to save the vector
 * register file at all, so a VRF-writing instruction that fails to set it
 * silently corrupts the switched-to context, and one that sets it spuriously
 * only costs time.  The bit exists only in system mode, which is why this is a
 * bare-metal test rather than a linux-user one.
 *
 * The test runs in two parts.  First a ten-case preamble over four
 * instructions (three real ones plus 'illop'), whose behaviour is known by
 * inspection: it guards the machinery -- the self-patched stub, the two-word
 * XIMM stub, the empty-mask contract, fault-and-resume and post-fault context
 * integrity -- none of which the sweep asserts on its own.  Then the sweep
 * itself, over every itable entry that writes a vector or predicate register,
 * in each applicable predication flavour, with a destination above and below
 * the v2/p2 threshold.
 *
 * The instruction words are synthesized from the opcode table rather than
 * assembled, which is what makes the sweep possible at all: take the entry's
 * primary+secondary opcode and OR in register fields, masked to the bits the
 * entry does not claim as opcode.  Validated host-side against find_insn()
 * for all 4593 entries, 0 mismatches.
 *
 * What the reference output guarantees: every one of those cases either passes
 * or faults, and the failure count is zero.  That count is the only number in
 * vw-dirty.ref that is a defect signal -- the instruction, case, fault and skip
 * counts are all functions of the opcode table and move legitimately when it is
 * re-synced from binutils.  tests/tcg/tachyum/Makefile.softmmu-target spells
 * out which changes call for regenerating the reference and which do not.
 *
 * A fault is not a pass: it means QEMU has no translator for that encoding yet,
 * so the case says nothing about VW either way.  Implementing one of those
 * instructions no longer moves its cases out of 'fault' by hand -- the target
 * marks VW from the same table entry this test selects on, so a new translator
 * gets the bit for free and its cases land in 'pass'.
 *
 * The one coverage limit worth knowing: vw_selected() picks entries out of the
 * opcode table by their dst_vregs/dst_pregs flags, so an instruction whose
 * table entry leaves both unset is silently never swept.  Since qemu #438 the
 * target reads those same two flags to decide whether to mark VW at all
 * (target/tachyum/translate.c, tachyum_insn_translate()), so such an entry is
 * not merely untested, it is unmarked -- the test and the target share one
 * blind spot rather than checking each other.  The flags come from binutils,
 * not from this tree, so that gap cannot be closed here; it is worth checking
 * by hand when a new destination-writing instruction is added.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stddef.h>
#include <minilib.h>

/*
 * tachyum-opc-generated.h calls abort() from one of its table lookups.  The
 * lookup is unused here, but the reference still has to resolve, and there is
 * no libc in a bare-metal image.
 */
void abort(void);

#include "tachyum-opc-generated.h"

void abort(void)
{
    ml_printf("abort\n");
    for (;;) {
        /* nothing */
    }
}

/* target/tachyum/tachyum-opc.h -- not included, see below. */
#define TACHYUM_POP_POS 27
#define CTOR(i) ((((TACHYUM_OPC)tachyum_itable[i].pop) << TACHYUM_POP_POS) \
                 | tachyum_itable[i].sop)

/* target/tachyum/cpu_registers.h: FIELD(xCSR, VW, 32, 1) */
#define CSR_VW  (1UL << 32)

/*
 * vw_run() ORs this into its result when the instruction trapped.  V_DIRTY is
 * vector 0, so the HISR byte on its own cannot say "trapped at vector 0"
 * apart from "did not trap".  Keep in step with VW_TRAPPED_BIT in
 * vw-dirty-cases.S.
 */
#define VW_TRAPPED  0x100u

/* vw-dirty-cases.S */
void vw_setup(void);
void vw_set_pred(unsigned width);
unsigned long vw_read_csr(void);
void vw_write_csr(unsigned long v);
unsigned vw_run(unsigned int ximm, unsigned int insn);

static int ml_streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* Name instructions rather than itable indices, which are generated. */
static int insn_by_name(const char *iname)
{
    int i;

    for (i = INSN_NONE + 1; i < INSN_LAST; i++) {
        if (ml_streq(tachyum_itable[i].iname, iname)) {
            return i;
        }
    }
    return -1;
}

/*
 * Does this entry take an operand in the 'rx' position?
 *
 * The proto packs one 9-bit descriptor per operand.  REG_OP() sets bit 8 to
 * mark a register operand and puts the Operand_Reg_Type in bits 5-7;
 * CONST_OP() stores a bare Operand_Imm_Type, and T_OP_LAST is 104, so a
 * constant operand never sets bit 8 and the two cannot be confused.
 */
static int proto_has_regx(const TACHYUM_itab *e)
{
    unsigned n;

    for (n = 0; n < TACHYUM_MAX_OPS; n++) {
        uint64_t slot = (e->proto >> (9 * n)) & 0x1FF;

        if (!(slot & 0x100)) {
            continue;                   /* constant, not a register */
        }
        if (((slot >> 5) & 0x7) == T_OP_RX) {
            return 1;
        }
    }
    return 0;
}

/*
 * Build the instruction word (and XIMM prefix word) for itable entry 'i' with
 * destination 'dst' and predicate designator 'pred'.
 *
 * free_bits is everything the entry does not claim: the top five bits are the
 * primary opcode and sop_mask covers the secondary, so what is left is where
 * the register and immediate fields live.  Masking with it means a field that
 * an entry encodes as opcode is never clobbered.  The IMM2 term is
 * load-bearing rather than decorative: without it the twelve vshf_i/vshfz_i
 * entries, whose 2-bit shuffle index sits outside their sop_mask, come out
 * bit-identical to their non-immediate siblings and decode as those instead.
 *
 * The prefix word is where care is needed.  Bits 18-22 of it are read by
 * get_F_REG_X() -- xopc bits 54:50 -- so for an instruction with an 'rx'
 * operand they name a vector register, and pointing them at v4 (which
 * vw_setup zeroes) gives an FMA a known addend.  For every other instruction
 * those same bits are the low end of the prefix's 23-bit immediate, and
 * setting bit 20 there means a 1 MB displacement: with the MMU off that
 * quietly reads or writes guest RAM a megabyte away from the scratch buffer
 * instead of faulting.  So the field is filled in only when the entry's proto
 * actually has an rx operand -- a per-instruction test, not a per-prefix one.
 * (Prefix is the wrong key: of the 4593 VRF-writing entries, 476 of the 492
 * PREFIX_XIMM_PV ones carry rx, but 16 do not, and 86 rx-carrying entries use
 * XIMM, XIMM_P, XIMM_EQL or XIMM_NEL instead -- counted host-side over the
 * opcode table when this was written.)
 *
 * tachyum-opc.h would supply TACHYUM_CONSTRUCT_OPCODE, but it also drags in
 * <stdio.h> and a printf() that will not link against the minilib, so the one
 * macro is spelled out here as CTOR().
 */
/*
 * The bits of an instruction word this entry does not claim: the top five are
 * the primary opcode, sop_mask covers the secondary.
 *
 * One definition, deliberately, because two consumers have to agree exactly.
 * vw_synth() masks the register fields it ORs in with this, and the sweep uses
 * it to decide whether the destination field can be varied at all -- i.e.
 * whether a case is scored or skipped.  If the two ever drifted apart, cases
 * would be scored against a destination the synthesis had quietly masked away,
 * and the failures that produced would look exactly like target defects.
 */
static uint32_t vw_free_bits(const TACHYUM_itab *e)
{
    return ~(0xF8000000u | e->sop_mask);
}

static void vw_synth(int i, unsigned dst, unsigned pred,
                     unsigned int *ximm, unsigned int *insn)
{
    uint32_t free_bits = vw_free_bits(&tachyum_itable[i]);

    *insn = CTOR(i)
          | ((uint32_t)(form_F_REG_D(dst) | form_F_REG_A(4) | form_F_REG_B(6) |
                        form_F_REG_P(pred) | form_F_IMM2(1)) & free_bits);

    if (tachyum_itable[i].prefix == PREFIX_NONE) {
        *ximm = 0;
        return;
    }
    *ximm = CTOR(tachyum_itable[i].prefix);
    if (proto_has_regx(&tachyum_itable[i])) {
        *ximm |= (uint32_t)form_F_REG_D(4);     /* bit 18 == REG_X -> v4 */
    }
}

static int check(const char *what, const char *iname, unsigned dst,
                 unsigned pred, unsigned width, unsigned expect_vw,
                 unsigned expect_fault)
{
    unsigned int ximm, insn;
    unsigned vector, got;
    int i = insn_by_name(iname);

    if (i < 0) {
        ml_printf("%s: FAIL no itable entry named %s\n", what, iname);
        return 1;
    }
    vw_synth(i, dst, pred, &ximm, &insn);

    vw_setup();
    vw_set_pred(width);
    vw_write_csr(vw_read_csr() & ~CSR_VW);

    vector = vw_run(ximm, insn);

    /*
     * A fault is its own outcome, distinct from both "ok" and "FAIL": the
     * sweep below hits hundreds of not-yet-implemented opcodes and must count
     * those separately rather than lump them into pass or fail.
     * expect_fault says whether THIS case is supposed to trap; either
     * way, "FAULT"/"ok (faulted...)" never share a token with "FAIL" so the
     * two categories stay greppable apart.
     */
    if (expect_fault) {
        if (!vector) {
            ml_printf("%s: FAIL expected a fault, none occurred\n", what);
            return 1;
        }
        ml_printf("%s: ok (faulted as expected, vector %d)\n", what,
                  (int)(vector & ~VW_TRAPPED));
        return 0;
    }
    if (vector) {
        ml_printf("%s: FAULT vector %d\n", what, (int)(vector & ~VW_TRAPPED));
        return 1;
    }
    got = !!(vw_read_csr() & CSR_VW);
    if (got != expect_vw) {
        ml_printf("%s: FAIL expected VW=%d got %d\n", what, (int)expect_vw,
                  (int)got);
        return 1;
    }
    ml_printf("%s: ok\n", what);
    return 0;
}

struct vw_case {
    const char *what;
    const char *iname;
    unsigned dst;
    unsigned pred;
    unsigned width;             /* bytes made active in p2 */
    unsigned expect_vw;
    unsigned expect_fault;      /* 1 if this case is expected to trap */
};

/*
 * vadd1 is a vector-destination op; pand is a predicate-destination one.  For
 * each, one destination above the v2/p2 threshold and one below, and for the
 * vector op both the unpredicated (p0, inline gvec) and predicated (p2,
 * helper) translation arms -- pand encodes its predicate field as opcode, so
 * it has only the one arm.
 *
 * The last two cases cover the parts of the harness the first six do not.
 * xvamadd_f carries a PREFIX_XIMM_PV prefix and an rx operand, so it is the
 * only case that exercises the two-word stub, the two-word patch and the
 * REG_X arm of vw_synth().  The final case repeats the passing 'vadd1 v2 p2'
 * with an *empty* predicate: VW is a property of the instruction, not of how
 * many lanes it happened to write, so a mask that selects nothing must still
 * set it.  That is the spec's headline claim, and it also exercises
 * vw_set_pred()'s width-0 contract.
 *
 * The last two cases prove the fault-and-resume path itself, which the sweep
 * over all 4593 VRF-writing opcodes below leans on hard: a good many of those
 * opcodes are not yet implemented by QEMU and will trap through
 * gen_exception_illegal() rather than complete.  'illop' synthesizes a
 * guaranteed-to-fault word (see vw_synth()/find_insn()'s default-to-ILLOP
 * behaviour: an all-zero low byte always resolves to INSN_ILLOP, regardless
 * of the dst/pred bits vw_synth() ORs in above it) and checks that vw_run()
 * reports it as a fault -- not a hang (the handler failing to resume at the
 * stub's 'ret'), not a silent pass (the fault going unnoticed), and not a
 * repeated trap (resuming at the faulting PC instead of past it).  The case
 * immediately after it reruns a known-good instruction and must still pass:
 * that is what catches a handler which clobbered a register the C caller
 * (or the next stub's operand setup) had live -- a bug that would otherwise
 * surface as an intermittent, hard-to-reproduce failure only once the sweep
 * is running thousands of cases back-to-back.
 */
static const struct vw_case cases[] = {
    { "vadd1 v2 p0",       "vadd1",     2, 0, 127, 1, 0 },
    { "vadd1 v2 p2",       "vadd1",     2, 2, 127, 1, 0 },
    { "vadd1 v1 p0",       "vadd1",     1, 0, 127, 0, 0 },
    { "vadd1 v1 p2",       "vadd1",     1, 2, 127, 0, 0 },
    { "pand p2",           "pand",      2, 0, 127, 1, 0 },
    { "pand p1",           "pand",      1, 0, 127, 0, 0 },
    { "xvamadd_f v2 p0",   "xvamadd_f", 2, 0, 127, 1, 0 },
    { "vadd1 v2 p2 empty", "vadd1",     2, 2,   0, 1, 0 },
    { "illop",             "illop",     0, 0, 127, 0, 1 },
    { "vadd1 v2 p2 after fault", "vadd1", 2, 2, 127, 1, 0 },
};

/*
 * ---------------------------------------------------------------------------
 * The sweep.
 * ---------------------------------------------------------------------------
 *
 * The predication flavours.  'pred' is the 4-bit P field: 0 selects p0 (always
 * true, i.e. unpredicated -- the inline-gvec fast path), 2 selects p2 with
 * zeroing, 10 selects p2 with merging and 8 is m0, the single-element mode.
 * 'pred_width' is what p2 is set to; the two -empty flavours set it to zero
 * lanes, which is the spec's headline claim: VW is a property of the
 * instruction, not of how many lanes it happened to write, so a mask that
 * selects nothing must set it all the same.
 *
 * needs_pred marks a flavour that only means anything when the entry actually
 * takes a predicate source; for an unpredicated instruction the P field is
 * either opcode or ignored, so running the other five flavours would just be
 * five more copies of the p0 case.
 *
 * Caveat on m0, verified host-side against find_insn(): for 1002 of the 3028
 * predicated entries the m0 designator is not merely a predicate mode, it
 * re-decodes the word to a *sibling* instruction -- 'vmov_b' with P=8 is
 * 'fmov_of', the scalar form.  (find_insn() distinguishes the two on a bit
 * that is outside the vector entry's own sop_mask, so free_bits cannot
 * protect it.)  Those cases still test a real instruction with a real
 * destination in the D field, so their verdicts are sound, but the iname on
 * an m0 FAIL line is the entry the word was built from, not necessarily the
 * one that executed.  Read m0 lines as "this encoding", not "this mnemonic".
 */
struct flavor {
    const char *name;
    unsigned    pred;           /* P field value */
    unsigned    pred_width;     /* argument to vw_set_pred, for p2/m2 */
    int         needs_pred;     /* skip for unpredicated instructions */
};

static const struct flavor flavors[] = {
    { "p0",        0,  127, 0 },
    { "p2",        2,  127, 1 },
    { "p2-empty",  2,    0, 1 },
    { "m2",       10,  127, 1 },
    { "m2-empty", 10,    0, 1 },
    { "m0",        8,  127, 1 },
};
#define NFLAVORS (sizeof(flavors) / sizeof(flavors[0]))

/* Above and below the threshold: v2/p2 must set VW, v1/p1 must not. */
static const unsigned dsts[] = { 2, 1 };
#define NDSTS (sizeof(dsts) / sizeof(dsts[0]))

/*
 * Failure reporting.
 *
 * The sweep is tens of thousands of cases, and failures do not arrive one at a
 * time: a regression in a single translate.c macro fails every instruction
 * expanded from it, so a realistic failure count is hundreds or thousands.
 * Printing the first N in iteration order would then spend the whole budget on
 * one flavour and a handful of adjacent itable entries -- true, and useless for
 * working out which translate.c families are implicated.  The loop runs
 * flavour-outermost, so "the first N" is literally "the first N entries of the
 * itable that fail under p0".
 *
 * The cap is spent on spread instead, along two axes:
 *
 *   - the *signature*, (flavour, expected VW).  Which of the twelve a failure
 *     lands in says a great deal: expected 1 / got 0 is a path that omits the
 *     VW set, expected 0 / got 1 is a path that sets it with no RD >= 2 guard,
 *     and the flavour picks out which translation arm ran.  Each signature
 *     gets at most SIG_QUOTA lines, so no single one can eat the budget.
 *   - the *family*, the iname up to its first '_' with trailing digits
 *     removed, so vadd1/vadd2/vadd_i_b all collapse to "vadd".  It is a rough
 *     stand-in for the translate.c macro behind the instruction, which the
 *     guest cannot see; within a signature only the first failure of each
 *     family prints, so the quota is spent on genuinely different things
 *     rather than on sixteen widths of one operation.
 *
 * The aggregate counts per signature are printed in full afterwards, so
 * nothing is hidden by the cap: the lines are examples, the counts are the
 * data.
 */
/*
 * The line cap is derived rather than a round literal.  The per-signature quota
 * is the real bound -- twelve signatures times SIG_QUOTA is 36 -- so a
 * hand-picked cap above that could never fire and would only oversize
 * printed_keys[], while one below it would silently override the quota policy.
 * Deriving it says what is actually true and cannot drift if either factor is
 * retuned; it is the bound on printed_keys[], not live policy.
 */
#define SIG_QUOTA       3
#define FAIL_LINE_CAP   (NFLAVORS * 2 * SIG_QUOTA)
#define FAM_MAX         16

struct fail_key {
    char     fam[FAM_MAX];
    unsigned flavor;
    unsigned expect;
};

static struct fail_key printed_keys[FAIL_LINE_CAP];
static unsigned n_printed;
static unsigned sig_count[NFLAVORS][2];
static unsigned sig_printed[NFLAVORS][2];

/*
 * Faults per flavour, printed alongside the failure signatures.  Without it,
 * implementing one of the currently-untranslatable instructions moves cases out
 * of 'fault' and into 'pass' or 'fail', and three of the four summary numbers
 * change at once with nothing in the reference to say which flavour moved or
 * why.  Broken out, the diff shows it.
 */
static unsigned flavor_fault[NFLAVORS];

static void iname_family(const char *n, char *out)
{
    unsigned k = 0;

    while (n[k] && n[k] != '_' && k < FAM_MAX - 1) {
        out[k] = n[k];
        k++;
    }
    while (k > 1 && out[k - 1] >= '0' && out[k - 1] <= '9') {
        k--;
    }
    out[k] = '\0';
}

static void report_failure(const char *iname, unsigned f, unsigned dst,
                           unsigned expect, unsigned got)
{
    char fam[FAM_MAX];
    unsigned k;

    sig_count[f][expect]++;

    if (n_printed >= FAIL_LINE_CAP || sig_printed[f][expect] >= SIG_QUOTA) {
        return;
    }
    iname_family(iname, fam);
    for (k = 0; k < n_printed; k++) {
        if (printed_keys[k].flavor == f && printed_keys[k].expect == expect &&
            ml_streq(printed_keys[k].fam, fam)) {
            return;                     /* signature already has an example */
        }
    }
    for (k = 0; fam[k]; k++) {
        printed_keys[n_printed].fam[k] = fam[k];
    }
    printed_keys[n_printed].fam[k] = '\0';
    printed_keys[n_printed].flavor = f;
    printed_keys[n_printed].expect = expect;
    n_printed++;
    sig_printed[f][expect]++;

    ml_printf("FAIL %s %s D=%d expected %d got %d\n", iname, flavors[f].name,
              (int)dst, (int)expect, (int)got);
}

static int vw_selected(const TACHYUM_itab *e)
{
    if (!e->dst_vregs && !e->dst_pregs) {
        return 0;
    }
    if (e->iname[0] == '#') {
        return 0;              /* fake internal insn, as find_insn's own scan */
    }
    return 1;
}

/*
 * Instructions this test refuses to execute, because executing them takes
 * QEMU itself down rather than producing a verdict.
 *
 * The list is empty: vsada_l_b was the only entry, and issue #421 -- its
 * twenty-pass gvec expansion exhausting TCG_MAX_TEMPS, which tb_gen_code()
 * mistakes for an oversized block and retries until it trips
 * assert(max_insns > 1) -- is fixed, so every instruction in the table now
 * translates.
 *
 * The mechanism stays because it is what keeps a future crasher visible.  Any
 * entry's cases are counted -- as skips, never as passes -- and the exclusion
 * is announced on the console, so this cannot silently grow into a list of
 * "instructions we gave up on".
 */
static const char *const vw_crashers[] = {
    NULL,                   /* keep the array non-empty; skipped below */
};
#define NCRASHERS (sizeof(vw_crashers) / sizeof(vw_crashers[0]))

static int vw_crashes_qemu(const TACHYUM_itab *e)
{
    unsigned k;

    for (k = 0; k < NCRASHERS; k++) {
        if (vw_crashers[k] && ml_streq(e->iname, vw_crashers[k])) {
            return 1;
        }
    }
    return 0;
}

/*
 * Flavour outer, instruction inner, so the fixture setup runs six times rather
 * than 39466 times.
 *
 * What can be hoisted is decided by what the instruction under test can write,
 * and that is exactly the D field: all 4593 selected entries put their single
 * destination in RD (checked against the protos -- none has a GPR destination,
 * none has more than one destination, none puts a destination in RA, RB or
 * RX).  D is 2 or 1 here, so a case can clobber v2/v1/p2/p1 and nothing else.
 * hivt, hdcsr, UVCR.VL, v4, v6 and p4 are therefore stable for the whole
 * flavour, but p2 is not: a predicate-destination instruction with D=2
 * overwrites the very mask the next case needs, so vw_set_pred() stays inside
 * the loop.  It also has to run *before* the CSR clear, because writing p2 is
 * itself a VW-setting event.
 */
static void sweep(void)
{
    unsigned f, c, d, n_insn = 0, n_pred = 0, n_case = 0;
    unsigned n_pass = 0, n_fail = 0, n_fault = 0, n_skip = 0;
    int i;

    for (i = INSN_NONE + 1; i < INSN_LAST; i++) {
        if (vw_selected(&tachyum_itable[i])) {
            n_insn++;
            if (tachyum_itable[i].src_pregs) {
                n_pred++;      /* the five predicated flavours apply to these */
            }
        }
    }
    for (c = 0; c < NCRASHERS; c++) {
        if (vw_crashers[c]) {
            ml_printf("vw-dirty: excluding %s -- translating it aborts QEMU\n",
                      vw_crashers[c]);
        }
    }
    /*
     * In the output, not only in the source: this reference is what gets read
     * when the failures are worked through, and an m0 line naming a vector
     * mnemonic whose scalar sibling actually executed will otherwise send
     * someone into the wrong translate.c path.  It also explains why the
     * m0 counts sit above the other predicated flavours.
     *
     * The denominator is derived so that it tracks an opcode-table re-sync.
     * The numerator cannot be: deciding whether m0 re-decodes a given word
     * needs find_insn(), which is target-side.  1002 was measured host-side
     * against find_insn() when this was written and is a rough figure --
     * re-measure it if the note is ever revised, but nothing depends on it.
     */
    ml_printf("vw-dirty: note -- for roughly 1002 of the %d predicated entries "
              "the m0 designator re-decodes the word to a scalar sibling "
              "instruction, so an iname on an m0 line names the encoding "
              "tested, not necessarily the instruction that executed\n",
              (int)n_pred);

    for (f = 0; f < NFLAVORS; f++) {
        vw_setup();

        for (i = INSN_NONE + 1; i < INSN_LAST; i++) {
            const TACHYUM_itab *e = &tachyum_itable[i];
            uint32_t free_bits;

            if (!vw_selected(e)) {
                continue;
            }
            if (flavors[f].needs_pred && !e->src_pregs) {
                continue;
            }
            free_bits = vw_free_bits(e);

            for (d = 0; d < NDSTS; d++) {
                unsigned int ximm, insn;
                unsigned vector, got, expect = dsts[d] >= 2;

                n_case++;
                /*
                 * The entry encodes part of the destination register field as
                 * opcode, so the destination cannot be varied and the case
                 * says nothing about VW.  Counted, never passed.  Likewise the
                 * handful of instructions that take the emulator down instead
                 * of faulting.
                 *
                 * The test demands the *whole* field be free, not merely some
                 * of it.  A partially-claimed field is the dangerous case:
                 * vw_synth() masks the destination down to whatever bits are
                 * free, the instruction runs against a register that is
                 * neither 2 nor 1, and the resulting mismatch lands in the
                 * reference looking like a target defect.
                 *
                 * The free_bits half of this test is dormant, and deliberately
                 * so: no entry claims any D bit today, so it has never fired --
                 * all 12 skips in the reference come from vw_crashes_qemu()
                 * below.  It is a safety net for a future opcode re-sync, not
                 * load-bearing behaviour today.  sop_mask comes from binutils
                 * and is re-synced, and surviving that sync is the whole point,
                 * so it must fail closed rather than open.
                 */
                if (((0x1Fu << 18) & free_bits) != (0x1Fu << 18) ||
                    vw_crashes_qemu(e)) {
                    n_skip++;
                    continue;
                }

                vw_synth(i, dsts[d], flavors[f].pred, &ximm, &insn);
                vw_set_pred(flavors[f].pred_width);
                vw_write_csr(vw_read_csr() & ~CSR_VW);

                vector = vw_run(ximm, insn);
                if (vector) {
                    n_fault++;          /* not implemented, or illegal here */
                    flavor_fault[f]++;
                    continue;
                }
                got = !!(vw_read_csr() & CSR_VW);
                if (got == expect) {
                    n_pass++;
                } else {
                    n_fail++;
                    report_failure(e->iname, f, dsts[d], expect, got);
                }
            }
        }
    }

    if (n_fail > n_printed) {
        ml_printf("... and %d more failures\n", (int)(n_fail - n_printed));
    }
    for (f = 0; f < NFLAVORS; f++) {
        for (d = 0; d < 2; d++) {
            if (sig_count[f][d]) {
                ml_printf("vw-dirty: sig %s expected %d: %d failures\n",
                          flavors[f].name, (int)d, (int)sig_count[f][d]);
            }
        }
    }
    for (f = 0; f < NFLAVORS; f++) {
        ml_printf("vw-dirty: fault %s: %d\n", flavors[f].name,
                  (int)flavor_fault[f]);
    }
    /*
     * The legend goes in the output, not just in the Makefile: a console diff
     * is what a maintainer actually reads, and every count below the FAIL lines
     * moves for reasons that are not defects.  Saying which one is the verdict,
     * right next to it, is what keeps a routine opcode re-sync from being read
     * as a regression (or the reverse).
     */
    ml_printf("vw-dirty: legend -- 'fail' below is the only defect signal; the "
              "instruction, case, fault and skip counts move legitimately with "
              "an opcode-table re-sync, in which case regenerate this reference "
              "(see tests/tcg/tachyum/Makefile.softmmu-target)\n");
    ml_printf("vw-dirty: %d instructions, %d cases\n", (int)n_insn,
              (int)n_case);
    ml_printf("vw-dirty: %d pass, %d fail, %d fault, %d skip\n", (int)n_pass,
              (int)n_fail, (int)n_fault, (int)n_skip);
}

int main(void)
{
    unsigned i;
    int failures = 0;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        failures += check(cases[i].what, cases[i].iname, cases[i].dst,
                          cases[i].pred, cases[i].width, cases[i].expect_vw,
                          cases[i].expect_fault);
    }
    ml_printf("vw-dirty: preamble %d of %d cases failed\n", failures,
              (int)(sizeof(cases) / sizeof(cases[0])));

    sweep();

    return failures;
}
