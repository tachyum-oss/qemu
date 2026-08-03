/*
 * Which fault a memory access reports when more than one applies (issue #452).
 *
 * The port used to leave the alignment check to TCG's generic softmmu code,
 * which runs it before calling the target at all; since #452 it is the first
 * thing tachyum_cpu_tlb_fill_align() does, ahead of the page walk, so the
 * ordering is the port's own statement of the architectural fault priority
 * rather than an accident of what generic code happened to do.  Two things
 * follow, and neither is visible from an ordinary access:
 *
 *   the check still happens   The hook runs only on a TLB miss; on a hit
 *                             generic code checks alignment itself.  So an
 *                             address the guest has already touched cannot
 *                             tell a working hook from one whose alignment
 *                             arm was dropped -- the access has to be aimed
 *                             at a page nothing has ever formed an address
 *                             in.  Without the arm those cases do not fault
 *                             at all: the fill succeeds and the misaligned
 *                             access simply completes.
 *
 *   alignment comes first     An access can be misaligned *and* fault for a
 *                             reason found later.  The ISA's per-instruction
 *                             exception lists (isa-gen, input/yaml/
 *                             isa_inst_master.yml) name the memory faults in
 *                             one invariant order for every memory opcode --
 *                             F_UNALGN_D, F_UADDR_D, F_PRIV_D, F_PAGE_D, ...
 *                             -- and V_UNALGN is first.
 *
 * With the MMU off there is no page walk to lose the race to, so the pair
 * checked here is V_UNALGN against the F_NORAM the same access reports when
 * it is aligned: a physical address with nothing behind it.  The
 * V_UNALGN-vs-V_PAGE pair needs page tables, which this harness does not
 * build; the baremetal MMU images on NAS are where that lives.
 *
 * A clean run prints nothing but the final PASS.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <minilib.h>

/* target/tachyum/cpu_registers.h: enum TachyumVectNum */
#define V_GENERAL	7
#define V_UNALGN	9

/* target/tachyum/cpu_registers.h: enum TachyumFaultOrder */
#define F_UNALGN_D	50
#define F_NORAM		60

/* FIELD(xISR, VECTOR, 0, 8) / (ORDER, 8, 8) / (R, 33, 1) / (W, 34, 1) */
#define ISR_VECTOR(isr)	((isr) & 0xff)
#define ISR_ORDER(isr)	(((isr) >> 8) & 0xff)
#define ISR_R(isr)	(((isr) >> 33) & 1)
#define ISR_W(isr)	(((isr) >> 34) & 1)

#define PAGE_SIZE	4096

/*
 * Addresses nothing has touched, as absolute constants rather than as objects:
 * a static array would be in .bss, which the image's own startup walks.
 *
 * The tests here run '-M virt -m 256M', so DRAM is 0 to 0x1000_0000 and every
 * device sits at 0x8000_0000_0000 or above (hw/tachyum/virt.c).  128M into
 * DRAM is therefore real memory the image never reaches -- it loads at 2M and
 * is a few pages long -- and 512M is past the end of it, decoding to nothing.
 * One page per case, so no case is warmed by another.
 */
#define COLD_RAM	0x08000000UL
#define COLD_RAM_LD	(COLD_RAM + 0 * PAGE_SIZE)
#define COLD_RAM_ST	(COLD_RAM + 1 * PAGE_SIZE)
#define WARM_RAM	(COLD_RAM + 2 * PAGE_SIZE)

#define NORAM		0x20000000UL
#define NORAM_LD	(NORAM + 0 * PAGE_SIZE)
#define NORAM_ST	(NORAM + 1 * PAGE_SIZE)

extern unsigned long fo_trap_pc, fo_trap_isr, fo_trap_ifa, fo_trap_count;

void fo_install_handler(void);

void fo_case_ld(unsigned long addr);
void fo_case_st(unsigned long addr);

extern char fo_insn_ld[], fo_insn_st[];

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

/*
 * Run one access and check the whole fault record against what that address
 * should produce.  'is_store' picks both the case to run and which of the
 * xISR R/W bits has to be set; a vector of 0 means the access must complete.
 */
static void expect(const char *name, unsigned long addr, int is_store,
                   unsigned long vector, unsigned long order)
{
    fo_trap_count = 0;
    fo_trap_isr = 0;
    fo_trap_ifa = 0;
    fo_trap_pc = 0;

    if (is_store) {
        fo_case_st(addr);
    } else {
        fo_case_ld(addr);
    }

    if (vector == 0) {
        check(name, "fault count", fo_trap_count, 0);
        return;
    }

    check(name, "fault count", fo_trap_count, 1);
    if (fo_trap_count != 1) {
        return;
    }

    check(name, "ISR vector", ISR_VECTOR(fo_trap_isr), vector);
    check(name, "ISR order", ISR_ORDER(fo_trap_isr), order);
    check(name, "ISR R", ISR_R(fo_trap_isr), is_store ? 0 : 1);
    check(name, "ISR W", ISR_W(fo_trap_isr), is_store ? 1 : 0);
    check(name, "faulting address", fo_trap_ifa, addr);
    check(name, "reported PC", fo_trap_pc,
          (unsigned long)(is_store ? fo_insn_st : fo_insn_ld));
}

int main(void)
{
    fo_install_handler();

    /*
     * Cold pages, and each used exactly once, so the fault can only have come
     * out of the fill hook: on the way in the page is not in the softmmu TLB,
     * and generic code checks alignment only when it is.  These are the cases
     * that fail outright -- no fault at all -- if the hook's alignment arm
     * goes away, and they must come first, before anything warms the pages.
     */
    expect("ld unaligned cold RAM", COLD_RAM_LD + 1, 0, V_UNALGN, F_UNALGN_D);
    expect("st unaligned cold RAM", COLD_RAM_ST + 1, 1, V_UNALGN, F_UNALGN_D);

    /*
     * The same page warm, twice: aligned to bring it into the TLB, then
     * misaligned so the check that fires is generic code's.  Both paths have
     * to give the same answer, which is why the hook's arm may not simply
     * defer to it.
     */
    expect("ld aligned warm RAM", WARM_RAM, 0, 0, 0);
    expect("ld unaligned warm RAM", WARM_RAM + 1, 0, V_UNALGN, F_UNALGN_D);
    expect("st aligned warm RAM", WARM_RAM, 1, 0, 0);
    expect("st unaligned warm RAM", WARM_RAM + 1, 1, V_UNALGN, F_UNALGN_D);

    /*
     * Nothing behind the address.  Misaligned first, then aligned: the second
     * of each pair says what that access reports once alignment is out of the
     * way, so the pair is the priority statement -- same address, same
     * instruction, and V_UNALGN wins over F_NORAM.
     */
    expect("ld unaligned unbacked", NORAM_LD + 1, 0, V_UNALGN, F_UNALGN_D);
    expect("ld aligned unbacked", NORAM_LD, 0, V_GENERAL, F_NORAM);
    expect("st unaligned unbacked", NORAM_ST + 1, 1, V_UNALGN, F_UNALGN_D);
    expect("st aligned unbacked", NORAM_ST, 1, V_GENERAL, F_NORAM);

    if (failures) {
        ml_printf("FAIL: %d check(s) failed\n", failures);
        return 1;
    }

    ml_printf("PASS\n");
    return 0;
}
