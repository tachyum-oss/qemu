/*
 * Every instruction the opcode table marks TACHYUM_OP_FLAGS_WR_RD_32z -- a
 * word-view GPR destination, "RD.Zn" in the proto -- must leave that GPR
 * zero-extended: bits 63:32 clear, whatever junk the operands carried.
 *
 * That contract used to be enforced one translator at a time (a trailing
 * ext32u here, a set_gpr_i32_zx() there), and nothing checked any of them;
 * the #325/#336 stale-top-32-bits bugs were exactly a site that forgot.
 * target/tachyum/translate.c now applies the canonicalization centrally in
 * tachyum_insn_translate(), keyed on the same table flag this test selects
 * by, so the two check each other the way vw-dirty checks the CSR.VW hoist.
 *
 * The sweep synthesizes each encoding from the opcode table the way
 * system/vw-dirty.c does: primary+secondary opcode from the entry, register
 * fields OR-ed in and masked to the bits the entry does not claim as opcode.
 * The destination is pre-loaded with upper-bit junk, so an instruction that
 * fails to write it at all fails the check too rather than passing by
 * accident; the sources hold junk in bits 63:32 with bit 31 set, so a
 * translator that sign-extends where it should zero-extend, or lets a
 * 64-bit intermediate leak through, produces a non-zero upper half.
 *
 * None of the selected entries reads or writes memory (checked against the
 * table's RD_MEM/WR_MEM flags host-side, and asserted again here), so junk
 * operands cannot fault through an address; what can still fault is a
 * reserved sub-encoding the zero-filled fields happen to select, which the
 * SIGILL path counts and reports rather than failing.  The fault list is a
 * function of the opcode table and of which translators reject what, so it
 * may legitimately move on a binutils re-sync; the defect signal is solely
 * the FAIL count.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <inttypes.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "tachyum-opc-generated.h"

/* target/tachyum/tachyum-opc.h spells this TACHYUM_POP_POS. */
#define CTOR(i) ((((TACHYUM_OPC)tachyum_itable[i].pop) << 27) \
                 | tachyum_itable[i].sop)

/*
 * The stub.  Operands and result travel through memory, not argument
 * registers: this binary is also built by the register-windows toolchain
 * (the -rw-abi CI job), where a jsr pushes a window and the flat r24-args /
 * r24-result convention does not hold.  canon_in[] and canon_out are the
 * ABI-neutral interface; r3-r6 are global (non-windowed) registers under
 * both ABIs and are saved around their use anyway.  The synthesized word
 * names r5 as its destination and r4/r6 as its register sources.  The
 * patched slot is its own 16-byte group: an XIMM prefix and the word it
 * prefixes must not straddle a group boundary, and the r5 readback stays
 * out of the patched group so it cannot share an issue group with the
 * instruction that writes it.
 */
uint64_t canon_in[3];                   /* jd, ja, jb */
uint64_t canon_out;

__asm__(".pushsection .text\n"
        ".balign 16\n"
        ".globl canon_stub\n"
        ".type canon_stub, @function\n"
        "canon_stub:\n"
        "\tadd sp, -32\n"
        "\tstl [sp], r3\n"
        "\tstl [sp + 8], r4\n"
        "\tstl [sp + 16], r5\n"
        "\tstl [sp + 24], r6\n"
        "\tla r3, :xpcrel36:canon_in\n"
        "\tldl r5, [r3]\n"
        "\tldl r4, [r3 + 8]\n"
        "\tldl r6, [r3 + 16]\n"
        ".balign 16\n"
        ".globl canon_slot\n"
        "canon_slot:\n"
        "\tnop\n"                       /* patched: XIMM prefix, or left nop */
        "\tnop\n"                       /* patched: the instruction */
        "\tnop\n"
        "\tnop\n"
        "\tla r3, :xpcrel36:canon_out\n"
        "\tstl [r3], r5\n"
        "\tldl r3, [sp]\n"
        "\tldl r4, [sp + 8]\n"
        "\tldl r5, [sp + 16]\n"
        "\tldl r6, [sp + 24]\n"
        "\tadd sp, 32\n"
        "\tret\n"
        ".size canon_stub, . - canon_stub\n"
        ".popsection\n");

extern void canon_stub(void);
extern uint32_t canon_slot[4];

static uint32_t slot_nop[2];            /* the assembled nops, saved at start */

static sigjmp_buf resume;
static volatile int fault_sig;

static void on_fault(int sig, siginfo_t *si, void *uc)
{
    fault_sig = sig;
    siglongjmp(resume, 1);
}

/*
 * Junk for the vector sources: about half the swept entries are horizontal
 * reductions and the like, reading their A/B fields as v4/v6.  All-zero
 * vectors would make almost any reduction canonical by accident, so load
 * every byte with something.
 */
static void fill_vregs(void)
{
    static uint8_t buf[256];
    unsigned i;

    for (i = 0; i < sizeof(buf); i++) {
        buf[i] = 0x80 | (i * 37);       /* sign bits set in every element view */
    }
    __asm__ __volatile__("vld b4, p0, [%0]\n\t"
                         "vld b6, p0, [%1]\n\t"
                         : : "r"(buf), "r"(buf + 128)
                         : "memory", "v4", "v6");
}

/* Bits of the instruction word the entry does not claim as opcode. */
static uint32_t free_bits(const TACHYUM_itab *e)
{
    return ~(0xF8000000u | e->sop_mask);
}

/* Does the proto carry an operand in the prefix word's 'rx' position? */
static int proto_has_regx(const TACHYUM_itab *e)
{
    unsigned n;

    for (n = 0; n < TACHYUM_MAX_OPS; n++) {
        uint64_t slot = (e->proto >> (9 * n)) & 0x1FF;

        if ((slot & 0x100) && ((slot >> 5) & 0x7) == T_OP_RX) {
            return 1;
        }
    }
    return 0;
}

static void patch_slot(uint32_t ximm, uint32_t insn)
{
    canon_slot[0] = ximm ? ximm : slot_nop[0];
    canon_slot[1] = insn;
    __builtin___clear_cache((char *)canon_slot, (char *)(canon_slot + 4));
}

/*
 * Run entry i and check the invariant with one junk assignment.
 * Returns 0 ok, 1 fail, -1 fault.
 */
static int run_one(int i, uint64_t jd, uint64_t ja, uint64_t jb, uint64_t *got)
{
    const TACHYUM_itab *e = &tachyum_itable[i];
    uint32_t insn, ximm = 0;

    insn = (uint32_t)CTOR(i)
         | ((uint32_t)(form_F_REG_D(5) | form_F_REG_A(4) | form_F_REG_B(6)
                       | form_F_IMM2(1)) & free_bits(e));

    if (e->prefix != PREFIX_NONE && e->prefix != PREFIX_XIMM_OPT) {
        ximm = (uint32_t)CTOR(e->prefix);
        if (proto_has_regx(e)) {
            ximm |= (uint32_t)form_F_REG_D(4);  /* rx <- r4, more junk */
        }
    }

    patch_slot(ximm, insn);

    canon_in[0] = jd;
    canon_in[1] = ja;
    canon_in[2] = jb;
    if (sigsetjmp(resume, 1)) {
        return -1;
    }
    canon_stub();
    *got = canon_out;
    return (*got >> 32) ? 1 : 0;
}

int main(void)
{
    static const uint64_t junk[2][3] = {
        { 0xf00dface55aa55aaull, 0xdeadbeef80000001ull, 0xbadc0ffe7fffffffull },
        { 0xffffffff00000000ull, 0x8000000180000001ull, 0x00000001ffffffffull },
    };
    struct sigaction sa = { 0 };
    int swept = 0, passed = 0, faulted = 0, failed = 0, skipped = 0;
    uint64_t got;
    int i, p;

    memcpy(slot_nop, canon_slot, sizeof(slot_nop));

    {
        long pg = sysconf(_SC_PAGESIZE);
        uintptr_t base = (uintptr_t)canon_slot & ~(pg - 1);

        if (mprotect((void *)base, ((uintptr_t)canon_slot - base) + 16,
                     PROT_READ | PROT_WRITE | PROT_EXEC)) {
            printf("FAIL mprotect\n");
            return 1;
        }
    }

    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);

    fill_vregs();

    /*
     * Machinery guards, known by inspection.  add_w with known operands pins
     * the whole path -- synthesis, patching, the stub ABI, the readback: a
     * stub that never ran the patched word would return the junk dst.  The
     * all-zero word is INSN_ILLOP however the free fields are filled (see
     * find_insn()), and proves a fault is reported as a fault -- not a hang,
     * not a pass -- before the sweep leans on that path a few hundred times.
     */
    for (i = INSN_NONE + 1; i < INSN_LAST; i++) {
        if (tachyum_itable[i].iname
            && !strcmp(tachyum_itable[i].iname, "add_w")) {
            if (run_one(i, junk[0][0], 0xdead00000000000aull,
                        0xbeef000000000014ull, &got) || got != 30) {
                printf("FAIL add_w machinery check: got %#" PRIx64 "\n", got);
                return 1;
            }
            break;
        }
    }
    if (i == INSN_LAST) {
        printf("FAIL no add_w in the itable\n");
        return 1;
    }
    patch_slot(0, 0);
    if (!sigsetjmp(resume, 1)) {
        canon_stub();
        printf("FAIL all-zero word did not fault\n");
        return 1;
    }

    for (i = INSN_NONE + 1; i < INSN_LAST; i++) {
        const TACHYUM_itab *e = &tachyum_itable[i];

        if (!e->iname || !(e->flags & TACHYUM_OP_FLAGS_WR_RD_32z)) {
            continue;
        }
        /*
         * The invariant is about a register destination; a memory-touching
         * entry with this flag would need addresses, not junk.  The table
         * has none today -- keep it that way or teach this test addresses.
         */
        if (e->flags & (TACHYUM_OP_FLAGS_RD_MEM | TACHYUM_OP_FLAGS_WR_MEM)) {
            printf("FAIL %s: WR_RD_32z entry touches memory\n", e->iname);
            failed++;
            continue;
        }
        /* Unsweepable: the destination field is (partly) opcode. */
        if ((form_F_REG_D(31) & free_bits(e)) != form_F_REG_D(31)) {
            skipped++;
            continue;
        }

        swept++;
        for (p = 0; p < 2; p++) {
            int r = run_one(i, junk[p][0], junk[p][1], junk[p][2], &got);

            if (r < 0) {
                printf("fault: %s (sig %d)\n", e->iname, fault_sig);
                faulted++;
                break;
            } else if (r) {
                printf("FAIL %s: junk set %d left rd = %#018" PRIx64 "\n",
                       e->iname, p, got);
                failed++;
                break;
            } else if (p == 1) {
                passed++;
            }
        }
    }

    printf("swept %d: %d pass, %d fault, %d skipped-unencodable, %d FAIL\n",
           swept, passed, faulted, skipped, failed);
    return failed || !passed ? 1 : 0;
}
