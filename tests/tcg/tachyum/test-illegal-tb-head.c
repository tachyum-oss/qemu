/*
 * An instruction QEMU cannot translate, placed at the head of a translation
 * block, must fault the guest -- not kill the emulator.
 *
 * target/tachyum/translate.c used to raise the illegal-instruction exception
 * from tachyum_tr_translate_insn() and return *without advancing pc_next*.
 * The translator loop sizes a block as pc_next - pc_first, so when such an
 * instruction was the first of a block that left tb->size == 0 and upstream's
 * setjmp_gen_code() died on 'assert(tb->size != 0)'.  A guest cannot defend
 * against that: any jump into an unimplemented opcode took the emulator down
 * (issue #420).
 *
 * The instruction below is real -- it decodes, so it is not a made-up bit
 * pattern the decoder would reject early -- but tachyum_translate_func[] has
 * no entry for it, which is the case that reached the broken path.  If it ever
 * gains an implementation this test starts passing for the wrong reason, so it
 * checks that the instruction still faults rather than merely that the process
 * survived.
 *
 * The XIMM-prefixed form is deliberately not covered here.  It was immune to
 * the assert -- pc_next has already been advanced once for the prefix word by
 * the time the instruction is looked up -- though its blocks were still sized
 * 4 rather than 8, which matters only for self-modifying code.  That is
 * covered by the system-mode sweep in system/vw-dirty.c, which patches its
 * stubs at runtime.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

/*
 * Its own 16-byte group, so the untranslatable word is the first instruction
 * of the block a call to it starts.  That is the whole point of the test: put
 * it second and the block is non-empty whatever the translator does, and the
 * defect this guards against goes unnoticed.
 */
__asm__(".text\n"
        ".balign 16\n"
        ".globl illegal_at_head\n"
        ".type illegal_at_head, @function\n"
        "illegal_at_head:\n"
        "\tvsprods h2, p0, b4, b6\n"     /* decodes; has no translator */
        "\tret\n"
        ".size illegal_at_head, . - illegal_at_head\n");

extern void illegal_at_head(void);

static sigjmp_buf resume;
static volatile int caught;
static volatile void *fault_addr;

static void on_sigill(int sig, siginfo_t *si, void *uc)
{
    caught++;
    fault_addr = si->si_addr;
    siglongjmp(resume, 1);
}

/*
 * Called through a volatile pointer so the compiler cannot turn the call into
 * a fallthrough and fold the instruction into this function's own block.
 */
static void (*volatile target)(void) = illegal_at_head;

static int run_once(void)
{
    if (sigsetjmp(resume, 1) == 0) {
        target();
        return 0;                       /* returned: it did not fault */
    }
    return 1;
}

static int noise(int x)
{
    return x * 3 + 1;
}

int main(void)
{
    struct sigaction sa;
    int failures = 0;

    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_sigill;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    if (sigaction(SIGILL, &sa, NULL) != 0) {
        printf("FAIL cannot install SIGILL handler\n");
        return 1;
    }

    if (!run_once()) {
        printf("FAIL first call did not raise SIGILL\n");
        failures++;
    } else if (fault_addr != (void *)illegal_at_head) {
        printf("FAIL fault address %p, expected %p\n",
               (void *)fault_addr, (void *)illegal_at_head);
        failures++;
    }

    /*
     * Again, against the cached translation this time.  The first call built
     * a block for this address; the second must take the same fault from it
     * rather than run whatever the block was truncated to.
     */
    if (!run_once()) {
        printf("FAIL second call did not raise SIGILL\n");
        failures++;
    }

    if (caught != 2) {
        printf("FAIL caught %d signals, expected 2\n", caught);
        failures++;
    }

    /* The process is expected to be intact afterwards, not merely alive. */
    if (noise(13) != 40) {
        printf("FAIL execution damaged after the fault\n");
        failures++;
    }

    if (failures) {
        printf("FAILED: %d\n", failures);
        return 1;
    }
    printf("OK: illegal instruction at a block head faults the guest\n");
    return 0;
}
