/*
 * Tiny Code Generator for QEMU
 *
 * Copyright (c) 2020 Tachyum, Inc
 *
 * Based on riscv/tcg-target.c and mips/tcg-target.c
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#define SPECIAL_REGS_H //Do not include SPR header, breaks backend QEMU build with riscv

#include "target/tachyum/tachyum-opc-ctor.h"
#include "target/tachyum/tachyum-memop.h"

#define VEC_REG(val) (val - 32)

// TCG backend also need to know the vector length to use properly vector loads and stores

// Current Vector Length
#define VLEN_BITS  1024

#define P0_REG 0
// Predicates for subsize vector handling
// p1/m1 for 1/2 vlen
// p2/m2 for 1/4 vlen
// p3/m3 for 1/8 vlen
#define P1_REG 1
#define M1_REG (P1_REG + 8)
#define P2_REG 2
#define M2_REG (P2_REG + 8)
#define P3_REG 3
#define M3_REG (P3_REG + 8)

/**
 * Construct opcode with XIMM prefix .
 * If XIMM is OPT, we use XIMM directly.
 */
static U64 TACHYUM_INSN_PREFIX_CTOR(uint32_t opc)
{
    U64 opcode = 0;
    if (tachyum_itable[opc].prefix == PREFIX_XIMM_OPT)
        opcode = ((U64) TACHYUM_OPC_CTOR(PREFIX_XIMM)) << 32;
    else
        opcode = ((U64) TACHYUM_OPC_CTOR(tachyum_itable[opc].prefix)) << 32;
    return opcode;
}

#ifdef CONFIG_DEBUG_TCG
static const char *const tcg_target_reg_names[TCG_TARGET_NB_REGS] = {
    "sp", "tp", "r2", "r3", "r4", "r5", "r6", "r7",
    "r8", "r9", "r10", "r11", "r12", "r13", "r14", "ra",
    "r16", "r17", "r18", "r19", "r20", "r21", "r22", "r23",
    "r24", "r25", "r26", "r27", "r28", "r29", "r30", "r31",

    "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7",
    "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15",
    "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23",
    "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31"};
#endif

static const int tcg_target_reg_alloc_order[] = {

    /* Call saved registers */
    // TCG_REG_R8, reservered for TCG_AREG0 */
    TCG_REG_R9,
    TCG_REG_R10,
    TCG_REG_R11,
    TCG_REG_R12,
    TCG_REG_R13,
    TCG_REG_R14,

    TCG_REG_R16,
    TCG_REG_R17,
    TCG_REG_R18,
    TCG_REG_R19,
    TCG_REG_R20,
    TCG_REG_R21,
    TCG_REG_R22,
    TCG_REG_R23,

    /* Call clobbered registers */
    // TCG_REG_R1 -> TCG_REG_TP
    TCG_REG_R2,
    TCG_REG_R3,
    TCG_REG_R4,
    TCG_REG_R5,
    TCG_REG_R6,
    // TCG_REG_R7 -> TCG_REG_FP

    /* Argument registers */
    TCG_REG_R31,
    TCG_REG_R30,
    TCG_REG_R29,
    TCG_REG_R28,
    TCG_REG_R27,
    TCG_REG_R26,
    TCG_REG_R25,
    TCG_REG_R24,

    //TODO
    TCG_REG_V0,
    TCG_REG_V1,
    TCG_REG_V2,
    TCG_REG_V3,
    TCG_REG_V4,
    TCG_REG_V5,
    TCG_REG_V6,
    TCG_REG_V7,
    TCG_REG_V8,
    TCG_REG_V9,
    TCG_REG_V10,
    TCG_REG_V11,
    TCG_REG_V12,
    TCG_REG_V13,
    TCG_REG_V14,
    TCG_REG_V15,
    TCG_REG_V16,
    TCG_REG_V17,
    TCG_REG_V18,
    TCG_REG_V19,
    TCG_REG_V20,
    TCG_REG_V21,
    TCG_REG_V22,
    TCG_REG_V23,
    /* v24 - v31 are callee-saved, and skipped.  */
};

static const int tcg_target_call_iarg_regs[] = {
    TCG_REG_R24,
    TCG_REG_R25,
    TCG_REG_R26,
    TCG_REG_R27,
    TCG_REG_R28,
    TCG_REG_R29,
    TCG_REG_R30,
    TCG_REG_R31,
};

static TCGReg tcg_target_call_oarg_reg(TCGCallReturnKind kind, int slot)
{
    tcg_debug_assert(kind == TCG_CALL_RET_NORMAL);
    tcg_debug_assert(slot >= 0 && slot <= 1);
    return TCG_REG_R24 + slot;
}


#define TCG_CT_CONST_S36 0x0100
#define TCG_CT_CONST_U13 0x0200
#define TCG_CT_CONST_S22 0x0400
#define TCG_CT_CONST_U6  0x0800
#define TCG_CT_CONST_I13 0x1000
#define TCG_CT_CONST_X31 0x2000

#define ALL_GENERAL_REGS  0x00000000ffffffffull
#define ALL_VECTOR_REGS   0xffffffff00000000ull

/*
 * For softmmu, we need to avoid conflicts with the first 4
 * argument registers to call the helper.  Some of these are
 * also used for the tlb lookup. And also 3 tmp registers have
 * to be left untouched to be used in helper.
 */
#ifdef CONFIG_SOFTMMU
#define ALL_QLDST_REGS (ALL_GENERAL_REGS & ~(MAKE_64BIT_MASK(TCG_REG_R24, 4) | MAKE_64BIT_MASK(TCG_REG_TMP0, 3)))
#else
#define ALL_QLDST_REGS   ALL_GENERAL_REGS
#endif

static inline tcg_target_long sextreg(tcg_target_long val, int pos, int len)
{
    return sextract64(val, pos, len);
}

/* test if a constant matches the constraint */
static bool tcg_target_const_match(int64_t val, int ct,
                                   TCGType type, TCGCond cond, int vece)
{
    if (ct & TCG_CT_CONST)
        return 1;

    /*
     * "test" conditions (TSTEQ/TSTNE) compare (arg1 & mask) against 0.  A
     * single-bit mask can be encoded compactly regardless of bit position:
     *   brcond  -> BBC_RI / BBS_RI  (6-bit bit index, both senses)
     *   setcond -> SBC_I_L          (TSTEQ only; there is no SBS immediate)
     * Accept such masks as constants so the high-bit single-bit forms are
     * used instead of materialising the mask into a register.
     */
    if (is_tst_cond(cond) && val != 0 && ((uint64_t)val & ((uint64_t)val - 1)) == 0) {
        if (ct & TCG_CT_CONST_S22)
            return 1;
        if ((ct & TCG_CT_CONST_S36) && cond == TCG_COND_TSTEQ)
            return 1;
    }

    /*
     * There is no LE/GT (or LEU/GTU) compare-immediate opcode, so the setcond
     * and brcond emitters rewrite "x <= C" as "x < C+1" and "x > C" as
     * "x >= C+1".  Range-check the value they will really encode: for a C
     * sitting on the top of the immediate field, C+1 no longer fits, and
     * tcg_out_opc_imms()/tcg_out_opc_cbranch_imm() only catch that with a
     * tcg_debug_assert -- a production build would OR the encoder's failure
     * value into the instruction word.  Rejecting the constant here falls back
     * to materialising it in a register, which is always encodable.
     *
     * The signed 32-bit compares additionally truncate the (possibly
     * XIMM-extended) immediate to its low 32 bits, so for them the top of the
     * range is INT32_MAX: "x <= INT32_MAX" would otherwise be encoded as
     * SLT4I with 0x80000000, which the hardware compares as INT32_MIN.  The
     * unsigned W forms are safe -- truncation preserves the 32-bit pattern.
     */
    switch (cond) {
    case TCG_COND_LE:
    case TCG_COND_GT:
        if (val == (type == TCG_TYPE_I32 ? INT32_MAX : INT64_MAX))
            return 0;
        val += 1;
        break;
    case TCG_COND_LEU:
    case TCG_COND_GTU:
        if (val == INT64_MAX)
            return 0;
        val += 1;
        break;
    default:
        break;
    }

    if (ct & TCG_CT_CONST_S36)
        return check_fit(T_OP_ALU_SIMM, val) != -1;

    if (ct & TCG_CT_CONST_U13)
        return check_fit(T_OP_ALU_UIMM, val) == 0;

    if (ct & TCG_CT_CONST_U6)
        return val >= 0 && val < 64;

    if (ct & TCG_CT_CONST_S22)
        return check_fit(T_OP_CBR_SIMM, val) != -1;

    if (ct & TCG_CT_CONST_I13)
        return check_fit(T_OP_ALU_SIMM, val) == 0;

    if (ct & TCG_CT_CONST_X31)
        return check_fit(T_OP_SIMM8, val) != -1;

    return 0;
}

/*
 * Tachyum immediate and instruction encoders
 */

/* Type-R */

static int32_t encode_r(TACHYUM_OP_type opc, TCGReg rd, TCGReg rs1)
{
    return TACHYUM_OPC_CTOR(opc) |
           TACHYUM_INSN_ARG_CTOR_RD(rd) |
           TACHYUM_INSN_ARG_CTOR_RA(rs1);
}

static int32_t encode_rr(TACHYUM_OP_type opc, TCGReg rd, TCGReg rs1, TCGReg rs2)
{
    return TACHYUM_OPC_CTOR(opc) |
           TACHYUM_INSN_ARG_CTOR_RD(rd) |
           TACHYUM_INSN_ARG_CTOR_RA(rs1) | TACHYUM_INSN_ARG_CTOR_RB(rs2);
}

static int32_t encode_neg(TACHYUM_OP_type opc, TCGReg rd, TCGReg rs1)
{
    return TACHYUM_OPC_CTOR(opc) |
           TACHYUM_INSN_ARG_CTOR_RD(rd) |
           TACHYUM_INSN_ARG_CTOR_RB(rs1);
}

static int32_t encode_rimmu6(TACHYUM_OP_type opc, TCGReg rd, TCGReg rs1, uint32_t imm)
{
    return TACHYUM_OPC_CTOR(opc) |
           TACHYUM_INSN_ARG_CTOR_RD(rd) |
           TACHYUM_INSN_ARG_CTOR_RA(rs1) |
           TACHYUM_INSN_ARG_CTOR(SHL_8, imm);
}

/*
 * Tachyum instruction emitters
 */

static void tcg_out_opc_r(TCGContext *s, TACHYUM_OP_type opc,
                          TCGReg rd, TCGReg rs1)
{
    tcg_out32(s, encode_r(opc, rd, rs1));
}

static void tcg_out_opc_rr(TCGContext *s, TACHYUM_OP_type opc,
                           TCGReg rd, TCGReg rs1, TCGReg rs2)
{
    tcg_out32(s, encode_rr(opc, rd, rs1, rs2));
}

static void tcg_out_opc_rrr(TCGContext *s, TACHYUM_OP_type opc,
                           TCGReg rd, TCGReg rs1, TCGReg rs2, TCGReg rs3)
{
    OPC_64_t opcode;
    opcode.xopc = TACHYUM_INSN_PREFIX_CTOR(opc);
    opcode.ximm_word |= TACHYUM_INSN_ARG_CTOR_RX(rs3);
    opcode.word |= encode_rr(opc, rd, rs1, rs2);
    tcg_out32(s, opcode.ximm_word);
    tcg_out32(s, opcode.word);
}

/* Three vector sources (RA,RB,RX) + an 8-bit XIMM immediate; predicate p0. */
static void tcg_out_opc_rrr_imm8(TCGContext *s, TACHYUM_OP_type opc,
                                 TCGReg rd, TCGReg rs1, TCGReg rs2,
                                 TCGReg rs3, uint32_t imm8)
{
    OPC_64_t opcode;
    opcode.xopc = TACHYUM_INSN_PREFIX_CTOR(opc);
    opcode.ximm_word |= TACHYUM_INSN_ARG_CTOR_RX(rs3);
    opcode.xopc |= TACHYUM_INSN_ARG_CTOR(XUIMM8, imm8);
    opcode.word |= encode_rr(opc, rd, rs1, rs2);
    tcg_out32(s, opcode.ximm_word);
    tcg_out32(s, opcode.word);
}

static void tcg_out_opc_imm(TCGContext *s, TACHYUM_OP_type opc,
                            TCGReg rd, TCGReg rs1, TCGArg imm)
{
    int needs_ximm = check_fit(T_OP_ALU_UIMM, imm);
    tcg_debug_assert(needs_ximm != -1 && "imm too big for this opcode even with XIMM");

    OPC_64_t opcode;
    opcode.xopc = TACHYUM_OPC_CTOR(opc) | TACHYUM_INSN_ARG_CTOR_RD(rd)
                  | TACHYUM_INSN_ARG_CTOR_RA(rs1)
                  | form_OP_ALU_UIMM(imm, needs_ximm);

    if (needs_ximm) {
      opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
      tcg_out32(s, opcode.ximm_word);
    }
    tcg_out32(s, opcode.word);
}

static void tcg_out_opc_imms(TCGContext *s, TACHYUM_OP_type opc,
                             TCGReg rd, TCGReg rs1, int64_t imm)
{
    int needs_ximm = check_fit(T_OP_ALU_SIMM, imm);
    tcg_debug_assert(needs_ximm != -1 && "imm too big for this opcode even with XIMM");

    OPC_64_t opcode;
    opcode.xopc = TACHYUM_OPC_CTOR(opc) | TACHYUM_INSN_ARG_CTOR_RD(rd)
                  | TACHYUM_INSN_ARG_CTOR_RA(rs1)
                  | form_OP_ALU_SIMM(imm, needs_ximm);

    if (needs_ximm) {
      opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
      tcg_out32(s, opcode.ximm_word);
    }
    tcg_out32(s, opcode.word);
}

static void tcg_out_opc_imms18(TCGContext *s, TACHYUM_OP_type opc,
                               TCGReg rd, int64_t imm, bool use_ximm)
{
    OPC_64_t opcode;
    opcode.xopc = TACHYUM_OPC_CTOR(opc) | TACHYUM_INSN_ARG_CTOR_RD(rd)
                  | form_OP_SIMM18(imm, use_ximm);

    if (use_ximm) {
      opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
      tcg_out32(s, opcode.ximm_word);
    }
    tcg_out32(s, opcode.word);
}

static void tcg_out_opc_immu6(TCGContext *s, TACHYUM_OP_type opc,
                              TCGReg rd, TCGReg rs1, TCGArg imm)
{
    tcg_out32(s, encode_rimmu6(opc, rd, rs1, imm));
}

#if defined(CONFIG_SOFTMMU)
static int32_t encode_rd_ra_u6_rb(TACHYUM_OP_type opc, TCGReg rd, TCGReg ra, int64_t imm, TCGReg rb)
{
    return TACHYUM_OPC_CTOR(opc) |
           TACHYUM_INSN_ARG_CTOR_RD(rd) |
           TACHYUM_INSN_ARG_CTOR_RA(ra) | TACHYUM_INSN_ARG_CTOR_RB(rb) |
           form_OP_SH_8(imm, false);
}

static void tcg_out_opc_rd_ra_u6_rb(TCGContext *s, TACHYUM_OP_type opc,
                                 TCGReg rd, TCGReg ra, TCGArg imm, TCGReg rb)
{
    tcg_out32(s, encode_rd_ra_u6_rb(opc, rd, ra, imm, rb));
}
#endif

static void generate_load_by_byte(TCGContext *s, TACHYUM_OP_type opc,
                                  TCGReg dst, TCGReg a_base, intptr_t a_ofs,
                                  int size)
{
    OPC_64_t opcode;
    bool need_to_use_tmp_reg = dst == a_base;
    TCGReg rd_tmp = need_to_use_tmp_reg ? TCG_REG_TMP0 : dst;

    int needs_ximm_to_fit = check_fit(T_OP_MEMOFS1, a_ofs + size - 1);

    opcode.xopc = TACHYUM_OPC_CTOR(INSN_LD1) | TACHYUM_INSN_ARG_CTOR_RD(rd_tmp)
                 | TACHYUM_INSN_ARG_CTOR_RA(a_base);
    opcode.xopc |= form_OP_MEMOFS1(a_ofs + size - 1, needs_ximm_to_fit);
    if (needs_ximm_to_fit) {
        opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(INSN_LD1);
        tcg_out32(s, opcode.ximm_word);
    }
    tcg_out32(s, opcode.word);
    for (int i = size - 2; i >= 0; i--) {
        // shift to left and load other bytes
        tcg_out_opc_immu6(s, INSN_SHLI, rd_tmp, rd_tmp, 8);
        needs_ximm_to_fit = check_fit(T_OP_MEMOFS1, a_ofs + i);
        opcode.xopc = TACHYUM_OPC_CTOR(INSN_LD1) | TACHYUM_INSN_ARG_CTOR_RD(TCG_REG_TMP1)
                 | TACHYUM_INSN_ARG_CTOR_RA(a_base) | form_OP_MEMOFS1(a_ofs + i, needs_ximm_to_fit);
        if (needs_ximm_to_fit) {
            opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(INSN_LD1);
            tcg_out32(s, opcode.ximm_word);
        }
        tcg_out32(s, opcode.word);
        // or
        tcg_out_opc_rr(s, INSN_OR_L, rd_tmp, rd_tmp, TCG_REG_TMP1);
    }

    if (need_to_use_tmp_reg)
        tcg_out_opc_r(s, INSN_MOV, dst, rd_tmp);
}

/**
 * Generate load instruction
 * @param opc    instruction to generate
 * @param dst    destination register
 * @param a_base register with the source address
 * @param a_ofs  immediate offset in the addressing mode
 * @param ot operand type - should be set according to the instruction
 * @param memop   memory operand information
 */
static void tcg_out_opc_ld(TCGContext *s, TACHYUM_OP_type opc,
                           TCGReg dst, TCGReg a_base, intptr_t a_ofs,
                           Operand_Imm_Type ot, MemOp memop)
{
    OPC_64_t opcode;
    if ((memop & MO_ALIGN) == 0 && memop_size(memop) > 1) {
#if defined(__TACHYUM_FEATURE_IRF_UNALIGNED_MEMOPS)
        // these instructions require aligned access
        // if the information about memory operand does not guarantee the alignment
        // we have to use LDLx and LDHx

        TACHYUM_OP_type opc_low, opc_high;
        switch(opc) {
            case INSN_LD8:  opc_low = INSN_LDL8; opc_high = INSN_LDH8;  break;
            case INSN_LD4:  opc_low = INSN_LDL4; opc_high = INSN_LDH4;  break;
            case INSN_LD2:
                // Unaligned low 2B instructions are rejected, so load it by bytes
                generate_load_by_byte(s, opc, dst, a_base, a_ofs, 2);
                return;
                break;
            default:
                assert(0 && "unsupported load type which neeeds to be handled for unaligned case");
        }

        TCGReg tmp_reg = TCG_REG_TMP0;
        if (a_base == tmp_reg) {
            // we cannot rewrite a_base register, because it is used also in the following load high
            tmp_reg = TCG_REG_TMP1;
        }

        // Low part
        opcode.xopc = TACHYUM_OPC_CTOR(opc_low) | TACHYUM_INSN_ARG_CTOR_RD(tmp_reg)
                     | TACHYUM_INSN_ARG_CTOR_RA(a_base);
        if (a_ofs) {
            // ximm part for low
            opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc_low) | form_OP_ATOFS(a_ofs, true);
            tcg_out32(s, opcode.ximm_word);
        }
        tcg_out32(s, opcode.word);

        // High part - a_ofs has to be adjusted by +8
        a_ofs += 8;
        opcode.xopc = TACHYUM_OPC_CTOR(opc_high) | TACHYUM_INSN_ARG_CTOR_RD(tmp_reg + 1)
                     | TACHYUM_INSN_ARG_CTOR_RA(a_base);
        if (a_ofs) {
            // ximm part for high
            opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc_high) | form_OP_ATOFS(a_ofs, true);
            tcg_out32(s, opcode.ximm_word);
        }
        tcg_out32(s, opcode.word);
        // get the final result with OR instruction
        tcg_out_opc_rr(s, INSN_OR_L, dst, tmp_reg, tmp_reg + 1);
#else
        // we do not have unaligned ops, so we have to load by 1 byte
        switch(opc) {
            case INSN_LD8: generate_load_by_byte(s, opc, dst, a_base, a_ofs, 8);  break;
            case INSN_LD4: generate_load_by_byte(s, opc, dst, a_base, a_ofs, 4);  break;
            case INSN_LD2: generate_load_by_byte(s, opc, dst, a_base, a_ofs, 2);  break;
            default: assert(0 && "Not handled\n"); break;
        }

#endif // __TACHYUM_FEATURE_IRF_UNALIGNED_MEMOPS

    } else {
        int needs_ximm_to_fit = check_fit(ot, a_ofs);
        assert(needs_ximm_to_fit != -1 && "too large of an offset to encode in a store");

        opcode.xopc = TACHYUM_OPC_CTOR(opc) | TACHYUM_INSN_ARG_CTOR_RD(dst)
                      | TACHYUM_INSN_ARG_CTOR_RA(a_base);

        switch(ot) {
            case T_OP_MEMOFS1: opcode.xopc |= form_OP_MEMOFS1(a_ofs, needs_ximm_to_fit); break;
            case T_OP_MEMOFS2: opcode.xopc |= form_OP_MEMOFS2(a_ofs, needs_ximm_to_fit); break;
            case T_OP_MEMOFS4: opcode.xopc |= form_OP_MEMOFS4(a_ofs, needs_ximm_to_fit); break;
            case T_OP_MEMOFS8: opcode.xopc |= form_OP_MEMOFS8(a_ofs, needs_ximm_to_fit); break;
            default:
                assert(0 && "unknown operand type for offset in EA");
                break;
        }

        if (needs_ximm_to_fit) {
            opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
            tcg_out32(s, opcode.ximm_word);
        }
        tcg_out32(s, opcode.word);
    }
}

/**
 * Generate store instruction
 * @param opc     instruction to generate
 * @param val     register to store
 * @param a_base  register with the source address
 * @param a_ofs   imemdiate offset in the addressing mode
 * @param ot operand type - should be set according to the instruction
 * @param memop    memory operand information
 */
static void tcg_out_opc_store(TCGContext *s, TACHYUM_OP_type opc,
                              TCGReg val, TCGReg a_base, intptr_t a_ofs,
                              Operand_Imm_Type ot, MemOp memop)
{
    OPC_64_t opcode;
    if ((memop & MO_ALIGN) == 0 && memop_size(memop) > 1) {
#if defined(__TACHYUM_FEATURE_IRF_UNALIGNED_MEMOPS)
        // these instructions require aligned access
        // if the information about memory operand does not guarantee the alignment
        // we have to use STLx and STHx
        TACHYUM_OP_type opc_low, opc_high;
        switch(opc) {
          case INSN_ST8: opc_low = INSN_STL8; opc_high = INSN_STH8; break;
          case INSN_ST4: opc_low = INSN_STL4; opc_high = INSN_STH4; break;
          case INSN_ST2: opc_low = INSN_STL2; opc_high = INSN_STH2; break;
          default:
            assert(0 && "unsupported store typed which neeeds to be handled for unaligned case");
        }

        // Low part
        opcode.xopc = TACHYUM_OPC_CTOR(opc_low) | TACHYUM_INSN_ARG_CTOR_RD(val)
                     | TACHYUM_INSN_ARG_CTOR_RA(a_base);
        if (a_ofs) {
            // ximm part for low
            opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc_low) | form_OP_ATOFS(a_ofs, true);
            tcg_out32(s, opcode.ximm_word);
        }
        tcg_out32(s, opcode.word);

        // High part - a_ofs has to be adjusted by +8
        a_ofs += 8;
        opcode.xopc = TACHYUM_OPC_CTOR(opc_high) | TACHYUM_INSN_ARG_CTOR_RD(val)
                     | TACHYUM_INSN_ARG_CTOR_RA(a_base);
        if (a_ofs) {
            // ximm part for high
            opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc_high) | form_OP_ATOFS(a_ofs, true);
            tcg_out32(s, opcode.ximm_word);
        }
        tcg_out32(s, opcode.word);
#else
        // we do not have unaligned ops, so we have to store by 1 byte
        int size = 0;
        switch(opc) {
            case INSN_ST8: size = 8;  break;
            case INSN_ST4: size = 4;  break;
            case INSN_ST2: size = 2;  break;
            default: assert(0 && "Not handled\n"); break;
        }

        TCGReg rd_tmp = a_base != TCG_REG_TMP0 ? TCG_REG_TMP0 : TCG_REG_TMP1;
        tcg_out_opc_r(s, INSN_MOV, rd_tmp, val);

        int needs_ximm_to_fit = check_fit(T_OP_MEMOFS1, a_ofs);
        opcode.xopc = TACHYUM_OPC_CTOR(INSN_ST1) | TACHYUM_INSN_ARG_CTOR_RD(rd_tmp)
                      | TACHYUM_INSN_ARG_CTOR_RA(a_base);
        opcode.xopc |= form_OP_MEMOFS1(a_ofs, needs_ximm_to_fit);

        if (needs_ximm_to_fit) {
            opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(INSN_ST1);
            tcg_out32(s, opcode.ximm_word);
        }
        tcg_out32(s, opcode.word);

        for (int i = 1; i < size; i++) {
            // store other bytes
            tcg_out_opc_immu6(s, INSN_SHRI, rd_tmp, rd_tmp, 64 - 8);
            opcode.xopc = TACHYUM_OPC_CTOR(INSN_ST1) | TACHYUM_INSN_ARG_CTOR_RD(rd_tmp)
                      | TACHYUM_INSN_ARG_CTOR_RA(a_base);
            opcode.xopc |= form_OP_MEMOFS1(a_ofs + i, needs_ximm_to_fit);

            if (needs_ximm_to_fit) {
                opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(INSN_ST1);
                tcg_out32(s, opcode.ximm_word);
            }
            tcg_out32(s, opcode.word);
        }

#endif  // __TACHYUM_FEATURE_IRF_UNALIGNED_MEMOPS

    } else {
        int needs_ximm_to_fit = check_fit(ot, a_ofs);
        assert(needs_ximm_to_fit != -1 && "too large of an offset to encode in a store");

        opcode.xopc = TACHYUM_OPC_CTOR(opc) | TACHYUM_INSN_ARG_CTOR_RD(val)
                      | TACHYUM_INSN_ARG_CTOR_RA(a_base);

        switch(ot) {
            case T_OP_MEMOFS1: opcode.xopc |= form_OP_MEMOFS1(a_ofs, needs_ximm_to_fit); break;
            case T_OP_MEMOFS2: opcode.xopc |= form_OP_MEMOFS2(a_ofs, needs_ximm_to_fit); break;
            case T_OP_MEMOFS4: opcode.xopc |= form_OP_MEMOFS4(a_ofs, needs_ximm_to_fit); break;
            case T_OP_MEMOFS8: opcode.xopc |= form_OP_MEMOFS8(a_ofs, needs_ximm_to_fit); break;
            default:
                assert(0 && "unknown operand type for offset in EA");
                break;
        }

        if (needs_ximm_to_fit) {
            opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
            tcg_out32(s, opcode.ximm_word);
        }
        tcg_out32(s, opcode.word);
    }
}

/**
 * Generate vector store instruction
 * @param type   is a vector length to store
 * @param val    is a source vector register
 * @param a_base is a base register of an effective store address
 * @param a_ofs  is an offset portion for the store address
 */
static void tcg_out_opc_vst(TCGContext *s, TCGType type,
                            TCGReg val, TCGReg a_base, intptr_t a_ofs)
{
    TCGReg pred = 0;
#if VLEN_BITS != 1024
    #error "The vst generator works only with 1024b vector length"
#endif
    switch(type) {
    case TCG_TYPE_V256: pred = M2_REG; break;
    case TCG_TYPE_V128: pred = M3_REG; break;
    case TCG_TYPE_V64: assert(0 && "This probably should not be VST"); break;
      default:
        assert(0 && "Vector size is unsupported yet");
    }

    int needs_ximm = check_fit(T_OP_VOFS, a_ofs);
    if (needs_ximm == -1) {
        // ofset is either too big or not well aligned - lets use temp register for address
        tcg_out_opc_imms(s, INSN_ADD_I_L, TCG_REG_TMP2, a_base, a_ofs);
        a_base = TCG_REG_TMP2;
        a_ofs = 0;
        needs_ximm = 0;
    }

    // TODO: We use VST1, because we do not have information about alignment of the effective load address.
    // Usage of VST8 looks OK from a few experiments, but it should be verified by e.g. VMOVUPS and other
    // similar unaligned SIMD instructions.
    OPC_64_t opcode;
    opcode.xopc = TACHYUM_OPC_CTOR(INSN_VST1)
                  | TACHYUM_INSN_ARG_CTOR_RD(val) | TACHYUM_INSN_ARG_CTOR_RP(pred)
                  | TACHYUM_INSN_ARG_CTOR_RA(a_base) | form_OP_VOFS(a_ofs, needs_ximm);

    if (needs_ximm) {
        opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(INSN_VST1);
        tcg_out32(s, opcode.ximm_word);
    }
    tcg_out32(s, opcode.word);
}

/**
 * Generate vector load instruction
 * @param type   is a vector length to load
 * @param dst    is destination register
 * @param a_base is a base register of an effective load address
 * @param a_ofs  is an offset portion for the load address
 */
static void tcg_out_opc_vld(TCGContext *s, TCGType type,
                           TCGReg dst, TCGReg a_base, intptr_t a_ofs)
{
    TCGReg pred = 0;
#if VLEN_BITS != 1024
    #error "The vld generator works only with 1024b vector length"
#endif
    switch(type) {
    case TCG_TYPE_V256: pred = P2_REG; break;
    case TCG_TYPE_V128: pred = P3_REG; break;
    case TCG_TYPE_V64: assert(0 && "This probably should not be VLD"); break;
      default:
        assert(0 && "Vector size is unsupported yet");
    }

    int fit = check_fit(T_OP_VOFS, a_ofs);
    if (fit == -1) {
        // ofset is either too big or not well aligned - lets use temp register for address
        tcg_out_opc_imms(s, INSN_ADD_I_L, TCG_REG_TMP2, a_base, a_ofs);
        a_base = TCG_REG_TMP2;
        a_ofs = 0;
        fit = 0;
    }

    // TODO: We use VLD1, because we do not have information about alignment of the effective load address.
    // Usage of VLD8 looks OK from a few experiments, but it should be verified by e.g. VMOVUPS and other
    // similar unaligned SIMD instructions.
    OPC_64_t opcode;
    opcode.xopc =   TACHYUM_OPC_CTOR(INSN_VLD1)
                  | TACHYUM_INSN_ARG_CTOR_RD(dst) | TACHYUM_INSN_ARG_CTOR_RP(pred)
                  | TACHYUM_INSN_ARG_CTOR_RA(a_base) | form_OP_VOFS(a_ofs, fit);

    if (fit) {
        opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(INSN_VLD1);
        tcg_out32(s, opcode.ximm_word);
    }
    tcg_out32(s, opcode.word);
}

static void tcg_out_opc_jsr(TCGContext *s, intptr_t page_rel, intptr_t page_abs)
{
    tcg_out32(s, TACHYUM_OPC_CTOR(INSN_JSR) |
                 form_OP_JSR_REL(page_rel, false) | form_OP_JSR_ABS(page_abs, false));
}

static void tcg_out_opc_jump(TCGContext *s, intptr_t page_rel, intptr_t page_abs)
{
    tcg_out32(s, TACHYUM_OPC_CTOR(INSN_JMP) |
                 form_OP_JMP_REL(page_rel, false) | form_OP_JMP_ABS(page_abs, false));
}

static void tcg_out_opc_jumpr(TCGContext *s, TACHYUM_OP_type opc, TCGReg rd)
{
    tcg_out32(s, TACHYUM_OPC_CTOR(opc) | TACHYUM_INSN_ARG_CTOR_RA(rd));
}

static void tcg_out_opc_extr(TCGContext *s, TACHYUM_OP_type opc, TCGReg rd, TCGReg ra,
    U64 (*formOpPos)(U64, bool), uint32_t pos, uint32_t len)
{
    tcg_out32(s, TACHYUM_OPC_CTOR(opc) |
                 TACHYUM_INSN_ARG_CTOR_RD(rd) |
                 TACHYUM_INSN_ARG_CTOR_RA(ra) |
                 formOpPos(pos, false)     |
                 form_OP_HI_UIMM6(len, false));
}

static void tcg_out_opc_dep(TCGContext *s, TACHYUM_OP_type opc, TCGReg rd, TCGReg ra, uint32_t pos, uint32_t len)
{
    tcg_out32(s, TACHYUM_OPC_CTOR(opc) |
                 TACHYUM_INSN_ARG_CTOR_RD(rd) |
                 TACHYUM_INSN_ARG_CTOR_RA(ra) |
                 form_OP_SHL_8(pos, false)    |
                 form_OP_HI_UIMM6(len, false));
}

static void tcg_out_opc_vec_shifts(TCGContext *s, TACHYUM_OP_type opc, TCGReg rd, TCGReg ra, uint32_t imm)
{
    tcg_out32(s, TACHYUM_OPC_CTOR(opc) |
                 TACHYUM_INSN_ARG_CTOR_RD(VEC_REG(rd)) |
                 TACHYUM_INSN_ARG_CTOR_RA(VEC_REG(ra)) |
                 form_OP_HI_UIMM6(imm, false));
}

static void tcg_out_opc_vshf(TCGContext *s, TACHYUM_OP_type opc, TCGReg rd, TCGReg pred, TCGReg ra, TCGReg rb)
{
    tcg_out32(s, TACHYUM_OPC_CTOR(opc) |
                 TACHYUM_INSN_ARG_CTOR_RD(VEC_REG(rd)) |
                 TACHYUM_INSN_ARG_CTOR_RP(pred) |
                 TACHYUM_INSN_ARG_CTOR_RA(VEC_REG(ra)) |
                 TACHYUM_INSN_ARG_CTOR_RB(VEC_REG(rb)));
}

/**
 * Used by generic code
 */
static void tcg_out_nop_fill(tcg_insn_unit *p, int count)
{
    int i;
    for (i = 0; i < count; ++i) {
        p[i] = TACHYUM_OPC_CTOR(INSN_NOP);
    }
}

/**
 * Used by generic code to align a label. We emit NOPs before
 * the label is set, so we ensure that the label address will be aligned.
 */
static inline void tcg_out_align_label(TCGContext *s)
{
    while ((unsigned long)s->code_ptr % (1 << JMP_TARGET_ALIGN_BITS) != 0) {
        tcg_out32(s, TACHYUM_OPC_CTOR(INSN_NOP));
    }
}

/**
 * Insert NOP(s) to have an aligned return address of the next generated instructions
 * Used e.g. after JSR to have aligned return address.
 */
static void tcg_out_nop_align(TCGContext *s)
{
    ptrdiff_t ra = ((intptr_t)s->code_ptr + OPC_MASK(JSR_TARGET_ALIGN_BITS)) & ~OPC_MASK(JSR_TARGET_ALIGN_BITS);
    int count = (ra - (intptr_t)s->code_ptr) / 4;
    for (int i = 0; i < count; ++i) {
        tcg_out32(s, TACHYUM_OPC_CTOR(INSN_NOP));
    }
}


/**
 * Checker for our alignment requirement
 */
static bool is_alignment_correct(const tcg_insn_unit *target, unsigned align_bits)
{
    return ((unsigned long)target % (1 << align_bits)) == 0;
}

static inline ptrdiff_t tcg_tachyum_pseudo_rel(tcg_insn_unit *code_ptr, const tcg_insn_unit *target)
{
    const tcg_insn_unit *src_rx = tcg_splitwx_to_rx(code_ptr);
    intptr_t page_ofs = ((((intptr_t)src_rx >> TGT_ABS_BITS) - ((intptr_t)target >> TGT_ABS_BITS)) << TGT_ABS_BITS);
    return page_ofs | ((intptr_t)target & OPC_MASK(TGT_ABS_BITS));
}

/*
 * Relocations
 */

static bool reloc_cbranch(tcg_insn_unit *code_ptr, const tcg_insn_unit *target)
{
    assert(is_alignment_correct(target, CBR_TARGET_ALIGN_BITS) && "Error: bad alignment");
    // We use +1, because ximm is used and we need to calculate with the part after ximm
    ptrdiff_t ofs = tcg_tachyum_pseudo_rel(code_ptr + 1, target);

    intptr_t page_ofs = ofs & OPC_MASK(TGT_ABS_BITS); /* 4K page (not related to TARGET_PAGE_SIZE */
    ofs &= ~OPC_MASK(TGT_ABS_BITS);

    /* we've forced to have XIMM-extended CBR in the first place so we patch both words */
    OPC_64_t opcode;
    opcode.xopc =   form_OP_CBR_ABS(page_ofs, false)
                  | form_OP_CBR_REL(ofs, true);

    code_ptr[0] |= opcode.ximm_word;
    code_ptr[1] |= opcode.word;

    return true;
}

static bool reloc_jump(tcg_insn_unit *code_ptr, const tcg_insn_unit *target)
{
    assert(is_alignment_correct(target, JMP_TARGET_ALIGN_BITS) && "Error: bad alignment");
    ptrdiff_t ofs = tcg_tachyum_pseudo_rel(code_ptr, target);

    intptr_t page_ofs = ofs & OPC_MASK(TGT_ABS_BITS); /* 4K page (not related to TARGET_PAGE_SIZE */
    ofs &= ~OPC_MASK(TGT_ABS_BITS);

    code_ptr[0] |=   form_OP_JMP_ABS(page_ofs, false)
                   | form_OP_JMP_REL(ofs, false);
    return true;
}

static bool patch_reloc(tcg_insn_unit *code_ptr, int type,
                        intptr_t value, intptr_t addend)
{
    tcg_debug_assert(addend == 0);
    switch (type) {
    case R_TACHYUM_CBRANCH:
        return reloc_cbranch(code_ptr, (const tcg_insn_unit *)value);
        break;
    case R_TACHYUM_JUMP:
        return reloc_jump(code_ptr, (const tcg_insn_unit *)value);
        break;
    default:
        g_assert_not_reached();
    }
}

/*
 * TCG intrinsics
 */

static bool tcg_out_mov(TCGContext *s, TCGType type, TCGReg ret, TCGReg arg)
{
    if (ret == arg) {
        return true;
    }
    switch (type) {
    case TCG_TYPE_I32:
    case TCG_TYPE_I64:
        tcg_debug_assert(ret < TCG_REG_V0 && arg < TCG_REG_V0);
        tcg_out_opc_r(s, INSN_MOV, ret, arg);
        break;
    case TCG_TYPE_V64:
    case TCG_TYPE_V128:
    case TCG_TYPE_V256:
        tcg_debug_assert(ret >= TCG_REG_V0 && arg >= TCG_REG_V0);
        tcg_out_opc_r(s, INSN_VMOV_L, VEC_REG(ret), VEC_REG(arg));
        break;
    default:
        g_assert_not_reached();
    }
    return true;
}

static void tcg_out_movi(TCGContext *s, TCGType type, TCGReg rd,
                         tcg_target_long val)
{
    switch (type)
    {
    case TCG_TYPE_I32:
    case TCG_TYPE_I64:
        break;
    case TCG_TYPE_V64:
    case TCG_TYPE_V128:
    case TCG_TYPE_V256:
        // TODO verify MO_8 is a right choice
        tcg_out_dupi_vec(s, type, MO_8, rd, val);
        return;
    default:
        g_assert_not_reached();
    }

    if (type == TCG_TYPE_I32) {
        val = (int32_t)val;
    }

    /* First let's try to do it in one instruction and 1 slot */
    if (check_fit(T_OP_SIMM18, val) == 0) {
        tcg_out_opc_imms18(s, INSN_LI, rd, val, false);
        return;
    }

    tcg_target_long pc = (tcg_target_long)tcg_splitwx_to_rx(s->code_ptr);
#ifndef PSEUDO_RELATIVE_PC_RELATIVE
    (void)pc;
#endif
    tcg_target_long val_pc_diff = tcg_pcrel_diff(s, (void *)val);

    if (val_pc_diff == sextract64(val_pc_diff, 0, ALU_LARGER_IMM_BITS)) {
        tcg_out32(s, TACHYUM_CTOR_INSN_LA(rd, pc, val_pc_diff));
        return;
    }

    /* now XIMM + LI */
    if (check_fit(T_OP_SIMM18, val) == 1) {
        tcg_out_opc_imms18(s, INSN_LI, rd, val, true);
        return;
    }

    /* we give up: up to 4 ops: 32b MSB with LUI32, and ORI with low 32 */
    tcg_target_long tmp = (int32_t)(val >> 32);
    tcg_out_opc_imms18(s, INSN_LU32I, rd, tmp, true);

    tmp = (uint32_t)val;
    tcg_out_opc_imms(s, INSN_ORI, rd, rd, tmp);
}

static void tcg_out_dupi_vec(TCGContext *s, TCGType type, unsigned vece,
                             TCGReg rd, tcg_target_long val)
{

    tcg_debug_assert(rd >= TCG_REG_V0);
    // TODO: use 'vece' arg

    tcg_target_long tmp = sextract64(val, 0, 12);
    if (val == dup_const(MO_8, val)) {
        tcg_out32(s, TACHYUM_OPC_CTOR(INSN_VFILLI1) |
                        TACHYUM_INSN_ARG_CTOR_RD(VEC_REG(rd)) |
                        TACHYUM_INSN_ARG_CTOR(VFILL, (int8_t)val));
    } else if (val == dup_const(MO_16, val)) {
        if ((int16_t)val == tmp) {
            tcg_out32(s, TACHYUM_OPC_CTOR(INSN_VFILLI2) |
                            TACHYUM_INSN_ARG_CTOR_RD(VEC_REG(rd)) |
                            TACHYUM_INSN_ARG_CTOR(VFILL, tmp));
        } else {
            tcg_out_movi(s, TCG_TYPE_I32, TCG_REG_TMP0, (uint16_t)val);
            tcg_out_opc_r(s, INSN_VFILLR2, VEC_REG(rd), TCG_REG_TMP0);
        }
    } else if (val == dup_const(MO_32, val)) {
        if ((int32_t)val == tmp) {
            tcg_out32(s, TACHYUM_OPC_CTOR(INSN_VFILLI4) |
                            TACHYUM_INSN_ARG_CTOR_RD(VEC_REG(rd)) |
                            TACHYUM_INSN_ARG_CTOR(VFILL, tmp));
        } else {
            tcg_out_movi(s, TCG_TYPE_I32, TCG_REG_TMP0, (uint32_t)val);
            tcg_out_opc_r(s, INSN_VFILLR4, VEC_REG(rd), TCG_REG_TMP0);
        }
    } else if (val == dup_const(MO_64, val)) {
        if (val == tmp) {
            tcg_out32(s, TACHYUM_OPC_CTOR(INSN_VFILLI8) |
                            TACHYUM_INSN_ARG_CTOR_RD(VEC_REG(rd)) |
                            TACHYUM_INSN_ARG_CTOR(VFILL, tmp));
        } else {
            tcg_out_movi(s, TCG_TYPE_I64, TCG_REG_TMP0, val);
            tcg_out_opc_r(s, INSN_VFILLR8, VEC_REG(rd), TCG_REG_TMP0);
        }
    } else {
        g_assert_not_reached();
    }
}

static bool tcg_out_dup_vec(TCGContext *s, TCGType type, unsigned vece,
                            TCGReg rd, TCGReg ra)
{
    tcg_debug_assert(rd >= TCG_REG_V0);
    bool is_int_reg = (ra < TCG_REG_V0);

    switch (vece)
    {
    case MO_64:
        if (is_int_reg)
            tcg_out_opc_r(s, INSN_VFILLR8, VEC_REG(rd), ra);
        else {
            tcg_out32(s, TACHYUM_OPC_CTOR(INSN_VFILLI8) | TACHYUM_INSN_ARG_CTOR_RD(TCG_REG_VTMP0) | TACHYUM_INSN_ARG_CTOR(VFILL, 0));
            tcg_out_opc_vshf(s, INSN_VSHF_L, rd, P0_REG, ra, TCG_REG_VTMP0);
        }
        return true;
    case MO_32:
        if (is_int_reg)
            tcg_out_opc_r(s, INSN_VFILLR4, VEC_REG(rd), ra);
        else {
            tcg_out32(s, TACHYUM_OPC_CTOR(INSN_VFILLI8) | TACHYUM_INSN_ARG_CTOR_RD(TCG_REG_VTMP0) | TACHYUM_INSN_ARG_CTOR(VFILL, 0));
            tcg_out_opc_vshf(s, INSN_VSHF_W, rd, P0_REG, ra, TCG_REG_VTMP0);
        }
        return true;
    case MO_16:
        if (is_int_reg)
            tcg_out_opc_r(s, INSN_VFILLR2, VEC_REG(rd), ra);
        else {
            tcg_out32(s, TACHYUM_OPC_CTOR(INSN_VFILLI8) | TACHYUM_INSN_ARG_CTOR_RD(TCG_REG_VTMP0) | TACHYUM_INSN_ARG_CTOR(VFILL, 0));
            tcg_out_opc_vshf(s, INSN_VSHF_H, rd, P0_REG, ra, TCG_REG_VTMP0);
        }
        return true;
    case MO_8:
        if (is_int_reg)
            tcg_out_opc_r(s, INSN_VFILLR1, VEC_REG(rd), ra);
        else {
            tcg_out32(s, TACHYUM_OPC_CTOR(INSN_VFILLI8) | TACHYUM_INSN_ARG_CTOR_RD(TCG_REG_VTMP0) | TACHYUM_INSN_ARG_CTOR(VFILL, 0));
            tcg_out_opc_vshf(s, INSN_VSHF_B, rd, P0_REG, ra, TCG_REG_VTMP0);
        }
        return true;
    default:
        g_assert_not_reached();
    }
}

static bool tcg_out_xchg(TCGContext *s, TCGType type, TCGReg r1, TCGReg r2)
{
    return false;
}

static void tcg_out_addi_ptr(TCGContext *s, TCGReg rd, TCGReg rs,
                             tcg_target_long imm)
{
    /* This function is only used for passing structs by reference. */
    g_assert_not_reached();
}

static void tcg_out_ext8u(TCGContext *s, TCGReg ret, TCGReg arg)
{
    tcg_out_opc_r(s, INSN_ZXB, ret, arg);
}

static void tcg_out_ext16u(TCGContext *s, TCGReg ret, TCGReg arg)
{
    tcg_out_opc_r(s, INSN_ZXH, ret, arg);
}

static void tcg_out_ext32u(TCGContext *s, TCGReg ret, TCGReg arg)
{
    tcg_out_opc_r(s, INSN_ZXW, ret, arg);
}

static void tcg_out_ext8s(TCGContext *s, TCGType type, TCGReg ret, TCGReg arg)
{
    tcg_out_opc_r(s, INSN_SXB, ret, arg);
}

static void tcg_out_ext16s(TCGContext *s, TCGType type, TCGReg ret, TCGReg arg)
{
    tcg_out_opc_r(s, INSN_SXH, ret, arg);
}

static void tcg_out_exts_i32_i64(TCGContext *s, TCGReg ret, TCGReg arg)
{
    /*
     * Unlike riscv, this backend keeps no "i32 values are always
     * sign-extended in the register" invariant: i32 loads zero-extend
     * (INSN_LD4/TACHYUM_MEMOP_U32) while i32 constants sign-extend
     * (tcg_out_movi). So we must always sign-extend, even when ret == arg,
     * or an in-place ext of a zero-extended negative i32 yields a wrong
     * (positive) value.
     */
    tcg_out_ext32s(s, ret, arg);
}

static void tcg_out_extu_i32_i64(TCGContext *s, TCGReg ret, TCGReg arg)
{
    tcg_out_ext32u(s, ret, arg);
}

static void tcg_out_extrl_i64_i32(TCGContext *s, TCGReg ret, TCGReg arg)
{
    tcg_out_ext32s(s, ret, arg);
}

static void tcg_out_ext32s(TCGContext *s, TCGReg ret, TCGReg arg)
{
    tcg_out_opc_r(s, INSN_SXW, ret, arg);
}


static void tcg_out_store(TCGContext *s, TACHYUM_OP_type opc, TCGReg dest_reg,
                         TCGReg addr_reg, intptr_t offset)
{
    switch (opc) {
        case INSN_ST1:  tcg_out_opc_store(s, opc, dest_reg, addr_reg, offset, T_OP_MEMOFS1, TACHYUM_MEMOP_U8);  break;
        case INSN_ST2:  tcg_out_opc_store(s, opc, dest_reg, addr_reg, offset, T_OP_MEMOFS2, TACHYUM_MEMOP_U16); break;
        case INSN_ST4:  tcg_out_opc_store(s, opc, dest_reg, addr_reg, offset, T_OP_MEMOFS4, TACHYUM_MEMOP_U32); break;
        case INSN_ST8:  tcg_out_opc_store(s, opc, dest_reg, addr_reg, offset, T_OP_MEMOFS8, TACHYUM_MEMOP_U64); break;
        default:
            g_assert_not_reached();
    }
}

static void tcg_out_load(TCGContext *s, TACHYUM_OP_type opc, TCGReg data_reg,
                         TCGReg addr_reg, intptr_t offset)
{
    switch (opc) {
        case INSN_LD1:
            tcg_out_opc_ld(s, opc, data_reg, addr_reg, offset, T_OP_MEMOFS1, TACHYUM_MEMOP_U8);
            break;
        case INSN_LD2:
            tcg_out_opc_ld(s, opc, data_reg, addr_reg, offset, T_OP_MEMOFS2, TACHYUM_MEMOP_U16);
            break;
        case INSN_LD4:
            tcg_out_opc_ld(s, opc, data_reg, addr_reg, offset, T_OP_MEMOFS4, TACHYUM_MEMOP_U32);
            break;
        case INSN_LD8:
            tcg_out_opc_ld(s, opc, data_reg, addr_reg, offset, T_OP_MEMOFS8, TACHYUM_MEMOP_U64);
            break;
        default:
            g_assert_not_reached();
    }
}

static void tcg_out_ld(TCGContext *s, TCGType type, TCGReg arg,
                       TCGReg arg1, intptr_t arg2)
{
    // TODO vector loads need proper operand types and memops
    switch (type)
    {
    case TCG_TYPE_I32:
    case TCG_TYPE_I64:
        tcg_out_load(s, (type == TCG_TYPE_I32) ? INSN_LD4 : INSN_LD8, arg, arg1, arg2);
        break;
    case TCG_TYPE_V64:
        tcg_out_opc_ld(s, INSN_FLD8, VEC_REG(arg), arg1, arg2, T_OP_MEMOFS8, TACHYUM_MEMOP_U64);
        break;
    case TCG_TYPE_V128:
    case TCG_TYPE_V256:
        tcg_out_opc_vld(s, type, VEC_REG(arg), arg1, arg2);
        break;
    default:
        g_assert_not_reached();
    }}

static void tcg_out_st(TCGContext *s, TCGType type, TCGReg arg,
                       TCGReg arg1, intptr_t arg2)
{
    // TODO vector stores need proper operand types and memops
    switch (type)
    {
    case TCG_TYPE_I32:
    case TCG_TYPE_I64:
        tcg_out_store(s, (type == TCG_TYPE_I32) ? INSN_ST4 : INSN_ST8, arg, arg1, arg2);
        break;
    case TCG_TYPE_V64:
        tcg_out_opc_store(s, INSN_FST8, VEC_REG(arg), arg1, arg2, T_OP_MEMOFS8, TACHYUM_MEMOP_U64);
        break;
    case TCG_TYPE_V128:
    case TCG_TYPE_V256:
        tcg_out_opc_vst(s, type, VEC_REG(arg), arg1, arg2);
        break;
    default:
        g_assert_not_reached();
    }
}

static bool tcg_out_sti(TCGContext *s, TCGType type, TCGArg val,
                        TCGReg base_reg, intptr_t ofs)
{
    /*
     * The store-immediate value is a non-XIMM-extendable 5-bit signed field
     * (T_OP_SIMM5d has an empty XIMM range), so only check_fit() == 0 is
     * encodable.
     */
    if (check_fit(T_OP_SIMM5d, val) != 0)
      return false;

    TACHYUM_OP_type opc;
    int fit;

    switch(type) {
    case TCG_TYPE_I64:
      opc = INSN_STIL;
      fit = check_fit(T_OP_MEMOFS8, ofs);
      break;
    case TCG_TYPE_I32:
      opc = INSN_STIW;
      fit = check_fit(T_OP_MEMOFS4, ofs);
      break;

    default:
      return false;
    }
    if (fit == -1)
      return false;

    OPC_64_t opcode;

    opcode.xopc = TACHYUM_OPC_CTOR(opc) | form_OP_SIMM5d(val, false)
                  | TACHYUM_INSN_ARG_CTOR_RA(base_reg)
                  | (type == TCG_TYPE_I64 ? form_OP_MEMOFS8(ofs, fit)
                                          : form_OP_MEMOFS4(ofs, fit));

    if (fit) {
      opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
      tcg_out32(s, opcode.ximm_word);
    }
    tcg_out32(s, opcode.word);
    return true;
}

static bool tcg_out_dupm_vec(TCGContext *s, TCGType type, unsigned vece,
                             TCGReg rd, TCGReg base, intptr_t offset)
{
    tcg_debug_assert(rd >= TCG_REG_V0);
    switch (vece)
    {
    case MO_64:
        tcg_out_load(s, INSN_LD8, TCG_REG_TMP0, base, offset);
        tcg_out_opc_r(s, INSN_VFILLR8, VEC_REG(rd), TCG_REG_TMP0);
        break;
    case MO_32:
        tcg_out_load(s, INSN_LD4, TCG_REG_TMP0, base, offset);
        tcg_out_opc_r(s, INSN_VFILLR4, VEC_REG(rd), TCG_REG_TMP0);
        break;
    case MO_16:
        tcg_out_load(s, INSN_LD2, TCG_REG_TMP0, base, offset);
        tcg_out_opc_r(s, INSN_VFILLR2, VEC_REG(rd), TCG_REG_TMP0);
        break;
    case MO_8:
        tcg_out_load(s, INSN_LD1, TCG_REG_TMP0, base, offset);
        tcg_out_opc_r(s, INSN_VFILLR1, VEC_REG(rd), TCG_REG_TMP0);
        break;
    default:
        g_assert_not_reached();
    }
    return true;
}

static void tcg_out_opc_cbranch(TCGContext *s, TACHYUM_OP_type opc
                               , TCGReg rs1, TCGReg rs2, intptr_t ofs)
{
    intptr_t page_ofs = ofs & OPC_MASK(TGT_ABS_BITS); /* 4K page (not related to TARGET_PAGE_SIZE */
    ofs &= ~OPC_MASK(TGT_ABS_BITS);

    int needs_ximm_tgt = check_fit(T_OP_CBR_REL, ofs);
    tcg_debug_assert(needs_ximm_tgt != -1 && "relative offset doesn't fit into CBR encoding");

    OPC_64_t opcode;
    opcode.xopc = TACHYUM_OPC_CTOR(opc)
                  | TACHYUM_INSN_ARG_CTOR_RA(rs1) | TACHYUM_INSN_ARG_CTOR_RB(rs2)
                  | form_OP_CBR_ABS(page_ofs, false)
                  | form_OP_CBR_REL(ofs, true);

    opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
    tcg_out32(s, opcode.ximm_word);
    tcg_out32(s, opcode.word);
}

static void tcg_out_opc_cbranch_imm(TCGContext *s, TACHYUM_OP_type opc
                                   , TCGReg rs1, TCGArg imm, intptr_t ofs
                                   , bool simm)
{
    intptr_t page_ofs = ofs & 0xFFF; /* 4K page */
    ofs &= ~(intptr_t)0xFFF;

    OPC_64_t opcode;
    opcode.xopc = form_OP_CBR_REL(ofs, true);
    tcg_debug_assert(opcode.xopc != ~0ULL && "relative offset doesn't fit into CBR encoding");

    if (simm)
        opcode.xopc |= form_OP_CBR_SIMM(imm, true);
    else
        opcode.xopc |= form_OP_CBR_UIMM(imm, true);

    tcg_debug_assert(opcode.xopc != ~0ULL && "imm is too big for CBR");

    opcode.xopc |= TACHYUM_OPC_CTOR(opc)
                   | TACHYUM_INSN_ARG_CTOR_RA(rs1)
                   | form_OP_CBR_ABS(page_ofs, false);

    // we always use XIMM - it prevents issues after relocation is applied
    opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
    tcg_out32(s, opcode.ximm_word);
    tcg_out32(s, opcode.word);
}

/*
 * Emit a single-bit conditional branch (BBC/BBS): branch to @l if bit @bit of
 * @rs1 is clear/set.  The bit index goes in the CBR UIMM6 operand, so any bit
 * 0..63 is reachable without an extra mask immediate.  Mirrors the relocation
 * and XIMM handling of tcg_out_opc_cbranch_imm.
 */
static void tcg_out_opc_cbranch_bit_int(TCGContext *s, TACHYUM_OP_type opc,
                                        TCGReg rs1, unsigned bit, intptr_t ofs)
{
    intptr_t page_ofs = ofs & 0xFFF; /* 4K page */
    ofs &= ~(intptr_t)0xFFF;

    OPC_64_t opcode;
    opcode.xopc = form_OP_CBR_REL(ofs, true);
    tcg_debug_assert(opcode.xopc != ~0ULL && "relative offset doesn't fit into CBR encoding");

    opcode.xopc |= form_OP_CBR_UIMM6(bit, true);
    tcg_debug_assert(opcode.xopc != ~0ULL && "bit index too big for CBR");

    opcode.xopc |= TACHYUM_OPC_CTOR(opc)
                   | TACHYUM_INSN_ARG_CTOR_RA(rs1)
                   | form_OP_CBR_ABS(page_ofs, false);

    // we always use XIMM - it prevents issues after relocation is applied
    opcode.xopc |= TACHYUM_INSN_PREFIX_CTOR(opc);
    tcg_out32(s, opcode.ximm_word);
    tcg_out32(s, opcode.word);
}

static void tcg_out_opc_cbranch_bit(TCGContext *s, TACHYUM_OP_type opc,
                                    TCGReg rs1, unsigned bit, TCGLabel *l)
{
    if (l->has_value) {
        // We use +1, because ximm is used and we need to calculate with the part after ximm
        intptr_t offset = tcg_tachyum_pseudo_rel(s->code_ptr + 1, l->u.value_ptr);
        tcg_out_opc_cbranch_bit_int(s, opc, rs1, bit, offset);
    } else {
        tcg_out_reloc(s, s->code_ptr, R_TACHYUM_CBRANCH, l, 0);
        tcg_out_opc_cbranch_bit_int(s, opc, rs1, bit, 0);
    }
    // We need to align here, because sometimes there is jump to this section
    tcg_out_nop_align(s);
}

static const struct
{
    TACHYUM_OP_type op_32;
    TACHYUM_OP_type op_64;
    bool swap;
} tcg_brcond_to_tachyum[] = {
    [TCG_COND_EQ]  = {INSN_BEQ_WW, INSN_BEQ_RR, false},
    [TCG_COND_NE]  = {INSN_BNE_WW, INSN_BNE_RR, false},
    [TCG_COND_LT]  = {INSN_BLT_WW, INSN_BLT_RR, false},
    [TCG_COND_GE]  = {INSN_BGE_WW, INSN_BGE_RR, false},
    [TCG_COND_LE]  = {INSN_BGE_WW, INSN_BGE_RR, true},
    [TCG_COND_GT]  = {INSN_BLT_WW, INSN_BLT_RR, true},
    [TCG_COND_LTU] = {INSN_BLO_WW, INSN_BLO_RR, false},
    [TCG_COND_GEU] = {INSN_BHS_WW, INSN_BHS_RR, false},
    [TCG_COND_LEU] = {INSN_BHS_WW, INSN_BHS_RR, true},
    [TCG_COND_GTU] = {INSN_BLO_WW, INSN_BLO_RR, true},
    /* "test" conditions: branch if (arg1 & arg2) is zero / non-zero */
    [TCG_COND_TSTEQ] = {INSN_BAZ_WW, INSN_BAZ_RR, false},
    [TCG_COND_TSTNE] = {INSN_BAN_WW, INSN_BAN_RR, false}};

static const struct
{
    TACHYUM_OP_type op_32;
    TACHYUM_OP_type op_64;
    bool adj_imm; // if true, we need to increment the imm because we don't have HW code
    bool simm;
} tcg_brcond_to_tachyum_imm[] = {
    [TCG_COND_EQ]  = {INSN_BEQ_WI, INSN_BEQ_RI, false, true  },
    [TCG_COND_NE]  = {INSN_BNE_WI, INSN_BNE_RI, false, true  },
    [TCG_COND_LT]  = {INSN_BLT_WI, INSN_BLT_RI, false, true  },
    [TCG_COND_GE]  = {INSN_BGE_WI, INSN_BGE_RI, false, true  },
    [TCG_COND_LE]  = {INSN_BLT_WI, INSN_BLT_RI,  true, true  },
    [TCG_COND_GT]  = {INSN_BGE_WI, INSN_BGE_RI,  true, true  },
    [TCG_COND_LTU] = {INSN_BLO_WI, INSN_BLO_RI, false, false },
    [TCG_COND_GEU] = {INSN_BHS_WI, INSN_BHS_RI, false, false },
    [TCG_COND_LEU] = {INSN_BLO_WI, INSN_BLO_RI,  true, false },
    [TCG_COND_GTU] = {INSN_BHS_WI, INSN_BHS_RI,  true, false },
    /* "test" conditions: mask is a signed CBR immediate, no adjustment */
    [TCG_COND_TSTEQ] = {INSN_BAZ_WI, INSN_BAZ_RI, false, true  },
    [TCG_COND_TSTNE] = {INSN_BAN_WI, INSN_BAN_RI, false, true  }};

static void tcg_out_brcond(TCGContext *s, TCGCond cond, bool cmp_32,
                           TCGReg arg1, TCGReg arg2,
                           TCGLabel *l)
{
    tcg_debug_assert(cond < 16 && "supposed to be endcoded in 4 bits");
    TACHYUM_OP_type op = cmp_32 ? tcg_brcond_to_tachyum[cond].op_32 : tcg_brcond_to_tachyum[cond].op_64;
    tcg_debug_assert(op != 0 && "unmapped TCG conditional code");

    if (tcg_brcond_to_tachyum[cond].swap) {
        TCGReg t = arg1;
        arg1 = arg2;
        arg2 = t;
    }

    if (l->has_value) {
        // We use +1, because ximm is used and we need to calculate with the part after ximm
        intptr_t value = tcg_tachyum_pseudo_rel(s->code_ptr + 1, l->u.value_ptr);
        tcg_out_opc_cbranch(s, op, arg1, arg2, value);
    } else {
        tcg_out_reloc(s, s->code_ptr, R_TACHYUM_CBRANCH, l, 0);
        tcg_out_opc_cbranch(s, op, arg1, arg2, 0);
    }
    // We need to align here, because sometimes there is jump to this section
    tcg_out_nop_align(s);
}


static void tcg_out_brcond_imm_int(TCGContext *s, TACHYUM_OP_type op
                                  , TCGReg arg1, TCGArg imm
                                  , TCGLabel *l, bool simm)
{
    if (l->has_value) {
        // We use +1, because ximm is used and we need to calculate with the part after ximm
        intptr_t offset = tcg_tachyum_pseudo_rel(s->code_ptr + 1, l->u.value_ptr);
        tcg_out_opc_cbranch_imm(s, op, arg1, imm, offset, simm);
    } else {
        tcg_out_reloc(s, s->code_ptr, R_TACHYUM_CBRANCH, l, 0);
        tcg_out_opc_cbranch_imm(s, op, arg1, imm, 0, simm);
    }
    // We need to align here, because sometimes there is jump to this section
    tcg_out_nop_align(s);
}

static void tcg_out_brcond_imm(TCGContext *s, TCGCond cond, bool cmp_32,
                               TCGReg arg1, TCGArg imm,
                               TCGLabel *l)
{
    tcg_debug_assert(cond < 16 && "supposed to be endcoded in 4 bits");

    /* A single-bit "test" mask becomes a direct bit test (BBC/BBS). */
    if (is_tst_cond(cond) && imm != 0 && ((uint64_t)imm & ((uint64_t)imm - 1)) == 0) {
        tcg_out_opc_cbranch_bit(s, cond == TCG_COND_TSTEQ ? INSN_BBC_RI : INSN_BBS_RI,
                                arg1, ctz64(imm), l);
        return;
    }

    TACHYUM_OP_type op = cmp_32 ? tcg_brcond_to_tachyum_imm[cond].op_32 : tcg_brcond_to_tachyum_imm[cond].op_64;
    tcg_debug_assert(op != 0 && "unmapped TCG conditional code");

    if (tcg_brcond_to_tachyum_imm[cond].adj_imm)
      imm += 1;

    bool simm = tcg_brcond_to_tachyum_imm[cond].simm;

    tcg_out_brcond_imm_int(s, op, arg1, imm, l, simm);
}

static void tcg_out_setcond(TCGContext *s, TCGCond cond, TCGReg dst,
                            TCGReg arg1, TCGArg arg2, bool arg2_is_const, bool cmp_32, bool neg)
{
    // TODO for (neg == 1) -> sign bit check can be a shift

    // Fixup for negative immediates
    if (is_unsigned_cond(cond) && arg2_is_const && (tcg_target_long)arg2 < 0) {
        tcg_out_movi(s, cmp_32 ? TCG_TYPE_I32 : TCG_TYPE_I64, TCG_REG_TMP2, arg2);
        arg2 = TCG_REG_TMP2;
        arg2_is_const = false;
    }

    switch (cond) {
    case TCG_COND_EQ:
        if (arg2_is_const)
            tcg_out_opc_imms(s, cmp_32 ? INSN_SEQ4I : INSN_SEQI, dst, arg1, arg2);
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SEQ4 : INSN_SEQ, dst, arg1, arg2);
        break;
    case TCG_COND_NE:
        if (arg2_is_const)
            tcg_out_opc_imms(s, cmp_32 ? INSN_SNE4I : INSN_SNEI, dst, arg1, arg2);
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SNE4 : INSN_SNE, dst, arg1, arg2);
        break;
    case TCG_COND_LT:
        if (arg2_is_const)
            tcg_out_opc_imms(s, cmp_32 ? INSN_SLT4I : INSN_SLTI, dst, arg1, arg2);
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SLT4 : INSN_SLT, dst, arg1, arg2);
        break;
    case TCG_COND_GE:
        if (arg2_is_const)
            tcg_out_opc_imms(s, cmp_32 ? INSN_SGE4I : INSN_SGEI, dst, arg1, arg2);
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SGE4 : INSN_SGE, dst, arg1, arg2);
        break;
    case TCG_COND_LE:
        if (arg2_is_const) {
            /* we don't have condition for LE, but x <= C is the same as x < (C+1) */
            tcg_out_opc_imms(s, cmp_32 ? INSN_SLT4I : INSN_SLTI, dst, arg1, arg2 + 1);
        }
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SGE4 : INSN_SGE, dst, arg2, arg1);
        break;
    case TCG_COND_GT:
        if (arg2_is_const) {
            /* we don't have condition for GT, but x > C is the same as x >= (C+1) */
            tcg_out_opc_imms(s, cmp_32 ? INSN_SGE4I : INSN_SGEI, dst, arg1, arg2 + 1);
        }
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SLT4 : INSN_SLT, dst, arg2, arg1);
        break;
    case TCG_COND_LTU:
        if (arg2_is_const)
            tcg_out_opc_imm(s, cmp_32 ? INSN_SLO4I : INSN_SLOI, dst, arg1, arg2);
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SLO4 : INSN_SLO, dst, arg1, arg2);
        break;
    case TCG_COND_GEU:
        if (arg2_is_const)
            tcg_out_opc_imm(s, cmp_32 ? INSN_SHS4I : INSN_SHSI, dst, arg1, arg2);
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SHS4 : INSN_SHS, dst, arg1, arg2);
        break;
    case TCG_COND_LEU:
        if (arg2_is_const) {
            /* we don't have condition for LEU, but x <= C is the same as x < (C+1) */
            tcg_out_opc_imm(s, cmp_32 ? INSN_SLO4I : INSN_SLOI, dst, arg1, arg2 + 1);
        }
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SHS4 : INSN_SHS, dst, arg2, arg1);
        break;
    case TCG_COND_GTU:
        if (arg2_is_const) {
            /* we don't have condition for GTU, but x > C is the same as x >= (C+1) */
            tcg_out_opc_imm(s, cmp_32 ? INSN_SHS4I : INSN_SHSI, dst, arg1, arg2 + 1);
        }
        else
            tcg_out_opc_rr(s, cmp_32 ? INSN_SLO4 : INSN_SLO, dst, arg2, arg1);
        break;
    case TCG_COND_TSTEQ:
    case TCG_COND_TSTNE:
        /* dst = ((arg1 & arg2) cmp 0) ; SAZ/SAN, or SBC_I_L for a single bit */
        if (arg2_is_const) {
            if (cond == TCG_COND_TSTEQ &&
                arg2 != 0 && ((uint64_t)arg2 & ((uint64_t)arg2 - 1)) == 0) {
                /* (arg1 & (1<<n)) == 0  <=>  bit n of arg1 is clear */
                tcg_out_opc_immu6(s, INSN_SBC_I_L, dst, arg1, 64 - ctz64(arg2));
            } else if (cond == TCG_COND_TSTEQ) {
                tcg_out_opc_imms(s, cmp_32 ? INSN_SAZ4I : INSN_SAZI, dst, arg1, arg2);
            } else {
                tcg_out_opc_imms(s, cmp_32 ? INSN_SAN4I : INSN_SANI, dst, arg1, arg2);
            }
        } else if (cond == TCG_COND_TSTEQ) {
            tcg_out_opc_rr(s, cmp_32 ? INSN_SAZ4 : INSN_SAZ, dst, arg1, arg2);
        } else {
            tcg_out_opc_rr(s, cmp_32 ? INSN_SAN4 : INSN_SAN, dst, arg1, arg2);
        }
        break;
    default:
        g_assert_not_reached();
        break;
    }
    if (neg) {
        /*
         * MEQZ rd, ra, imm: rd = (ra == 0) ? 0 : imm.  Applied to the 0/1
         * setcond result with imm = -1 this is exactly -(cond).  MNEZ has the
         * opposite sense -- (ra != 0) ? 0 : imm -- and would invert it.
         */
        OPC_64_t meqz_opc;
        meqz_opc.xopc = TACHYUM_OPC_CTOR(INSN_MEQZ) | TACHYUM_INSN_ARG_CTOR_RD(dst)
                       | TACHYUM_INSN_ARG_CTOR_RA(dst) | form_OP_ALU_SIMM(-1, false);
        tcg_out32(s, meqz_opc.word);
    }
}

static void tcg_out_movcond(TCGContext *s, TCGCond cond, TCGReg dst,
                            TCGReg a1, TCGArg a2, TCGReg v1, TCGReg v2,
                            bool arg2_is_const, bool is32)
{
    if (v1 == v2) {
        tcg_out_opc_r(s, INSN_MOV, dst, v1);
        return;
    }

#if !defined(__TACHYUM_FEATURE_CONDMOVE)
    // NOTE: this is fixup for FPGA until Phase4 instructions are supported
    tcg_out_setcond(s, cond, TCG_REG_TMP0, a1, a2, arg2_is_const, is32, false);

    // mov v1 to tmp. If the result of condition is 0, replace it by v2 and finally tmp to dest
    tcg_out_opc_r(s, INSN_MOV, TCG_REG_TMP1, v1);
    tcg_insn_unit *target = s->code_ptr + 3;
    while (!is_alignment_correct(target, CBR_TARGET_ALIGN_BITS))
        target++;
    intptr_t offset_after_following_mov = tcg_tachyum_pseudo_rel(s->code_ptr + 1, target);
    tcg_out_opc_cbranch_imm(s, INSN_BNE_RI, TCG_REG_TMP0, 0, offset_after_following_mov, false);
    tcg_out_opc_r(s, INSN_MOV, TCG_REG_TMP1, v2);
    tcg_out_align_label(s);

    tcg_out_opc_r(s, INSN_MOV, dst, TCG_REG_TMP1);
#else
    OPC_64_t opcode;
    if (arg2_is_const && !a2 && !is_unsigned_cond(cond) && !is_tst_cond(cond)) {
        TACHYUM_OP_type opc;
        bool invert = false;

        switch (cond) {
        case TCG_COND_NE:
            invert = true;
            __attribute__ ((fallthrough));
        case TCG_COND_EQ:
            opc = is32 ? INSN_MEQ_R_WRR : INSN_MEQ_R_RRR;
            break;

        case TCG_COND_GE:
            invert = true;
            __attribute__ ((fallthrough));
        case TCG_COND_LT:
            opc = is32 ? INSN_MLT_R_WRR : INSN_MLT_R_RRR;
            break;

        case TCG_COND_GT:
            invert = true;
            __attribute__ ((fallthrough));
        case TCG_COND_LE:
            opc = is32 ? INSN_MLE_R_WRR : INSN_MLE_R_RRR;
            break;

        default:
            g_assert_not_reached();
            break;
        }

        opcode.xopc = TACHYUM_INSN_PREFIX_CTOR(opc);
        opcode.ximm_word |= TACHYUM_INSN_ARG_CTOR_RX(a1);
        opcode.word |= TACHYUM_OPC_CTOR(opc) | TACHYUM_INSN_ARG_CTOR_RD(dst) |
                     TACHYUM_INSN_ARG_CTOR_RB(invert ? v2 : v1) | TACHYUM_INSN_ARG_CTOR_RA(invert ? v1 : v2);
        tcg_out32(s, opcode.ximm_word);
        tcg_out32(s, opcode.word);
    } else {
        tcg_out_setcond(s, cond, TCG_REG_TMP0, a1, a2, arg2_is_const, is32, false);

        opcode.xopc = TACHYUM_INSN_PREFIX_CTOR(INSN_MEQ_R_RRR);
        opcode.ximm_word |= TACHYUM_INSN_ARG_CTOR_RX(TCG_REG_TMP0);
        opcode.word |= TACHYUM_OPC_CTOR(INSN_MEQ_R_RRR) | TACHYUM_INSN_ARG_CTOR_RD(dst) |
                     TACHYUM_INSN_ARG_CTOR_RB(v2) | TACHYUM_INSN_ARG_CTOR_RA(v1);
        tcg_out32(s, opcode.ximm_word);
        tcg_out32(s, opcode.word);
    }
#endif  /*  defined(__TACHYUM_FEATURE_CONDMOVE)  */
}

static inline void tcg_out_goto(TCGContext *s, const tcg_insn_unit *target)
{
    assert(is_alignment_correct(target, JMP_TARGET_ALIGN_BITS) && "Error: bad alignment");

    ptrdiff_t delta = tcg_tachyum_pseudo_rel(s->code_ptr, target);

    intptr_t page_rel = delta & OPC_MASK(TGT_ABS_BITS); /* 4K page (not related to TARGET_PAGE_SIZE */
    intptr_t page_abs = delta & ~OPC_MASK(TGT_ABS_BITS);

    if (check_fit(T_OP_JMP_ABS, page_abs) != -1 && check_fit(T_OP_JMP_REL, page_rel) != -1) {
        tcg_out_opc_jump(s, page_rel, page_abs);
    } else {
        tcg_out_movi(s, TCG_TYPE_I64, TCG_REG_TMP0, (intptr_t)target);
        tcg_out_opc_jumpr(s, INSN_JMPR, TCG_REG_TMP0);
    }

    // after goto, the next instruction can be a target, so it is better to align it
    tcg_out_nop_align(s);
}

static inline void tcg_out_goto_label(TCGContext *s, TCGLabel *l)
{
    if (!l->has_value) {
        tcg_out_reloc(s, s->code_ptr, R_TACHYUM_JUMP, l, 0);
        tcg_out_opc_jump(s, 0, 0);
        // After JMP, the next instruction will be (usually) the target of another branch
        // so we need it aligned
        // TODO: it would be enough to align with JMP_TARGET_ALIGN_BITS
        tcg_out_nop_align(s);
    } else {
        /* tcg_out_goto() aligns after the jump itself. */
        tcg_out_goto(s, l->u.value_ptr);
    }
}

static void tcg_out_call_int(TCGContext *s, const tcg_insn_unit *target, bool tail)
{
    assert(target && "The call target cannot be NULL");

    if (tail) {
        return tcg_out_goto(s, target);
    }

    ptrdiff_t delta = tcg_tachyum_pseudo_rel(s->code_ptr, target);

    intptr_t page_rel = delta & OPC_MASK(TGT_ABS_BITS); /* 4K page (not related to TARGET_PAGE_SIZE */
    intptr_t page_abs = delta & ~OPC_MASK(TGT_ABS_BITS);

    if (check_fit(T_OP_JSR_ABS, page_abs) != -1 && check_fit(T_OP_JSR_REL, page_rel) != -1) {
        tcg_out_opc_jsr(s, page_rel, page_abs);
    } else {
        tcg_out_movi(s, TCG_TYPE_I64, TCG_REG_TMP0, (intptr_t)target);
        tcg_out_opc_jumpr(s, INSN_JSRR, TCG_REG_TMP0);
    }
    // alignment after jsr
    tcg_out_nop_align(s);
}

static void tcg_out_call(TCGContext *s, const tcg_insn_unit *target,
                         const TCGHelperInfo *info)
{
    tcg_out_call_int(s, target, false);
}

static void tcg_out_mb(TCGContext *s, unsigned a0)
{
    static const uint32_t sync_insn[] = {
        [0 ... TCG_MO_ALL]            = INSN_FENCE,
        [TCG_MO_ST_ST]                = INSN_WB,
        [TCG_MO_LD_LD]                = INSN_RB,
    };
    tcg_out32(s, TACHYUM_OPC_CTOR(sync_insn[a0 & TCG_MO_ALL]));
}

bool tcg_target_has_memory_bswap(MemOp memop)
{
    return false;
}

/* We have three temps, we might as well expose them. */
static const TCGLdstHelperParam ldst_helper_param = {
    .ntmp = 3, .tmp = { TCG_REG_TMP0, TCG_REG_TMP1, TCG_REG_TMP2 }
};

static bool tcg_out_qemu_ld_slow_path(TCGContext *s, TCGLabelQemuLdst *l)
{
    MemOp opc = get_memop(l->oi);

    /* resolve label address */
    if (!reloc_cbranch(l->label_ptr[0], tcg_splitwx_to_rx(s->code_ptr))) {
        return false;
    }

    /* call load helper */
    tcg_out_ld_helper_args(s, l, &ldst_helper_param);
    tcg_out_call_int(s, qemu_ld_helpers[opc & MO_SSIZE], false);
    tcg_out_ld_helper_ret(s, l, true, &ldst_helper_param);

    tcg_out_goto(s, l->raddr);
    return true;
}

static bool tcg_out_qemu_st_slow_path(TCGContext *s, TCGLabelQemuLdst *l)
{
    MemOp opc = get_memop(l->oi);

    /* resolve label address */
    if (!reloc_cbranch(l->label_ptr[0], tcg_splitwx_to_rx(s->code_ptr))) {
        return false;
    }

    /* call store helper */
    tcg_out_st_helper_args(s, l, &ldst_helper_param);
    tcg_out_call_int(s, qemu_st_helpers[opc & MO_SIZE], false);

    tcg_out_goto(s, l->raddr);
    return true;
}

/* We expect to use a 12-bit negative offset from ENV.  */
#define MIN_TLB_MASK_TABLE_OFS  -(1 << 11)

/*
 * For softmmu, perform the TLB load and compare.
 * For user-mode, perform any required alignment tests.
 * In both cases, return a TCGLabelQemuLdst structure if the slow path
 * is required and fill in @h with the host address for the fast path.
 */
static TCGLabelQemuLdst *prepare_host_addr(TCGContext *s, TCGReg *pbase,
                                           TCGReg addr_reg, MemOpIdx oi,
                                           bool is_ld)
{
    TCGType addr_type = s->addr_type;
    TCGLabelQemuLdst *ldst = NULL;
    MemOp opc = get_memop(oi);
    unsigned a_bits = memop_alignment_bits(opc);
    unsigned a_mask = (1u << a_bits) - 1;

#ifdef CONFIG_SOFTMMU
    unsigned s_bits = opc & MO_SIZE;
    unsigned s_mask = (1u << s_bits) - 1;
    int mem_index = get_mmuidx(oi);
    int fast_ofs = tlb_mask_table_ofs(s, mem_index);
    int mask_ofs = fast_ofs + offsetof(CPUTLBDescFast, mask);
    int table_ofs = fast_ofs + offsetof(CPUTLBDescFast, table);
    tcg_target_long compare_mask;

    ldst = new_ldst_label(s);
    ldst->is_ld = is_ld;
    ldst->oi = oi;
    ldst->addr_reg = addr_reg;

    tcg_out_ld(s, TCG_TYPE_PTR, TCG_REG_TMP0, TCG_AREG0, mask_ofs);
    tcg_out_ld(s, TCG_TYPE_PTR, TCG_REG_TMP1, TCG_AREG0, table_ofs);

    // Extract the TLB index from the address into TMP2.
    tcg_out_opc_rd_ra_u6_rb(s, INSN_SHRAND, TCG_REG_TMP2, addr_reg, TARGET_PAGE_BITS - CPU_TLB_ENTRY_BITS, TCG_REG_TMP0);

    // Add the tlb_table pointer, creating the CPUTLBEntry address into TMP2.
    tcg_out_opc_rr(s, INSN_ADD_L, TCG_REG_TMP2, TCG_REG_TMP2, TCG_REG_TMP1);

    // For aligned accesses, we check the first byte and include the alignment
    // bits within the address.  For unaligned access, we check that we don't
    // cross pages using the address of the last byte of the access.
    // Note: TMP2 still holds the CPUTLBEntry address here; we must materialize
    // the masked address (into TMP1) before reloading TMP0/TMP2 below, since
    // there is no free temp left to hold the compare_mask constant afterwards.
    TCGReg t1;
    if (addr_type == TCG_TYPE_I32) {
        // This backend keeps no extension invariant for i32 values, so the
        // upper 32 bits of addr_reg may hold garbage.  Clean them before the
        // masked compare, or every access with dirty upper bits mismatches
        // the (zero-extended) TLB comparator and pays the slow path.
        tcg_out_ext32u(s, TCG_REG_TMP0, addr_reg);
        if (a_bits < s_bits) {
            tcg_out_opc_imm(s, INSN_ADD_I_L, TCG_REG_TMP0, TCG_REG_TMP0,
                            s_mask - a_mask);
        }
        t1 = TCG_REG_TMP0;
    } else if (a_bits >= s_bits) {
        t1 = addr_reg;
    } else {
        tcg_out_opc_imm(s, INSN_ADD_I_L, TCG_REG_TMP0, addr_reg, s_mask - a_mask);
        t1 = TCG_REG_TMP0;
    }

    // Clear the non-page, non-alignment bits from the address, leaving the
    // masked address in TMP1 to compare against the TLB comparator.  The TLB
    // flag bits (TLB_INVALID_MASK, TLB_MMIO, ...) live in the page-offset
    // region excluded by compare_mask, so a full equality compare (below) is
    // required: those bits are 0 in the masked address but set in a flagged
    // comparator, forcing a mismatch and the slow path.
    compare_mask = TARGET_PAGE_MASK | a_mask;
    tcg_out_movi(s, addr_type, TCG_REG_TMP1, compare_mask);
    tcg_out_opc_rr(s, INSN_AND_L, TCG_REG_TMP1, TCG_REG_TMP1, t1);

    // Load the tlb comparator into TMP0, and the fast path addend into TMP2.
    tcg_out_ld(s, addr_type, TCG_REG_TMP0, TCG_REG_TMP2, is_ld ? offsetof(CPUTLBEntry, addr_read) : offsetof(CPUTLBEntry, addr_write));
    tcg_out_ld(s, TCG_TYPE_PTR, TCG_REG_TMP2, TCG_REG_TMP2, offsetof(CPUTLBEntry, addend));

    // Perform the address comparison of masked address with the TLB entry.
    // If not equal, we jump to the slow path.
    ldst->label_ptr[0] = s->code_ptr;

    tcg_out_opc_cbranch(s, INSN_BNE_RR, TCG_REG_TMP0, TCG_REG_TMP1, 0);

    // TLB Hit - translate address using addend
    // We expect the result in TCG_REG_TMP0
    if (addr_type == TCG_TYPE_I32) {
        // No temp survives the compare with the extended address still in
        // it, so re-extend into TMP1 (dead after the branch) for the add.
        tcg_out_ext32u(s, TCG_REG_TMP1, addr_reg);
        tcg_out_opc_rr(s, INSN_ADD_L, TCG_REG_TMP0, TCG_REG_TMP2, TCG_REG_TMP1);
    } else {
        tcg_out_opc_rr(s, INSN_ADD_L, TCG_REG_TMP0, TCG_REG_TMP2, addr_reg);
    }

    *pbase = TCG_REG_TMP0;
#else
    TCGReg base = TCG_REG_TMP0;
    if (a_mask) {
        ldst = new_ldst_label(s);
        ldst->is_ld = is_ld;
        ldst->oi = oi;
        ldst->addr_reg = addr_reg;

        // We are expecting a_bits to max out at 7, so we can always use andi.
        tcg_debug_assert(a_bits < 12);
        tcg_out_opc_imms(s, INSN_ANDI, TCG_REG_TMP1, addr_reg, a_mask);

        ldst->label_ptr[0] = s->code_ptr;
        tcg_out_opc_cbranch_imm(s, INSN_BNE_RI, TCG_REG_TMP1, 0, 0, false);
    }

    if (guest_base != 0) {
        base = TCG_REG_TMP0;
        tcg_out_opc_rr(s, INSN_ADD_L, base, addr_reg, TCG_GUEST_BASE_REG);
    } else if (addr_type != TCG_TYPE_I32) {
        base = addr_reg;
    } else {
        base = TCG_REG_TMP0;
        tcg_out_ext32u(s, base, addr_reg);
    }

    *pbase = base;
#endif /* CONFIG_SOFTMMU */

    return ldst;
}

static void tcg_out_qemu_ld_direct(TCGContext *s, TCGReg data_reg, TCGReg addr_reg, MemOp memop, TCGType type)
{
    /* Byte swapping is left to middle-end expansion. */
    tcg_debug_assert((memop & MO_BSWAP) == 0);

    switch (memop & (MO_SSIZE)) {
    case MO_UB:
        tcg_out_opc_ld(s, INSN_LD1, data_reg, addr_reg, 0, T_OP_MEMOFS1, memop);
        break;
    case MO_SB:
        tcg_out_opc_ld(s, INSN_LD1, data_reg, addr_reg, 0, T_OP_MEMOFS1, memop);
        tcg_out_ext8s(s, TCG_TYPE_I64, data_reg, data_reg);
        break;
    case MO_UW:
        tcg_out_opc_ld(s, INSN_LD2, data_reg, addr_reg, 0, T_OP_MEMOFS2, memop);
        break;
    case MO_SW:
        tcg_out_opc_ld(s, INSN_LD2, data_reg, addr_reg, 0, T_OP_MEMOFS2, memop);
        tcg_out_ext16s(s, TCG_TYPE_I64, data_reg, data_reg);
        break;
    case MO_UL:
        tcg_out_opc_ld(s, INSN_LD4, data_reg, addr_reg, 0, T_OP_MEMOFS4, memop);
        break;
    case MO_SL:
        tcg_out_opc_ld(s, INSN_LD4, data_reg, addr_reg, 0, T_OP_MEMOFS4, memop);
        tcg_out_ext32s(s, data_reg, data_reg);
        break;
    case MO_UQ:
        tcg_out_opc_ld(s, INSN_LD8, data_reg, addr_reg, 0, T_OP_MEMOFS8, memop);
        break;
    default:
        g_assert_not_reached();
    }
}

static void tcg_out_qemu_ld(TCGContext *s, TCGReg data_reg, TCGReg addr_reg,
                            MemOpIdx oi, TCGType data_type)
{
    TCGLabelQemuLdst *ldst;
    TCGReg base;

    ldst = prepare_host_addr(s, &base, addr_reg, oi, true);
    tcg_out_qemu_ld_direct(s, data_reg, base, get_memop(oi), data_type);
    tcg_out_align_label(s);

    if (ldst) {
        ldst->type = data_type;
        ldst->datalo_reg = data_reg;
        ldst->raddr = tcg_splitwx_to_rx(s->code_ptr);
    }
}

static void tcg_out_qemu_st_direct(TCGContext *s, TCGReg data_reg, TCGReg addr_reg, MemOp memop)
{
    /* Byte swapping is left to middle-end expansion. */
    tcg_debug_assert((memop & MO_BSWAP) == 0);

    switch (memop & (MO_SSIZE)) {
    case MO_8:
        tcg_out_opc_store(s, INSN_ST1, data_reg, addr_reg, 0, T_OP_MEMOFS1, memop);
        break;
    case MO_16:
        tcg_out_opc_store(s, INSN_ST2, data_reg, addr_reg, 0, T_OP_MEMOFS2, memop);
        break;
    case MO_32:
        tcg_out_opc_store(s, INSN_ST4, data_reg, addr_reg, 0, T_OP_MEMOFS4, memop);
        break;
    case MO_64:
        tcg_out_opc_store(s, INSN_ST8, data_reg, addr_reg, 0, T_OP_MEMOFS8, memop);
        break;
    default:
        g_assert_not_reached();
    }
}

static void tcg_out_qemu_st(TCGContext *s,  TCGReg data_reg, TCGReg addr_reg,
                            MemOpIdx oi, TCGType data_type)
{
    TCGLabelQemuLdst *ldst;
    TCGReg base;

    ldst = prepare_host_addr(s, &base, addr_reg, oi, false);
    tcg_out_qemu_st_direct(s, data_reg, base, get_memop(oi));
    tcg_out_align_label(s);

    if (ldst) {
        ldst->type = data_type;
        ldst->datalo_reg = data_reg;
        ldst->raddr = tcg_splitwx_to_rx(s->code_ptr);
    }
}

/* dst = (a1 != 0) ? clz(a1) : a2 */
static void tcg_out_cltz(TCGContext *s, TACHYUM_OP_type opc, bool is32,
                         TCGReg dst, TCGArg a1, TCGArg a2, bool arg2_is_const)
{
    /*
     * The "a1 == 0" select below must test only the value's width: this
     * backend keeps no extension invariant for i32 values, so for the W case
     * the 64-bit register can hold garbage above bit 31 (e.g. a zero-extended
     * value XORed with a sign-extended immediate).  Use the W conditional
     * moves, which sign-extend the condition register before the test.
     */
    TACHYUM_OP_type sel_imm_opc = is32 ? INSN_MNE_I_W : INSN_MNE_I_L;
    TACHYUM_OP_type sel_reg_opc = is32 ? INSN_MEQ_R_WRR : INSN_MEQ_R_RRR;

    if (arg2_is_const) {
        if (a2 == 0) { /* true mapping to Prodigy CTZ/CLZ */
            tcg_out_opc_r(s, opc, dst, a1); //CLZ or CTZ insn
            return;
        }
        /* otherwize conditionally select between result of CTZ and constant */
        tcg_out_opc_r(s, opc, TCG_REG_TMP0, a1); //CLZ or CTZ into temp

        int needs_ximm = check_fit(T_OP_SIMM8c, a2);
        tcg_debug_assert(needs_ximm != -1 && "imm too big for this opcode even with XIMM");

        OPC_64_t mne_opc;
        mne_opc.xopc = TACHYUM_OPC_CTOR(sel_imm_opc) | TACHYUM_INSN_ARG_CTOR_RD(dst)
                       | TACHYUM_INSN_ARG_CTOR_RA(a1) | TACHYUM_INSN_ARG_CTOR_RB(TCG_REG_TMP0)
                       | form_OP_SIMM8c(a2, needs_ximm);

        if (needs_ximm) {
            mne_opc.xopc |= TACHYUM_INSN_PREFIX_CTOR(sel_imm_opc);
            tcg_out32(s, mne_opc.ximm_word);
        }
        tcg_out32(s, mne_opc.word);

    } else {
        tcg_out_opc_r(s, opc, TCG_REG_TMP0, a1); //CLZ or CTZ into temp

        /* now 2 slotted MEQ */
        OPC_64_t opcode;
        opcode.xopc = TACHYUM_INSN_PREFIX_CTOR(sel_reg_opc);
        opcode.ximm_word |= TACHYUM_INSN_ARG_CTOR_RX(a1);
        opcode.word |= TACHYUM_OPC_CTOR(sel_reg_opc) | TACHYUM_INSN_ARG_CTOR_RD(dst) |
                     TACHYUM_INSN_ARG_CTOR_RB(a2) | TACHYUM_INSN_ARG_CTOR_RA(TCG_REG_TMP0);
        tcg_out32(s, opcode.ximm_word);
        tcg_out32(s, opcode.word);
    }
}

static const tcg_insn_unit *tb_ret_addr;

static void tcg_out_exit_tb(TCGContext *s, uintptr_t a0)
{
    /* Reuse the zeroing that exists for goto_ptr.  */
    if (a0 == 0) {
        tcg_out_call_int(s, tcg_code_gen_epilogue, true);
    } else {
        tcg_out_movi(s, TCG_TYPE_PTR, TCG_REG_R24, a0);
        tcg_out_call_int(s, tb_ret_addr, true);
    }
}

static void tcg_out_goto_tb(TCGContext *s, int which)
{
    /* indirect jump method */
    tcg_out_movi(s, TCG_TYPE_PTR, TCG_REG_TMP1, get_jmp_target_addr(s, which));
    tcg_out_ld(s, TCG_TYPE_PTR, TCG_REG_TMP0, TCG_REG_TMP1, 0);
    tcg_out_opc_jumpr(s, INSN_JMPR, TCG_REG_TMP0);
    tcg_out_nop_align(s);
    set_jmp_reset_offset(s, which);
}

void tb_target_set_jmp_target(const TranslationBlock *tb, int n,
                              uintptr_t jmp_rx, uintptr_t jmp_rw)
{
    /* Always indirect, nothing to do */
    // TODO: verify if it is called and where/how...
}

static void tcg_out_br(TCGContext *s, TCGLabel *l)
{
    tcg_out_goto_label(s, l);
}

static void tcg_out_goto_ptr(TCGContext *s, TCGReg a0)
{
    tcg_out_opc_jumpr(s, INSN_JMPR, a0);
    tcg_out_nop_align(s);
}

/*
 * Per-opcode output routines.  Each TCGOpcode is described by a TCGOutOp*
 * structure naming the tgen_* emitters and the register/constant combinations
 * the register allocator may hand them; C_NotImplemented marks an opcode this
 * backend does not provide, which the middle end then expands itself.
 */

static void tgen_add(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_ADD_W : INSN_ADD_L,
                   a0, a1, a2);
}

static void tgen_addi(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, type == TCG_TYPE_I32 ? INSN_ADD_I_W : INSN_ADD_I_L,
                     a0, a1, a2);
}

static const TCGOutOpBinary outop_add = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_add,
    .out_rri = tgen_addi,
};

/* No carry-in/carry-out opcodes; the middle end expands add2/sub2 itself. */
static const TCGOutOpBinary outop_addco = {
    .base.static_constraint = C_NotImplemented,
};

static const TCGOutOpAddSubCarry outop_addci = {
    .base.static_constraint = C_NotImplemented,
};

static const TCGOutOpBinary outop_addcio = {
    .base.static_constraint = C_NotImplemented,
};

static void tcg_out_set_carry(TCGContext *s)
{
    g_assert_not_reached();
}

static void tgen_and(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, INSN_AND_L, a0, a1, a2);
}

static void tgen_andi(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, INSN_ANDI, a0, a1, a2);
}

static const TCGOutOpBinary outop_and = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_and,
    .out_rri = tgen_andi,
};

static void tgen_andc(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, INSN_ANN_L, a0, a1, a2);
}

static void tgen_andci(TCGContext *s, TCGType type,
                       TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, INSN_ANDI, a0, a1, ~a2);
}

static const TCGOutOpBinary outop_andc = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_andc,
    .out_rri = tgen_andci,
};

static void tgen_brcond(TCGContext *s, TCGType type, TCGCond cond,
                        TCGReg a0, TCGReg a1, TCGLabel *l)
{
    tcg_out_brcond(s, cond, type == TCG_TYPE_I32, a0, a1, l);
}

static void tgen_brcondi(TCGContext *s, TCGType type, TCGCond cond,
                         TCGReg a0, tcg_target_long a1, TCGLabel *l)
{
    bool is_32 = type == TCG_TYPE_I32;

    if (is_unsigned_cond(cond) && a1 < 0) {
        /*
         * The unsigned branch immediates are zero-extended, so a negative
         * constant has to be materialised into a register instead.
         */
        tcg_out_movi(s, is_32 ? TCG_TYPE_I32 : TCG_TYPE_I64, TCG_REG_TMP2, a1);
        tcg_out_brcond(s, cond, is_32, a0, TCG_REG_TMP2, l);
    } else {
        tcg_out_brcond_imm(s, cond, is_32, a0, a1, l);
    }
}

static const TCGOutOpBrcond outop_brcond = {
    .base.static_constraint = C_O0_I2(r, rs),
    .out_rr = tgen_brcond,
    .out_ri = tgen_brcondi,
};

static void tgen_bswap16(TCGContext *s, TCGType type,
                         TCGReg a0, TCGReg a1, unsigned flags)
{
    tcg_out_opc_r(s, INSN_BSWAP2, a0, a1);
    if (flags & TCG_BSWAP_OS) {
        /* Output must be sign-extended.  */
        tcg_out_ext16s(s, type, a0, a0);
    } else if ((flags & (TCG_BSWAP_IZ | TCG_BSWAP_OZ)) == TCG_BSWAP_OZ) {
        /* Output must be zero-extended above bit 16, if the input is not.  */
        tcg_out_ext16u(s, a0, a0);
    }
}

static const TCGOutOpBswap outop_bswap16 = {
    .base.static_constraint = C_O1_I1(r, r),
    .out_rr = tgen_bswap16,
};

static void tgen_bswap32(TCGContext *s, TCGType type,
                         TCGReg a0, TCGReg a1, unsigned flags)
{
    tcg_out_opc_r(s, INSN_BSWAP4, a0, a1);
    if (type != TCG_TYPE_I32 && (flags & TCG_BSWAP_OS)) {
        /* Output must be sign-extended.  */
        tcg_out_ext32s(s, a0, a0);
    }
}

static const TCGOutOpBswap outop_bswap32 = {
    .base.static_constraint = C_O1_I1(r, r),
    .out_rr = tgen_bswap32,
};

static void tgen_bswap64(TCGContext *s, TCGType type, TCGReg a0, TCGReg a1)
{
    tcg_out_opc_r(s, INSN_BSWAP8, a0, a1);
}

static const TCGOutOpUnary outop_bswap64 = {
    .base.static_constraint = C_O1_I1(r, r),
    .out_rr = tgen_bswap64,
};

/*
 * CLZ/CTZ with a non-trivial "value if zero" operand needs a conditional
 * move, so the whole opcode is only offered when those exist.
 */
#if defined(__TACHYUM_FEATURE_CONDMOVE)
#define CLZCTZ_CONSTRAINT  C_O1_I2(r, r, rX)
#else
#define CLZCTZ_CONSTRAINT  C_NotImplemented
#endif

static void tgen_clz(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_cltz(s, type == TCG_TYPE_I32 ? INSN_CLZ4 : INSN_CLZ8,
                 type == TCG_TYPE_I32, a0, a1, a2, false);
}

static void tgen_clzi(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_cltz(s, type == TCG_TYPE_I32 ? INSN_CLZ4 : INSN_CLZ8,
                 type == TCG_TYPE_I32, a0, a1, a2, true);
}

static const TCGOutOpBinary outop_clz = {
    .base.static_constraint = CLZCTZ_CONSTRAINT,
    .out_rrr = tgen_clz,
    .out_rri = tgen_clzi,
};

static void tgen_ctz(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_cltz(s, type == TCG_TYPE_I32 ? INSN_CTZ4 : INSN_CTZ8,
                 type == TCG_TYPE_I32, a0, a1, a2, false);
}

static void tgen_ctzi(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_cltz(s, type == TCG_TYPE_I32 ? INSN_CTZ4 : INSN_CTZ8,
                 type == TCG_TYPE_I32, a0, a1, a2, true);
}

static const TCGOutOpBinary outop_ctz = {
    .base.static_constraint = CLZCTZ_CONSTRAINT,
    .out_rrr = tgen_ctz,
    .out_rri = tgen_ctzi,
};

static void tgen_ctpop(TCGContext *s, TCGType type, TCGReg a0, TCGReg a1)
{
    tcg_out_opc_r(s, type == TCG_TYPE_I32 ? INSN_CPO_W : INSN_CPO_L, a0, a1);
}

static const TCGOutOpUnary outop_ctpop = {
    .base.static_constraint = C_O1_I1(r, r),
    .out_rr = tgen_ctpop,
};

static void tgen_deposit(TCGContext *s, TCGType type, TCGReg a0, TCGReg a1,
                         TCGReg a2, unsigned ofs, unsigned len)
{
    /* The destination is constrained to be the same register as a1.  */
    tcg_debug_assert(a0 == a1);
    tcg_out_opc_dep(s, INSN_DEP_L, a0, a2, ofs, len);
}

static const TCGOutOpDeposit outop_deposit = {
    .base.static_constraint = C_O1_I2(r, 0, r),
    .out_rrr = tgen_deposit,
};

static void tgen_divs(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_DIVS_W : INSN_DIVS_L,
                   a0, a1, a2);
}

static void tgen_divsi(TCGContext *s, TCGType type,
                       TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, type == TCG_TYPE_I32 ? INSN_DIVS_I_W : INSN_DIVS_I_L,
                     a0, a1, a2);
}

static const TCGOutOpBinary outop_divs = {
    .base.static_constraint = C_O1_I2(r, r, rI),
    .out_rrr = tgen_divs,
    .out_rri = tgen_divsi,
};

static const TCGOutOpDivRem outop_divs2 = {
    .base.static_constraint = C_NotImplemented,
};

static void tgen_divu(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_DIV_W : INSN_DIV_L,
                   a0, a1, a2);
}

static void tgen_divui(TCGContext *s, TCGType type,
                       TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imm(s, type == TCG_TYPE_I32 ? INSN_DIV_I_W : INSN_DIV_I_L,
                    a0, a1, a2);
}

/*
 * DIV_I decodes an unsigned immediate, and tgen_divui() encodes through the
 * unsigned T_OP_ALU_UIMM form, so the constraint must be 'U' (unsigned
 * 13-bit): the signed 'I' would accept a negative divisor the encoder cannot
 * represent.
 */
static const TCGOutOpBinary outop_divu = {
    .base.static_constraint = C_O1_I2(r, r, rU),
    .out_rrr = tgen_divu,
    .out_rri = tgen_divui,
};

static const TCGOutOpDivRem outop_divu2 = {
    .base.static_constraint = C_NotImplemented,
};

static void tgen_eqv(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, INSN_XNR_L, a0, a1, a2);
}

static void tgen_eqvi(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, INSN_XORI, a0, a1, ~a2);
}

static const TCGOutOpBinary outop_eqv = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_eqv,
    .out_rri = tgen_eqvi,
};

static void tgen_extract(TCGContext *s, TCGType type, TCGReg a0, TCGReg a1,
                         unsigned ofs, unsigned len)
{
    tcg_out_opc_extr(s, INSN_EXTR_L, a0, a1, form_OP_SH_8, ofs, len);
}

static const TCGOutOpExtract outop_extract = {
    .base.static_constraint = C_O1_I1(r, r),
    .out_rr = tgen_extract,
};

static const TCGOutOpExtract2 outop_extract2 = {
    .base.static_constraint = C_NotImplemented,
};

static void tgen_extrh_i64_i32(TCGContext *s, TCGType type,
                               TCGReg a0, TCGReg a1)
{
    tcg_out_opc_immu6(s, INSN_SHRI, a0, a1, 32);
}

static const TCGOutOpUnary outop_extrh_i64_i32 = {
    .base.static_constraint = C_O1_I1(r, r),
    .out_rr = tgen_extrh_i64_i32,
};

static void tgen_ld8u(TCGContext *s, TCGType type, TCGReg dest,
                      TCGReg base, ptrdiff_t offset)
{
    tcg_out_load(s, INSN_LD1, dest, base, offset);
}

static const TCGOutOpLoad outop_ld8u = {
    .base.static_constraint = C_O1_I1(r, r),
    .out = tgen_ld8u,
};

static void tgen_ld8s(TCGContext *s, TCGType type, TCGReg dest,
                      TCGReg base, ptrdiff_t offset)
{
    tcg_out_load(s, INSN_LD1, dest, base, offset);
    tcg_out_ext8s(s, TCG_TYPE_I64, dest, dest);
}

static const TCGOutOpLoad outop_ld8s = {
    .base.static_constraint = C_O1_I1(r, r),
    .out = tgen_ld8s,
};

static void tgen_ld16u(TCGContext *s, TCGType type, TCGReg dest,
                       TCGReg base, ptrdiff_t offset)
{
    tcg_out_load(s, INSN_LD2, dest, base, offset);
}

static const TCGOutOpLoad outop_ld16u = {
    .base.static_constraint = C_O1_I1(r, r),
    .out = tgen_ld16u,
};

static void tgen_ld16s(TCGContext *s, TCGType type, TCGReg dest,
                       TCGReg base, ptrdiff_t offset)
{
    tcg_out_load(s, INSN_LD2, dest, base, offset);
    tcg_out_ext16s(s, TCG_TYPE_I64, dest, dest);
}

static const TCGOutOpLoad outop_ld16s = {
    .base.static_constraint = C_O1_I1(r, r),
    .out = tgen_ld16s,
};

static void tgen_ld32u(TCGContext *s, TCGType type, TCGReg dest,
                       TCGReg base, ptrdiff_t offset)
{
    tcg_out_load(s, INSN_LD4, dest, base, offset);
}

static const TCGOutOpLoad outop_ld32u = {
    .base.static_constraint = C_O1_I1(r, r),
    .out = tgen_ld32u,
};

static void tgen_ld32s(TCGContext *s, TCGType type, TCGReg dest,
                       TCGReg base, ptrdiff_t offset)
{
    tcg_out_load(s, INSN_LD4, dest, base, offset);
    tcg_out_ext32s(s, dest, dest);
}

static const TCGOutOpLoad outop_ld32s = {
    .base.static_constraint = C_O1_I1(r, r),
    .out = tgen_ld32s,
};

static void tgen_movcond(TCGContext *s, TCGType type, TCGCond cond,
                         TCGReg ret, TCGReg c1, TCGArg c2, bool const_c2,
                         TCGArg vt, bool const_vt, TCGArg vf, bool const_vf)
{
    /* The constraint keeps both value operands in registers.  */
    tcg_debug_assert(!const_vt && !const_vf);
    tcg_out_movcond(s, cond, ret, c1, c2, vt, vf, const_c2,
                    type == TCG_TYPE_I32);
}

static const TCGOutOpMovcond outop_movcond = {
    .base.static_constraint = C_O1_I4(r, r, rS, r, r),
    .out = tgen_movcond,
};

static void tgen_mul(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_MUL4 : INSN_MUL, a0, a1, a2);
}

static void tgen_muli(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, type == TCG_TYPE_I32 ? INSN_MUL4I : INSN_MULI,
                     a0, a1, a2);
}

static const TCGOutOpBinary outop_mul = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_mul,
    .out_rri = tgen_muli,
};

static const TCGOutOpMul2 outop_muls2 = {
    .base.static_constraint = C_NotImplemented,
};

static void tgen_mulsh(TCGContext *s, TCGType type,
                       TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_MULHS_W : INSN_MULHS_L,
                   a0, a1, a2);
}

static const TCGOutOpBinary outop_mulsh = {
    .base.static_constraint = C_O1_I2(r, r, r),
    .out_rrr = tgen_mulsh,
};

static const TCGOutOpMul2 outop_mulu2 = {
    .base.static_constraint = C_NotImplemented,
};

static void tgen_muluh(TCGContext *s, TCGType type,
                       TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_MULH_W : INSN_MULH_L,
                   a0, a1, a2);
}

static const TCGOutOpBinary outop_muluh = {
    .base.static_constraint = C_O1_I2(r, r, r),
    .out_rrr = tgen_muluh,
};

static const TCGOutOpBinary outop_nand = {
    .base.static_constraint = C_NotImplemented,
};

static void tgen_neg(TCGContext *s, TCGType type, TCGReg a0, TCGReg a1)
{
    tcg_out32(s, encode_neg(type == TCG_TYPE_I32 ? INSN_RSUB_I_W
                                                 : INSN_RSUB_I_L, a0, a1));
}

static const TCGOutOpUnary outop_neg = {
    .base.static_constraint = C_O1_I1(r, r),
    .out_rr = tgen_neg,
};

static const TCGOutOpBinary outop_nor = {
    .base.static_constraint = C_NotImplemented,
};

static const TCGOutOpUnary outop_not = {
    .base.static_constraint = C_NotImplemented,
};

static void tgen_or(TCGContext *s, TCGType type,
                    TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, INSN_OR_L, a0, a1, a2);
}

static void tgen_ori(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, INSN_ORI, a0, a1, a2);
}

static const TCGOutOpBinary outop_or = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_or,
    .out_rri = tgen_ori,
};

static void tgen_orc(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, INSN_ORN_L, a0, a1, a2);
}

static void tgen_orci(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, INSN_ORI, a0, a1, ~a2);
}

static const TCGOutOpBinary outop_orc = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_orc,
    .out_rri = tgen_orci,
};

static void tgen_rems(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_MODS_W : INSN_MODS_L,
                   a0, a1, a2);
}

static const TCGOutOpBinary outop_rems = {
    .base.static_constraint = C_O1_I2(r, r, r),
    .out_rrr = tgen_rems,
};

static void tgen_remu(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_MOD_W : INSN_MOD_L,
                   a0, a1, a2);
}

static const TCGOutOpBinary outop_remu = {
    .base.static_constraint = C_O1_I2(r, r, r),
    .out_rrr = tgen_remu,
};

static void tgen_rotl(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_ROL_W : INSN_ROL_L,
                   a0, a1, a2);
}

static void tgen_rotli(TCGContext *s, TCGType type,
                       TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    /*
     * The rotate amount is encoded as 64 - a2 in the 6-bit immediate
     * field, so 0 is not representable.  tcg_optimize() folds
     * rotate-by-0 away, but don't rely on that for encodability.
     */
    if (a2 == 0) {
        tcg_out_mov(s, type, a0, a1);
        return;
    }
    tcg_out_opc_immu6(s, type == TCG_TYPE_I32 ? INSN_ROL_I_W : INSN_ROL_I_L,
                      a0, a1, a2);
}

static const TCGOutOpBinary outop_rotl = {
    .base.static_constraint = C_O1_I2(r, r, ru),
    .out_rrr = tgen_rotl,
    .out_rri = tgen_rotli,
};

static void tgen_rotr(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_ROR_W : INSN_ROR_L,
                   a0, a1, a2);
}

static void tgen_rotri(TCGContext *s, TCGType type,
                       TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_immu6(s, type == TCG_TYPE_I32 ? INSN_ROR_I_W : INSN_ROR_I_L,
                      a0, a1, 64 - a2);
}

static const TCGOutOpBinary outop_rotr = {
    .base.static_constraint = C_O1_I2(r, r, ru),
    .out_rrr = tgen_rotr,
    .out_rri = tgen_rotri,
};

static void tgen_sar(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_SAR_W : INSN_SAR_L,
                   a0, a1, a2);
}

static void tgen_sari(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_immu6(s, type == TCG_TYPE_I32 ? INSN_SAR4I : INSN_SARI,
                      a0, a1, 64 - a2);
}

static const TCGOutOpBinary outop_sar = {
    .base.static_constraint = C_O1_I2(r, r, ru),
    .out_rrr = tgen_sar,
    .out_rri = tgen_sari,
};

static void tgen_setcond(TCGContext *s, TCGType type, TCGCond cond,
                         TCGReg dest, TCGReg a1, TCGReg a2)
{
    tcg_out_setcond(s, cond, dest, a1, a2, false,
                    type == TCG_TYPE_I32, false);
}

static void tgen_setcondi(TCGContext *s, TCGType type, TCGCond cond,
                          TCGReg dest, TCGReg a1, tcg_target_long a2)
{
    tcg_out_setcond(s, cond, dest, a1, a2, true,
                    type == TCG_TYPE_I32, false);
}

static const TCGOutOpSetcond outop_setcond = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_setcond,
    .out_rri = tgen_setcondi,
};

static void tgen_negsetcond(TCGContext *s, TCGType type, TCGCond cond,
                            TCGReg dest, TCGReg a1, TCGReg a2)
{
    tcg_out_setcond(s, cond, dest, a1, a2, false,
                    type == TCG_TYPE_I32, true);
}

static void tgen_negsetcondi(TCGContext *s, TCGType type, TCGCond cond,
                             TCGReg dest, TCGReg a1, tcg_target_long a2)
{
    tcg_out_setcond(s, cond, dest, a1, a2, true,
                    type == TCG_TYPE_I32, true);
}

static const TCGOutOpSetcond outop_negsetcond = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_negsetcond,
    .out_rri = tgen_negsetcondi,
};

static void tgen_sextract(TCGContext *s, TCGType type, TCGReg a0, TCGReg a1,
                          unsigned ofs, unsigned len)
{
    if (type == TCG_TYPE_I32) {
        tcg_out_opc_extr(s, INSN_EXTRS_W, a0, a1, form_OP_SH_4, ofs, len);
    } else {
        tcg_out_opc_extr(s, INSN_EXTRS_L, a0, a1, form_OP_SH_8, ofs, len);
    }
}

static const TCGOutOpExtract outop_sextract = {
    .base.static_constraint = C_O1_I1(r, r),
    .out_rr = tgen_sextract,
};

static void tgen_shl(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_SHL_W : INSN_SHL_L,
                   a0, a1, a2);
}

static void tgen_shli(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    /* As in tgen_rotli, a shift amount of 0 is not representable. */
    if (a2 == 0) {
        tcg_out_mov(s, type, a0, a1);
        return;
    }
    tcg_out_opc_immu6(s, type == TCG_TYPE_I32 ? INSN_SHL4I : INSN_SHLI,
                      a0, a1, a2);
}

static const TCGOutOpBinary outop_shl = {
    .base.static_constraint = C_O1_I2(r, r, ru),
    .out_rrr = tgen_shl,
    .out_rri = tgen_shli,
};

static void tgen_shr(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_SHR_W : INSN_SHR_L,
                   a0, a1, a2);
}

static void tgen_shri(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_immu6(s, type == TCG_TYPE_I32 ? INSN_SHR4I : INSN_SHRI,
                      a0, a1, 64 - a2);
}

static const TCGOutOpBinary outop_shr = {
    .base.static_constraint = C_O1_I2(r, r, ru),
    .out_rrr = tgen_shr,
    .out_rri = tgen_shri,
};

static void tgen_sub(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, type == TCG_TYPE_I32 ? INSN_SUB_W : INSN_SUB_L,
                   a0, a1, a2);
}

static const TCGOutOpSubtract outop_sub = {
    .base.static_constraint = C_O1_I2(r, r, r),
    .out_rrr = tgen_sub,
};

static const TCGOutOpAddSubCarry outop_subbo = {
    .base.static_constraint = C_NotImplemented,
};

static const TCGOutOpAddSubCarry outop_subbi = {
    .base.static_constraint = C_NotImplemented,
};

static const TCGOutOpAddSubCarry outop_subbio = {
    .base.static_constraint = C_NotImplemented,
};

static void tcg_out_set_borrow(TCGContext *s)
{
    g_assert_not_reached();
}

static void tgen_xor(TCGContext *s, TCGType type,
                     TCGReg a0, TCGReg a1, TCGReg a2)
{
    tcg_out_opc_rr(s, INSN_XOR_L, a0, a1, a2);
}

static void tgen_xori(TCGContext *s, TCGType type,
                      TCGReg a0, TCGReg a1, tcg_target_long a2)
{
    tcg_out_opc_imms(s, INSN_XORI, a0, a1, a2);
}

static const TCGOutOpBinary outop_xor = {
    .base.static_constraint = C_O1_I2(r, r, rS),
    .out_rrr = tgen_xor,
    .out_rri = tgen_xori,
};

static void tgen_st8(TCGContext *s, TCGType type, TCGReg data,
                     TCGReg base, ptrdiff_t offset)
{
    tcg_out_store(s, INSN_ST1, data, base, offset);
}

static const TCGOutOpStore outop_st8 = {
    .base.static_constraint = C_O0_I2(r, r),
    .out_r = tgen_st8,
};

static void tgen_st16(TCGContext *s, TCGType type, TCGReg data,
                      TCGReg base, ptrdiff_t offset)
{
    tcg_out_store(s, INSN_ST2, data, base, offset);
}

static const TCGOutOpStore outop_st16 = {
    .base.static_constraint = C_O0_I2(r, r),
    .out_r = tgen_st16,
};

static const TCGOutOpStore outop_st = {
    .base.static_constraint = C_O0_I2(r, r),
    .out_r = tcg_out_st,
};

static void tgen_qemu_ld(TCGContext *s, TCGType type, TCGReg data_reg,
                         TCGReg addr_reg, MemOpIdx oi)
{
    tcg_out_qemu_ld(s, data_reg, addr_reg, oi, type);
}

static const TCGOutOpQemuLdSt outop_qemu_ld = {
    .base.static_constraint = C_O1_I1(r, l),
    .out = tgen_qemu_ld,
};

static const TCGOutOpQemuLdSt2 outop_qemu_ld2 = {
    .base.static_constraint = C_NotImplemented,
};

static void tgen_qemu_st(TCGContext *s, TCGType type, TCGReg data_reg,
                         TCGReg addr_reg, MemOpIdx oi)
{
    tcg_out_qemu_st(s, data_reg, addr_reg, oi, type);
}

static const TCGOutOpQemuLdSt outop_qemu_st = {
    .base.static_constraint = C_O0_I2(r, l),
    .out = tgen_qemu_st,
};

static const TCGOutOpQemuLdSt2 outop_qemu_st2 = {
    .base.static_constraint = C_NotImplemented,
};

static TCGConstraintSetIndex
tcg_target_op_def(TCGOpcode op,TCGType type, unsigned flags)
{
    switch (op) {
    // Vectors
    case INDEX_op_add_vec:
    case INDEX_op_sub_vec:
    case INDEX_op_mul_vec:
    case INDEX_op_xor_vec:
    case INDEX_op_or_vec:
    case INDEX_op_andc_vec:
    case INDEX_op_orc_vec:
    case INDEX_op_eqv_vec:
    case INDEX_op_and_vec:
    case INDEX_op_cmp_vec:
    case INDEX_op_ssadd_vec:
    case INDEX_op_sssub_vec:
    case INDEX_op_usadd_vec:
    case INDEX_op_ussub_vec:
    case INDEX_op_smax_vec:
    case INDEX_op_smin_vec:
    case INDEX_op_umax_vec:
    case INDEX_op_umin_vec:
    case INDEX_op_shlv_vec:
    case INDEX_op_shrv_vec:
    case INDEX_op_sarv_vec:
    case INDEX_op_rotlv_vec:
    case INDEX_op_rotrv_vec:
        return C_O1_I2(v, v, v);
    case INDEX_op_not_vec:
    case INDEX_op_neg_vec:
    case INDEX_op_abs_vec:
    case INDEX_op_shli_vec:
    case INDEX_op_shri_vec:
    case INDEX_op_sari_vec:
    case INDEX_op_rotli_vec:
        return C_O1_I1(v, v);
    case INDEX_op_ld_vec:
    case INDEX_op_dupm_vec:
        return C_O1_I1(v, r);
    case INDEX_op_st_vec:
        return C_O0_I2(v, r);
    case INDEX_op_dup_vec:
        return C_O1_I1(v, vr);
    case INDEX_op_tachyum_vmeq_vec:
    case INDEX_op_bitsel_vec:
        return C_O1_I3(v, v, v, v);

    default:
        return C_NotImplemented;
    }
}

static void tcg_out_vec_op(TCGContext *s, TCGOpcode opc,
                           unsigned vecl, unsigned vece,
                           const TCGArg args[TCG_MAX_OP_ARGS],
                           const int const_args[TCG_MAX_OP_ARGS])
{
    static const uint32_t
        add_op[4]   = {INSN_VADD1,    INSN_VADD2, INSN_VADD4, INSN_VADD8},
        sub_op[4]   = {INSN_VSUB1,    INSN_VSUB2, INSN_VSUB4, INSN_VSUB8},
        mul_op[4]   = {INSN_VMUL1,    INSN_VMUL2, INSN_VMUL4, INSN_VMUL8},
        neg_op[4]   = {INSN_VNEG_B,   INSN_VNEG_H, INSN_VNEG_W, INSN_VNEG_L},
        not_op[4]   = {INSN_VNOT_B,   INSN_VNOT_H, INSN_VNOT_W, INSN_VNOT_L},
        abs_op[4]   = {INSN_VABS1,    INSN_VABS2, INSN_VABS4, INSN_VABS8},
        and_op[4]   = {INSN_VAND1,    INSN_VAND2, INSN_VAND4, INSN_VAND8},
        andc_op[4]  = {INSN_VANN1,    INSN_VANN2, INSN_VANN4, INSN_VANN8},
        eqv_op[4]   = {INSN_VXNR1,    INSN_VXNR2, INSN_VXNR4, INSN_VXNR8},
        or_op[4]    = {INSN_VOR1,     INSN_VOR2, INSN_VOR4, INSN_VOR8},
        orc_op[4]   = {INSN_VORN1,    INSN_VORN2, INSN_VORN4, INSN_VORN8},
        xor_op[4]   = {INSN_VXOR1,    INSN_VXOR2, INSN_VXOR4, INSN_VXOR8},
        eq_op[4]    = {INSN_VEQ1,     INSN_VEQ2, INSN_VEQ4, INSN_VEQ8},
        ne_op[4]    = {INSN_VNE1,     INSN_VNE2, INSN_VNE4, INSN_VNE8},
        lts_op[4]   = {INSN_VLT1,     INSN_VLT2, INSN_VLT4, INSN_VLT8},
        ges_op[4]   = {INSN_VGE1,     INSN_VGE2, INSN_VGE4, INSN_VGE8},
        ltu_op[4]   = {INSN_VLO1,     INSN_VLO2, INSN_VLO4, INSN_VLO8},
        geu_op[4]   = {INSN_VHS1,     INSN_VHS2, INSN_VHS4, INSN_VHS8},
        umax_op[4]  = {INSN_VMAX1,    INSN_VMAX2, INSN_VMAX4, INSN_VMAX8},
        umin_op[4]  = {INSN_VMIN1,    INSN_VMIN2, INSN_VMIN4, INSN_VMIN8},
        smax_op[4]  = {INSN_VMAXS1,   INSN_VMAXS2, INSN_VMAXS4, INSN_VMAXS8},
        smin_op[4]  = {INSN_VMINS1,   INSN_VMINS2, INSN_VMINS4, INSN_VMINS8},
        sssub_op[4] = {INSN_VSUBS1,   INSN_VSUBS2, 0, 0},
        ussub_op[4] = {INSN_VSUBU1,   INSN_VSUBU2, 0, 0},
        ssadd_op[4] = {INSN_VADDS1,   INSN_VADDS2, 0, 0},
        usadd_op[4] = {INSN_VADDU1,   INSN_VADDU2, 0, 0},
        rotlv_op[4] = {INSN_VROL1,    INSN_VROL2, INSN_VROL4, INSN_VROL8},
        rotrv_op[4] = {INSN_VROR1,    INSN_VROR2, INSN_VROR4, INSN_VROR8},
        shlv_op[4]  = {INSN_VSHL1,    INSN_VSHL2, INSN_VSHL4, INSN_VSHL8},
        shrv_op[4]  = {INSN_VSHR1,    INSN_VSHR2, INSN_VSHR4, INSN_VSHR8},
        sarv_op[4]  = {INSN_VSAR1,    INSN_VSAR2, INSN_VSAR4, INSN_VSAR8},
        rotli_op[4] = {INSN_VROL_I_B, INSN_VROL_I_H, INSN_VROL_I_W, INSN_VROL_I_L},
        shli_op[4]  = {INSN_VSHL_I_B, INSN_VSHL_I_H, INSN_VSHL_I_W, INSN_VSHL_I_L},
        shri_op[4]  = {INSN_VSHR_I_B, INSN_VSHR_I_H, INSN_VSHR_I_W, INSN_VSHR_I_L},
        sari_op[4]  = {INSN_VSAR_I_B, INSN_VSAR_I_H, INSN_VSAR_I_W, INSN_VSAR_I_L},
        vmeq_op[4]  = {INSN_VMEQ_B,   INSN_VMEQ_H,   INSN_VMEQ_W, INSN_VMEQ_L},
        vlut_op[4]  = {INSN_VLUT_B,   INSN_VLUT_H,   INSN_VLUT_W, INSN_VLUT_L};

    TCGType type = vecl + TCG_TYPE_V64;
    TCGArg a0 = args[0];
    TCGArg a1 = args[1];
    TCGArg a2 = args[2];
    uint32_t insn;
    bool swap_args = false;

    switch (opc)
    {
    case INDEX_op_ld_vec:
        return tcg_out_ld(s, type, a0, a1, a2);
    case INDEX_op_st_vec:
        return tcg_out_st(s, type, a0, a1, a2);
    case INDEX_op_dupm_vec:
        tcg_out_dupm_vec(s, type, vece, a0, a1, a2);
        return;
    case INDEX_op_add_vec:
        insn = add_op[vece];
        break;
    case INDEX_op_sub_vec:
        insn = sub_op[vece];
        break;
    case INDEX_op_mul_vec:
        insn = mul_op[vece];
        break;
    case INDEX_op_neg_vec:
        insn = neg_op[vece];
        a2 = 0;
        break;
    case INDEX_op_not_vec:
        insn = not_op[vece];
        a2 = 0;
        break;
    case INDEX_op_abs_vec:
        insn = abs_op[vece];
        a2 = 0;
        break;
    case INDEX_op_and_vec:
        insn = and_op[vece];
        break;
    case INDEX_op_andc_vec:
        insn = andc_op[vece];
        break;
    case INDEX_op_eqv_vec:
        insn = eqv_op[vece];
        break;
    case INDEX_op_or_vec:
        insn = or_op[vece];
        break;
    case INDEX_op_orc_vec:
        insn = orc_op[vece];
        break;
    case INDEX_op_xor_vec:
        insn = xor_op[vece];
        break;
    case INDEX_op_ssadd_vec:
        insn = ssadd_op[vece];
        break;
    case INDEX_op_sssub_vec:
        insn = sssub_op[vece];
        break;
    case INDEX_op_usadd_vec:
        insn = usadd_op[vece];
        break;
    case INDEX_op_ussub_vec:
        insn = ussub_op[vece];
        break;
    case INDEX_op_smax_vec:
        insn = smax_op[vece];
        break;
    case INDEX_op_smin_vec:
        insn = smin_op[vece];
        break;
    case INDEX_op_umax_vec:
        insn = umax_op[vece];
        break;
    case INDEX_op_umin_vec:
        insn = umin_op[vece];
        break;
    case INDEX_op_shlv_vec:
        insn = shlv_op[vece];
        break;
    case INDEX_op_shrv_vec:
        insn = shrv_op[vece];
        break;
    case INDEX_op_sarv_vec:
        insn = sarv_op[vece];
        break;
    case INDEX_op_rotlv_vec:
        insn = rotlv_op[vece];
        break;
    case INDEX_op_rotrv_vec:
        insn = rotrv_op[vece];
        break;
    case INDEX_op_shli_vec:
        tcg_out_opc_vec_shifts(s, shli_op[vece], a0, a1, a2);
        return;
    case INDEX_op_shri_vec:
        tcg_out_opc_vec_shifts(s, shri_op[vece], a0, a1, a2);
        return;
    case INDEX_op_sari_vec:
        tcg_out_opc_vec_shifts(s, sari_op[vece], a0, a1, a2);
        return;
    case INDEX_op_rotli_vec:
        tcg_out_opc_vec_shifts(s, rotli_op[vece], a0, a1, a2);
        return;
    case INDEX_op_cmp_vec:
        /*
         * tcg_can_emit_vec_op() claims every TCGCond for cmp_vec, so all ten
         * orderings have to land on an opcode here.  The hardware provides
         * LT/GE signed and LO/HS unsigned; the four missing orderings are the
         * available ones with the operands swapped:
         *   a >  b  <=>  b <  a       a <= b  <=>  b >= a
         *   a >u b  <=>  b <u a       a <=u b <=>  b >=u a
         */
        switch (args[3])
        {
        case TCG_COND_EQ:  insn = eq_op[vece];  break;
        case TCG_COND_NE:  insn = ne_op[vece];  break;
        case TCG_COND_LT:  insn = lts_op[vece]; break;
        case TCG_COND_GT:  insn = lts_op[vece]; swap_args = true; break;
        case TCG_COND_GE:  insn = ges_op[vece]; break;
        case TCG_COND_LE:  insn = ges_op[vece]; swap_args = true; break;
        case TCG_COND_LTU: insn = ltu_op[vece]; break;
        case TCG_COND_GTU: insn = ltu_op[vece]; swap_args = true; break;
        case TCG_COND_GEU: insn = geu_op[vece]; break;
        case TCG_COND_LEU: insn = geu_op[vece]; swap_args = true; break;
        default:
            g_assert_not_reached();
        }
        break;

    case INDEX_op_bitsel_vec:
        /*
         * bitsel: a0 = (a1 & a2) | (~a1 & args[3]), a per-bit blend with a1 as
         * the select mask.  VLUT is a per-bit ternary LUT (like x86 vpternlog):
         * out_bit = imm8[(a<<2) | (b<<1) | c] over sources (a=RA, b=RB, c=RX).
         * With a=mask, b=a2, c=args[3], the blend truth table is imm8 = 0xCA.
         * The p0 predicate (encoded 0) keeps all lanes active.  This is one
         * two-slot insn vs. the generic three-op and/andc/or expansion.
         */
        tcg_out_opc_rrr_imm8(s, vlut_op[vece], VEC_REG(a0), VEC_REG(a1),
                             VEC_REG(a2), VEC_REG(args[3]), 0xCA);
        return;

    case INDEX_op_tachyum_vmeq_vec:
        tcg_out_opc_rrr(s, vmeq_op[vece], VEC_REG(a0), VEC_REG(a1), VEC_REG(a2), VEC_REG(args[3]));
        return;

    case INDEX_op_mov_vec:  /* Always emitted via tcg_out_mov.  */
    case INDEX_op_dup_vec:  /* Always emitted via tcg_out_dup_vec.  */
    default:
        g_assert_not_reached();
    }

    tcg_debug_assert(insn != 0);
    if (swap_args)
        tcg_out_opc_rr(s, insn, VEC_REG(a0), VEC_REG(a2), VEC_REG(a1));
    else
        tcg_out_opc_rr(s, insn, VEC_REG(a0), VEC_REG(a1), VEC_REG(a2));
}

/* Return zero if the tuple (opc, type, vece) is unsupportable;
   return > 0 if it is directly supportable;
   return < 0 if we must call tcg_expand_vec_op.  */
int tcg_can_emit_vec_op(TCGOpcode opc, TCGType type, unsigned vece)
{
    switch (opc)
    {
    case INDEX_op_add_vec:
    case INDEX_op_sub_vec:
    case INDEX_op_and_vec:
    case INDEX_op_or_vec:
    case INDEX_op_xor_vec:
    case INDEX_op_andc_vec:
    case INDEX_op_orc_vec:
    case INDEX_op_eqv_vec:
    case INDEX_op_neg_vec:
    case INDEX_op_abs_vec:
    case INDEX_op_not_vec:
    case INDEX_op_cmp_vec:
    case INDEX_op_bitsel_vec:
    case INDEX_op_mul_vec:
    case INDEX_op_smax_vec:
    case INDEX_op_smin_vec:
    case INDEX_op_umax_vec:
    case INDEX_op_umin_vec:
    case INDEX_op_rotlv_vec:
    case INDEX_op_rotrv_vec:
    case INDEX_op_shrv_vec:
    case INDEX_op_sarv_vec:
    case INDEX_op_shlv_vec:
    case INDEX_op_shli_vec:
    case INDEX_op_shri_vec:
    case INDEX_op_sari_vec:
    case INDEX_op_rotli_vec:
        return 1;

    case INDEX_op_cmpsel_vec:
        return -1;

    case INDEX_op_ssadd_vec:
    case INDEX_op_sssub_vec:
    case INDEX_op_usadd_vec:
    case INDEX_op_ussub_vec:
        return vece <= MO_16;

    default:
        return 0;
    }
}

static void expand_vec_cmpsel(TCGType type, unsigned vece, TCGv_vec v0,
                              TCGv_vec c1, TCGv_vec c2,
                              TCGv_vec v3, TCGv_vec v4, TCGCond cond)
{
    TCGv_vec cmp_res = tcg_temp_new_vec(type);

    /*
     * cmp_vec emits every condition directly, so the compare needs no fixup
     * and cannot come back inverted -- only the select is left to expand.
     * Going through tcg_gen_cmp_vec() rather than vec_gen_4() also picks up
     * the TSTEQ/TSTNE rewrite for !TCG_TARGET_HAS_tst_vec, which
     * tcg_gen_cmpsel_vec() does not apply on the path into here.
     */
    tcg_gen_cmp_vec(cond, vece, cmp_res, c1, c2);
    vec_gen_4(INDEX_op_tachyum_vmeq_vec, type, vece,
              tcgv_vec_arg(v0), tcgv_vec_arg(cmp_res),
              tcgv_vec_arg(v4), tcgv_vec_arg(v3));
    tcg_temp_free_vec(cmp_res);
}

void tcg_expand_vec_op(TCGOpcode opc, TCGType type, unsigned vece, TCGArg a0, ...)
{
    va_list va;
    TCGArg a2;
    TCGv_vec v0, v1, v2, v3, v4;

    va_start(va, a0);
    v0 = temp_tcgv_vec(arg_temp(a0));
    v1 = temp_tcgv_vec(arg_temp(va_arg(va, TCGArg)));
    a2 = va_arg(va, TCGArg);

    switch (opc) {
    case INDEX_op_cmpsel_vec:
        v2 = temp_tcgv_vec(arg_temp(a2));
        v3 = temp_tcgv_vec(arg_temp(va_arg(va, TCGArg)));
        v4 = temp_tcgv_vec(arg_temp(va_arg(va, TCGArg)));
        expand_vec_cmpsel(type, vece, v0, v1, v2, v3, v4, va_arg(va, TCGArg));
        break;

    default:
        break;
    }

    va_end(va);
}

static const int tcg_target_callee_save_regs[] = {
    TCG_REG_TP,
    TCG_REG_FP,
    TCG_REG_R8,
    TCG_REG_R9,
    TCG_REG_R10,
    TCG_REG_R11,
    TCG_REG_R12,
    TCG_REG_R13,
    TCG_REG_R14,
    TCG_REG_RA,
    TCG_REG_R16,
    TCG_REG_R17,
    TCG_REG_R18,
    TCG_REG_R19,
    TCG_REG_R20,
    TCG_REG_R21,
    TCG_REG_R22,
    TCG_REG_R23,

    /*
     * V24-V31 are callee-saved in the Prodigy C ABI but are reserved (never
     * allocated) in tcg_target_init, so the TB never clobbers them and they
     * need no prologue spill here.
     */
};

/* Stack frame parameters.  */
#define REG_SIZE (TCG_TARGET_REG_BITS / 8)
#define SAVE_SIZE ((int)ARRAY_SIZE(tcg_target_callee_save_regs) * REG_SIZE)
#define TEMP_SIZE (CPU_TEMP_BUF_NLONGS * (int)sizeof(long))
#define FRAME_SIZE ((TCG_STATIC_CALL_ARGS_SIZE + TEMP_SIZE + SAVE_SIZE + TCG_TARGET_STACK_ALIGN - 1) & -TCG_TARGET_STACK_ALIGN)
#define SAVE_OFS (TCG_STATIC_CALL_ARGS_SIZE + TEMP_SIZE)

/* We're expecting to be able to use an immediate for frame allocation.  */
QEMU_BUILD_BUG_ON(FRAME_SIZE > 0x7ff);

/* Generate global QEMU prologue and epilogue code */
static void tcg_target_qemu_prologue(TCGContext *s)
{
    int i;

    tcg_set_frame(s, TCG_REG_SP, TCG_STATIC_CALL_ARGS_SIZE, TEMP_SIZE);
    /* TB prologue */
    tcg_out_opc_imms(s, INSN_ADD_I_L, TCG_REG_SP, TCG_REG_SP, -FRAME_SIZE);
    for (i = 0; i < ARRAY_SIZE(tcg_target_callee_save_regs); i++) {
        tcg_out_st(s, TCG_TYPE_REG, tcg_target_callee_save_regs[i],
                   TCG_REG_SP, SAVE_OFS + i * REG_SIZE);
    }

#if !defined(CONFIG_SOFTMMU)
    if (guest_base != 0) {
        tcg_out_movi(s, TCG_TYPE_PTR, TCG_GUEST_BASE_REG, guest_base);
        tcg_regset_set_reg(s->reserved_regs, TCG_GUEST_BASE_REG);
    }
#endif

    // Set p1..p3 for subsize vector handling
    // The values have to be not changed during translation
    // p1 - VLEN/2, p2 - VLEN/4, p3 - VLEN/8
    tcg_out32(s, TACHYUM_OPC_CTOR(INSN_PMASKI) |
                 TACHYUM_INSN_ARG_CTOR_RD(P3_REG) | TACHYUM_INSN_ARG_CTOR(VPU_UIMM8, (VLEN_BITS / 8) / 8));
    tcg_out32(s, TACHYUM_OPC_CTOR(INSN_PMASKI) |
                 TACHYUM_INSN_ARG_CTOR_RD(P2_REG) | TACHYUM_INSN_ARG_CTOR(VPU_UIMM8, (VLEN_BITS / 8) / 4));
    tcg_out32(s, TACHYUM_OPC_CTOR(INSN_PMASKI) |
                 TACHYUM_INSN_ARG_CTOR_RD(P1_REG) | TACHYUM_INSN_ARG_CTOR(VPU_UIMM8, (VLEN_BITS / 8) / 2));

    /* Call generated code */
    tcg_out_mov(s, TCG_TYPE_PTR, TCG_AREG0, tcg_target_call_iarg_regs[0]);
    tcg_out_opc_jumpr(s, INSN_JMPR, tcg_target_call_iarg_regs[1]);
    tcg_out_nop_align(s);

    /* Return path for goto_ptr */
    tcg_code_gen_epilogue = tcg_splitwx_to_rx(s->code_ptr);

    // Load return value 0
    tcg_out_opc_imms18(s, INSN_LI, TCG_REG_R24, 0, false);
    // Alignment
    tcg_out_nop_align(s);

    /* TB epilogue */
    tb_ret_addr = tcg_splitwx_to_rx(s->code_ptr);
    for (i = 0; i < ARRAY_SIZE(tcg_target_callee_save_regs); i++) {
        tcg_out_ld(s, TCG_TYPE_REG, tcg_target_callee_save_regs[i],
                   TCG_REG_SP, SAVE_OFS + i * REG_SIZE);
    }

    tcg_out_opc_imms(s, INSN_ADD_I_L, TCG_REG_SP, TCG_REG_SP, FRAME_SIZE);

    tcg_out32(s, TACHYUM_OPC_CTOR(INSN_RET));
}

static void tcg_out_tb_start(TCGContext *s)
{
    /* nothing to do */
}

static void tcg_target_init(TCGContext *s)
{
    tcg_target_available_regs[TCG_TYPE_I32]  = ALL_GENERAL_REGS;
    tcg_target_available_regs[TCG_TYPE_I64]  = ALL_GENERAL_REGS;
    tcg_target_available_regs[TCG_TYPE_V64]  = ALL_VECTOR_REGS;
    tcg_target_available_regs[TCG_TYPE_V128] = ALL_VECTOR_REGS;
    tcg_target_available_regs[TCG_TYPE_V256] = ALL_VECTOR_REGS;

    tcg_target_call_clobber_regs = ALL_GENERAL_REGS | ALL_VECTOR_REGS;

    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R8);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R9);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R10);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R11);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R12);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R13);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R14);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R16);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R17);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R18);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R19);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R20);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R21);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R22);
    tcg_regset_reset_reg(tcg_target_call_clobber_regs, TCG_REG_R23);

    /* V24-V31 are callee-saved per the Prodigy C ABI, not call-clobbered. */
    tcg_target_call_clobber_regs &= ~MAKE_64BIT_MASK(TCG_REG_V24, 8);

    s->reserved_regs = 0;
    tcg_regset_set_reg(s->reserved_regs, TCG_REG_TMP0);  /* internal use */
    tcg_regset_set_reg(s->reserved_regs, TCG_REG_TMP1);  /* internal use */
    tcg_regset_set_reg(s->reserved_regs, TCG_REG_TMP2);  /* internal use */
    tcg_regset_set_reg(s->reserved_regs, TCG_REG_SP);  /* stack pointer (r0) */
    tcg_regset_set_reg(s->reserved_regs, TCG_REG_TP);  /* thread pointer (r1) */
    tcg_regset_set_reg(s->reserved_regs, TCG_REG_FP);  /* frame pointer (r7) */
    tcg_regset_set_reg(s->reserved_regs, TCG_REG_RA);  /* return address (r15) */
    tcg_regset_set_reg(s->reserved_regs, TCG_REG_VTMP0);  /* internal use */

    /*
     * V24-V31 are callee-saved in the Prodigy C ABI. The TB prologue does not
     * spill vector registers, so keep them out of the allocator entirely; that
     * way generated code can never clobber the C runtime's callee-saved VRF.
     */
    for (int i = TCG_REG_V24; i <= TCG_REG_V31; i++) {
        tcg_regset_set_reg(s->reserved_regs, i);
    }
}

typedef struct {
    DebugFrameHeader h;
    uint8_t fde_def_cfa[4];
    uint8_t fde_reg_ofs[ARRAY_SIZE(tcg_target_callee_save_regs) * 2];
} DebugFrame;

#define ELF_HOST_MACHINE EM_TACHYUM

static const DebugFrame debug_frame = {
    .h.cie.len = sizeof(DebugFrameCIE) - 4, /* length after .len member */
    .h.cie.id = -1,
    .h.cie.version = 1,
    .h.cie.code_align = 1,
    .h.cie.data_align = -(TCG_TARGET_REG_BITS / 8) & 0x7f, /* sleb128 */
    .h.cie.return_column = TCG_REG_RA,

    /* Total FDE size does not include the "len" member.  */
    .h.fde.len = sizeof(DebugFrame) - offsetof(DebugFrame, h.fde.cie_offset),

    .fde_def_cfa = {
        12, TCG_REG_SP,                 /* DW_CFA_def_cfa sp, ... */
        (FRAME_SIZE & 0x7f) | 0x80,     /* ... uleb128 FRAME_SIZE */
        (FRAME_SIZE >> 7)
    },
    /*
     * DW_CFA_offset(reg): the callee-saved GPR saved at list index i lives at
     * SP + SAVE_OFS + i*REG_SIZE, i.e. CFA-relative offset (SAVE_OFS + i*REG_SIZE
     * - FRAME_SIZE). With data_align = -REG_SIZE, the factored (uleb128) offset
     * is (FRAME_SIZE - SAVE_OFS - i*REG_SIZE) / REG_SIZE. DWARF regno == the
     * hardware GPR number (identity map in the Prodigy GCC port). Entries follow
     * tcg_target_callee_save_regs in order.
     */
#define REG_SAVE_OFS(i)  ((FRAME_SIZE - SAVE_OFS - (i) * REG_SIZE) / REG_SIZE)
    .fde_reg_ofs = {
        0x80 + TCG_REG_TP,  REG_SAVE_OFS(0),
        0x80 + TCG_REG_FP,  REG_SAVE_OFS(1),
        0x80 + TCG_REG_R8,  REG_SAVE_OFS(2),
        0x80 + TCG_REG_R9,  REG_SAVE_OFS(3),
        0x80 + TCG_REG_R10, REG_SAVE_OFS(4),
        0x80 + TCG_REG_R11, REG_SAVE_OFS(5),
        0x80 + TCG_REG_R12, REG_SAVE_OFS(6),
        0x80 + TCG_REG_R13, REG_SAVE_OFS(7),
        0x80 + TCG_REG_R14, REG_SAVE_OFS(8),
        0x80 + TCG_REG_RA,  REG_SAVE_OFS(9),
        0x80 + TCG_REG_R16, REG_SAVE_OFS(10),
        0x80 + TCG_REG_R17, REG_SAVE_OFS(11),
        0x80 + TCG_REG_R18, REG_SAVE_OFS(12),
        0x80 + TCG_REG_R19, REG_SAVE_OFS(13),
        0x80 + TCG_REG_R20, REG_SAVE_OFS(14),
        0x80 + TCG_REG_R21, REG_SAVE_OFS(15),
        0x80 + TCG_REG_R22, REG_SAVE_OFS(16),
        0x80 + TCG_REG_R23, REG_SAVE_OFS(17),
    }
};

/* The largest factored offset (index 0) must fit a single-byte uleb128 slot. */
QEMU_BUILD_BUG_ON(REG_SAVE_OFS(0) > 0x7f);
#undef REG_SAVE_OFS

void tcg_register_jit(const void *buf, size_t buf_size)
{
    tcg_register_jit_int(buf, buf_size, &debug_frame, sizeof(debug_frame));
}
