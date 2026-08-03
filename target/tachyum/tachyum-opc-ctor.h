/**
 * @file
 * @brief     Macros to construct Tachyum instruction opcode
 * @author    Igor Lesik 2018
 * @copyright 2018 Tachyum Ltd.
 *
 *
 */
#pragma once

#define DEFINE_SPR_CTOR_DEFINES
#include "tachyum-opc.h"

// XXX - Delete this macro since it is redundant?
#define TACHYUM_OPC_CTOR(insn_id) TACHYUM_CONSTRUCT_OPCODE(insn_id)

/**
 * Generic argument constructors
 */
#define TACHYUM_INSN_ARG_CTOR(TYPE, val)      (form_OP_##TYPE(val, false))
#define TACHYUM_INSN_XIMM_ARG_CTOR(TYPE, val) (form_OP_##TYPE(val, true))


/**
 * Specific argument constructor for registers
 */
#define TACHYUM_INSN_ARG_CTOR_RD(val) form_F_REG_D(val)
#define TACHYUM_INSN_ARG_CTOR_RA(val) form_F_REG_A(val)
#define TACHYUM_INSN_ARG_CTOR_RB(val) form_F_REG_B(val)
#define TACHYUM_INSN_ARG_CTOR_RP(val) form_F_REG_P(val)
#define TACHYUM_INSN_ARG_CTOR_RX(val) ((TACHYUM_OPC)(val) << 18)

/**
 * Various instruction constructors
 */
#define TACHYUM_CTOR_INSN_NOP (TACHYUM_OPC_CTOR(INSN_NOP))

#define TACHYUM_CTOR_INSN_KCALL TACHYUM_OPC_CTOR(INSN_KCALL)

#define TACHYUM_CTOR_INSN_LI(reg_id,imm_val) \
  (TACHYUM_OPC_CTOR(INSN_LI) | \
   TACHYUM_INSN_ARG_CTOR_RD(reg_id) | form_OP_SIMM18(imm_val, false))

#ifdef PSEUDO_RELATIVE_PC_RELATIVE
#define TACHYUM_CTOR_INSN_LA(reg_id,pc_val,imm_val) \
  (TACHYUM_OPC_CTOR(INSN_LA) | \
   TACHYUM_INSN_ARG_CTOR_RD(reg_id) | form_pcrel1_target(pc_val, imm_val, false))
#else
#define TACHYUM_CTOR_INSN_LA(reg_id,pc_val,imm_val) \
  (TACHYUM_OPC_CTOR(INSN_LA) | \
   TACHYUM_INSN_ARG_CTOR_RD(reg_id) | form_OP_SIMM18(imm_val, false))
#endif

#define TACHYUM_CTOR_INSN_LU32I(reg_id,imm_val) \
  (TACHYUM_OPC_CTOR(INSN_LU32I) | \
   TACHYUM_INSN_ARG_CTOR_RD(reg_id) | form_OP_SIMM18(imm_val, false))

#define TACHYUM_CTOR_INSN_LD8(dest_reg_id,addr_reg_id,imm_val) \
  (TACHYUM_OPC_CTOR(INSN_LD8) | \
   TACHYUM_INSN_ARG_CTOR_RD(dest_reg_id) | \
   TACHYUM_INSN_ARG_CTOR_RA(addr_reg_id) | \
   form_OP_MEMOFS8(imm_val, false))

#define TACHYUM_CTOR_INSN_ST8(src_reg_id,addr_reg_id,imm_val) \
  (TACHYUM_OPC_CTOR(INSN_ST8) | \
   TACHYUM_INSN_ARG_CTOR_RD(src_reg_id) | \
   TACHYUM_INSN_ARG_CTOR_RA(addr_reg_id) | \
   form_OP_MEMOFS8(imm_val, false))

#ifdef PSEUDO_RELATIVE_PC_RELATIVE
#define TACHYUM_CTOR_INSN_LD8PC(reg_id, uses_ximm, pc_val, imm_val) \
  (TACHYUM_OPC_CTOR(INSN_LD8PC) | \
   (uses_ximm ? ((U64)TACHYUM_OPC_CTOR(INSN_XIMM) << 32) : 0) | \
   TACHYUM_INSN_ARG_CTOR_RD(reg_id) | \
   form_pcrel4_target(pc_val, imm_val, uses_ximm))
#else
#define TACHYUM_CTOR_INSN_LD8PC(reg_id, uses_ximm, pc_val, imm_val) \
  (TACHYUM_OPC_CTOR(INSN_LD8PC) | \
   (uses_ximm ? ((U64)TACHYUM_OPC_CTOR(INSN_XIMM) << 32) : 0) | \
   TACHYUM_INSN_ARG_CTOR_RD(reg_id) | \
   form_OP_RELOFS4(imm_val, uses_ximm))
#endif

#define TACHYUM_CTOR_INSN_JMPR(reg_id) \
  (TACHYUM_OPC_CTOR(INSN_JMPR) | \
   TACHYUM_INSN_ARG_CTOR_RA(reg_id))

#define TACHYUM_CTOR_INSN_JSRR(reg_id) \
  (TACHYUM_OPC_CTOR(INSN_JSRR) | \
   TACHYUM_INSN_ARG_CTOR_RA(reg_id))

#define TACHYUM_CTOR_INSN_RET \
  (TACHYUM_OPC_CTOR(INSN_RET))

#define TACHYUM_CTOR_INSN_ORI(dest_reg_id,src_reg_a,imm_val) \
  (TACHYUM_OPC_CTOR(INSN_ORI) | \
   TACHYUM_INSN_ARG_CTOR_RD(dest_reg_id) | \
   TACHYUM_INSN_ARG_CTOR_RA(src_reg_a) | \
   form_OP_ALU_SIMM(imm_val, false))

#define TACHYUM_CTOR_INSN_SUB(dest_reg_id,src_reg_a,src_reg_b) \
  (TACHYUM_OPC_CTOR(INSN_SUB_L) | \
   TACHYUM_INSN_ARG_CTOR_RD(dest_reg_id) | \
   TACHYUM_INSN_ARG_CTOR_RA(src_reg_a)   | \
   TACHYUM_INSN_ARG_CTOR_RB(src_reg_b))

#define TACHYUM_CTOR_INSN_FMOV_R2D(dest_reg_id,src_reg_id) \
  (TACHYUM_OPC_CTOR(INSN_FMOV_R2D) | \
   TACHYUM_INSN_ARG_CTOR_RD(dest_reg_id) | \
   TACHYUM_INSN_ARG_CTOR_RA(src_reg_id))

#define TACHYUM_CTOR_INSN_FMOV_D2R(dest_reg_id,src_reg_id) \
  (TACHYUM_OPC_CTOR(INSN_FMOV_D2R) | \
   TACHYUM_INSN_ARG_CTOR_RD(dest_reg_id) | \
   TACHYUM_INSN_ARG_CTOR_RA(src_reg_id))

#define TACHYUM_CTOR_INSN_MTS(group,rn,pl,reg_id) \
  (TACHYUM_OPC_CTOR(INSN_MTS) | \
   TACHYUM_INSN_ARG_CTOR_RD(((rn) << 2) | (pl)) | \
   TACHYUM_INSN_ARG_CTOR_RA(reg_id)             | \
   TACHYUM_INSN_ARG_CTOR_RB(group))

#define TACHYUM_CTOR_INSN_MFS(reg_id,group,rn,pl) \
  (TACHYUM_OPC_CTOR(INSN_MFS) | \
   TACHYUM_INSN_ARG_CTOR_RD(reg_id)             | \
   TACHYUM_INSN_ARG_CTOR_RA(((rn) << 2) | (pl)) | \
   TACHYUM_INSN_ARG_CTOR_RB(group))
