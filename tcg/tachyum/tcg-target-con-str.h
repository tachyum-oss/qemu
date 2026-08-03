/* SPDX-License-Identifier: MIT */
/*
 * Define Tachyum target-specific operand constraints.
 * Copyright (c) 2021 Tachyum
 */

/*
 * Define constraint letters for register sets:
 * REGS(letter, register_mask)
 */
REGS('r', ALL_GENERAL_REGS)
REGS('v', ALL_VECTOR_REGS)
REGS('l', ALL_QLDST_REGS)


/*
 * Define constraint letters for constants:
 * CONST(letter, TCG_CT_CONST_* bit set)
 */
CONST('u', TCG_CT_CONST_U6)
CONST('I', TCG_CT_CONST_I13)
CONST('U', TCG_CT_CONST_U13)
CONST('s', TCG_CT_CONST_S22)
CONST('X', TCG_CT_CONST_X31)
CONST('S', TCG_CT_CONST_S36)
