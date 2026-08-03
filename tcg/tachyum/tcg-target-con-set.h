/* SPDX-License-Identifier: MIT */
/*
 * Define Tachyum target-specific constraint sets.
 * Copyright (c) 2021 Tachyum
 */

/*
 * C_On_Im(...) defines a constraint set with <n> outputs and <m> inputs.
 * Each operand should be a sequence of constraint letters as defined by
 * tcg-target-con-str.h; the constraint combination is inclusive or.
 */
C_O0_I1(r)
C_O0_I2(r, rs)
C_O0_I2(v, r)
C_O0_I2(r, l)
C_O0_I2(r, r)

C_O1_I1(r, r)
C_O1_I1(r, l)
C_O1_I1(v, r)
C_O1_I1(v, v)
C_O1_I1(v, vr)

C_O1_I2(r, r, r)
C_O1_I2(r, r, rI)
C_O1_I2(r, r, rU)
C_O1_I2(r, r, rX)
C_O1_I2(r, r, rS)
C_O1_I2(r, r, ru)
C_O1_I2(r, 0, r)
C_O1_I2(v, v, v)
C_O1_I3(v, v, v, v)

C_O1_I4(r, r, rS, r, r)

