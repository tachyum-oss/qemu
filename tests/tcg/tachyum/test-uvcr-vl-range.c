/*
 * UVCR.VL legal-range boundary -- issue #468.
 *
 * The set of vector widths a guest may select is a property of the build:
 * writing a UVCR.VL encoding the build does not implement must raise F_ILL_OP
 * (SIGILL here) and leave both UVCR and the current width untouched, exactly
 * like the architecturally reserved encodings.  A hardcoded UVCR_VL_MAX let a
 * VLEN-512 build accept VL=3 and then abort QEMU on the pred_size assert in
 * tachyum_tr_init_disas_context() -- a host crash where the guest should have
 * seen an architectural fault.
 *
 * The test is width-agnostic: the VL in effect at process start is the widest
 * one this binary's world implements (reset seeds it from the build width, and
 * a crt0 that retunes writes its ABI's width, which must be legal for the
 * binary to run at all).  Sweeping VL 0..7 must fault exactly the values
 * outside [1, initial], and each faulting attempt must leave UVCR at its last
 * good value.
 *
 * Nothing outside the asm blocks ever runs at a narrowed width: a probe
 * narrows, reads back, and restores the full width within one asm block, and a
 * faulting `mts` never changes the width in the first place -- so libc code
 * (sigsetjmp, printf) only ever executes at the width it was compiled for.
 */

#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static sigjmp_buf resume;
static volatile int caught;

static void on_sigill(int sig, siginfo_t *si, void *uc)
{
    caught++;
    siglongjmp(resume, 1);
}

static uint64_t read_vl(void)
{
    uint64_t v;

    __asm__ __volatile__("mfs %0, uvcr" : "=r"(v));
    return v & 7;
}

/*
 * Try to select width `vl`; on success read it back and return to `full`
 * before any compiled code runs.  Returns 1 if the write faulted.
 */
static int probe(uint64_t vl, uint64_t full, uint64_t *readback)
{
    uint64_t out;

    if (sigsetjmp(resume, 1) == 0) {
        __asm__ __volatile__(
            "mts uvcr, %[vl]\n\t"
            "mfs %[out], uvcr\n\t"
            "mts uvcr, %[full]\n\t"
            : [out] "=r"(out)
            : [vl] "r"(vl), [full] "r"(full));
        *readback = out & 7;
        return 0;
    }
    return 1;
}

int main(void)
{
    struct sigaction sa;
    uint64_t initial, vl;
    int failures = 0;

    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_sigill;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    if (sigaction(SIGILL, &sa, NULL) != 0) {
        printf("FAIL cannot install SIGILL handler\n");
        return 1;
    }

    initial = read_vl();
    if (initial < 1 || initial > 5) {
        printf("FAIL initial UVCR.VL %d is not an implementable width\n",
               (int)initial);
        return 1;
    }

    for (vl = 0; vl <= 7; vl++) {
        int want_fault = (vl < 1 || vl > initial);
        uint64_t readback = ~0ull;
        int faulted = probe(vl, initial, &readback);

        if (faulted != want_fault) {
            printf("FAIL VL=%d %s, expected it to %s\n", (int)vl,
                   faulted ? "faulted" : "was accepted",
                   want_fault ? "fault" : "be accepted");
            failures++;
            continue;
        }
        if (!faulted && readback != vl) {
            printf("FAIL VL=%d accepted but read back as %d\n",
                   (int)vl, (int)readback);
            failures++;
        }
        /* A refused write must leave UVCR alone. */
        if (faulted && read_vl() != initial) {
            printf("FAIL faulting VL=%d write changed UVCR.VL to %d\n",
                   (int)vl, (int)read_vl());
            failures++;
        }
    }

    if (caught != 8 - (int)initial) {
        printf("FAIL caught %d SIGILLs, expected %d\n",
               caught, 8 - (int)initial);
        failures++;
    }

    printf("%s: initial VL %d, %d failure(s)\n",
           failures ? "FAILED" : "PASSED", (int)initial, failures);
    return failures ? 1 : 0;
}
