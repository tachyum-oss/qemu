/*
 * FP-fault PC test for the delegating scalar FP helpers.
 *
 * The immediate scalar FP forms (fmadd with an FP-constant operand and
 * friends) are implemented by helpers that convert the immediate and
 * delegate to the register-form helper, whose CHECK() expands GETPC().
 * That evaluates GETPC() one call frame deeper than the helper TCG
 * actually called: unless the compiler happens to turn the wrapper into
 * a tail call (the LTO release build) or inline it, the return address
 * points into the wrapper's host code, no TB matches it, the guest PC
 * is never synced, and an enabled FP trap is delivered with a stale PC.
 * Debug builds (--enable-debug) take exactly that path.
 *
 * So: enable the invalid-operation trap (FCSR.VE), feed the fmaddi_f
 * variant a signalling NaN, and require that the SIGFPE's si_addr (which
 * linux-user fills from env->pc) is the faulting instruction itself.
 *
 * Register/operand syntax (from the binutils PROTO_ tables):
 *   fmadd Fd, Fa, Fb, X5     PROTO_FFFX5 (variant fmaddi_f; X5 indexes
 *                            the FP-constant table, its value is irrelevant)
 * f<n> is lane 0 of vector register n, loaded via the byte view (b<n>).
 */

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

extern const char fault_insn[];

static void handler(int sig, siginfo_t *info, void *uc)
{
    if ((uintptr_t)info->si_addr == (uintptr_t)fault_insn) {
        _exit(EXIT_SUCCESS);
    }
    fprintf(stderr, "FAIL: si_addr %p, faulting insn %p\n",
            info->si_addr, (const void *)fault_insn);
    _exit(EXIT_FAILURE);
}

int main(void)
{
    /* Lane 0 carries the operands; the rest stay benign. */
    static const uint32_t snan[32] = { 0x7f800001 };    /* f32 SNaN */
    static const uint32_t one[32]  = { 0x3f800000 };    /* f32 1.0  */
    unsigned long ve = 1;                               /* FCSR.VE   */

    struct sigaction sa = { 0 };
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO;
    if (sigaction(SIGFPE, &sa, NULL)) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    /*
     * The padding loads keep the faulting fmadd away from the head of its
     * translation block: a CSR write ends the TB, and the first insn of the
     * next TB starts with env->pc freshly synced, which would mask a broken
     * mid-TB PC recovery.
     */
    __asm__ __volatile__(
        "vld    b1, p0, [%[a]]\n\t"
        "vld    b2, p0, [%[b]]\n\t"
        "mts    fcsr, %[ve]\n\t"
        "vld    b4, p0, [%[b]]\n\t"
        "vld    b5, p0, [%[b]]\n\t"
        ".global fault_insn\n"
        "fault_insn:\n\t"
        "fmadd  f3, f1, f2, 0\n\t"
        : : [a] "r"(snan), [b] "r"(one), [ve] "r"(ve) : "memory");

    fprintf(stderr, "FAIL: no SIGFPE delivered\n");
    return 2;
}
