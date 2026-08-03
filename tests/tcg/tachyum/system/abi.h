/*
 * Which registers hand-written assembly passes arguments and return values in.
 *
 * The two ABI families disagree, and the toolchain's default is a build-time
 * choice (gcc --with-abi=lp64-rw vs lp64-flat), so anything written by hand has
 * to key off the predefine rather than pick one:
 *
 *   flat  arguments and return values live in r24..r31, and the callee reads
 *         and writes them directly.
 *
 *   rw    the caller still writes r24..r31, but JSR -- with CSR.WE set --
 *         spills the caller's register window to CSR.RSP and forwards
 *         r24..r31 into r8..r15, which is where the callee finds them.  RET
 *         forwards r8..r15 back to r24..r31 and pops the window, so a return
 *         value is written to r8.
 *
 * Getting this wrong is quiet: under -rw the callee reads r24, which JSR has
 * just filled with 0xdeadcafe.  See boot.S for the CSR.WE / CSR.RSP setup an
 * -rw image needs before its first call.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TESTS_TCG_TACHYUM_SYSTEM_ABI_H
#define TESTS_TCG_TACHYUM_SYSTEM_ABI_H

#if defined(__TACHYUM_ABI_LP64_RW__) || defined(__TACHYUM_ABI_ILP32_RW__)

#define ABI_RW		1

#define ABI_ARG0	r8
#define ABI_ARG1	r9
#define ABI_ARG0_W	w8
#define ABI_RET0	r8

#else

#define ABI_ARG0	r24
#define ABI_ARG1	r25
#define ABI_ARG0_W	w24
#define ABI_RET0	r24

#endif

#endif /* TESTS_TCG_TACHYUM_SYSTEM_ABI_H */
