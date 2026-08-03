/* Instruction opcodes header for TACHYUM */
#pragma once

#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
#include "tachyum-opc-generated.h"

#define INSN_SIZE ((unsigned)sizeof (TACHYUM_OPC))
#define TACHYUM_INSN_SIZE ((unsigned)sizeof (TACHYUM_OPC))

/* size of register field */
#define REG_BITS 5

#ifndef TACHYUM_NUM_REGISTERS
  #define TACHYUM_NUM_REGISTERS   (1 << REG_BITS)
#endif

// Uncomment this line to enable pseudo-relative encoding for pc-relative
// load/stores (including "memjump"s)
// #define PSEUDO_RELATIVE_PC_RELATIVE

// Go for ABI_LP64_FLAT for now
//#define REG_WINDOWS_SUPPORT
#define REG_WINDOW_FIRST_REG 8
#define REG_WINDOW_LAST_REG 23
#define REG_WINDOW_SZ (REG_WINDOW_LAST_REG - REG_WINDOW_FIRST_REG + 1)
#define TACHYUM_RA_WINDOW_OFFSET 7

enum {
#ifdef REG_WINDOWS_SUPPORT
    // ABI_LP64_RW1
    TACHYUM_ARG0_REG = 8,           /* arg0 register (to read) in callee */
    TACHYUM_ARG0_CALLER_REG = 24,   /* arg0 register (to write) in caller */
#else
    // ABI_LP64_FLAT
    TACHYUM_ARG0_REG = 24,           /* arg0 register */
    TACHYUM_ARG0_CALLER_REG = 24,
#endif
    TACHYUM_SYSCALL_ARG0_REG = 24,   /* arg0 register for syscall */
    TACHYUM_SYSCALL_REG = 31,        /* syscall number register */
    TACHYUM_RETVAL_REG = 24,         /* return value register (to read) in caller,
                                        also to write in syscall (no reg window move for kcall) */
    TACHYUM_TMP_REG = 2,              /* first tmp reg */
    TACHYUM_RA_REG = 15,              /* return address register */
    TACHYUM_SP_REG = 0,               /* stack pointer */
    TACHYUM_TP_REG = 1,               /* thread pointer */
    TACHYUM_FP_REG = 7,               /* frame pointer */
    TACHYUM_V0_REG = 0x20,            /* first V register */
    TACHYUM_P0_REG = 0x40             /* first P register */
};

#define PREG_SZ 8

/* size of immediate field in ALU ops and [R+offs] addressing mode */
#define ALU_IMM_BITS 13

/* size of larger ALU immediate field when RB is not used (li, lui, etc.) */
#define ALU_LARGER_IMM_BITS (ALU_IMM_BITS + REG_BITS)

/* size of absolute portion of target (total for the field in the insn
   and the implied bits) */
#define TGT_ABS_BITS 12

/* size of field in conditional branch ops for absolute portion of target */
#define CBR_ABS_BITS (TGT_ABS_BITS - CBR_TARGET_ALIGN_BITS)

/* size of field in conditional branch ops for relative portion of target */
#define CBR_TGT_OFS_BITS 3

/* size of immediate field in conditional branch ops (not counting sign) */
#define CBR_IMM_BITS 7

/* size of immediate field in prefix donating extra bits to the actual op */
#define XIMM_BITS 23
/* size of immediate field in prefix for instructions using RX */
#define XIMM_RX_BITS (XIMM_BITS - REG_BITS)

/* size of field in prefix donating extra bits for CBR immediates */
#define XIMM_CBR_IMM_BITS 14

/* size of field in prefix donating extra bits for CBR targets */
#define XIMM_CBR_OFS_BITS (XIMM_BITS - XIMM_CBR_IMM_BITS)

/* by how much we're skewing address displacement field towards negative numbers */
#define MEMOFS_SKEW     64

#define ADJ_MEMOFS_WR(v)    ((v) + MEMOFS_SKEW)

/* all possible placements for secondary opcode enumerated.
   for ops which only use primary opcode, first option will be used.
*/
#define SOP_ONLY(SOP)               ((SOP) << 23)
#define SOP_4slots(SOP)             ((SOP) << 25)
#define SOP_8slots(SOP)             ((SOP) << 26)

enum TACHYUM_SOP_MASK {
    TACHYUM_SOP_MASK_SOP   = SOP_ONLY(0b1111),
};

#if !defined(__clang__)
  #define CBR_TARGET_ALIGN_BITS TACHYUM_optable[T_OP_CBR_ABS].shift
  #define JMP_TARGET_ALIGN_BITS TACHYUM_optable[T_OP_JMP_ABS].shift
  #define JSR_TARGET_ALIGN_BITS TACHYUM_optable[T_OP_JSR_ABS].shift
  #define JMP_REL_MASK_BITS     TACHYUM_optable[T_OP_JMP_REL].shift
  #define JSR_REL_MASK_BITS     TACHYUM_optable[T_OP_JSR_REL].shift

  static const U8 POP_XIMM   = tachyum_itable[INSN_XIMM].pop;  //assumes all XIMM is in one major row
  static const U8 POP_SCC_I  = tachyum_itable[INSN_SEQ].pop;   //assumes all S<CC> is in one major row
  static const U8 POP_JUMP   = tachyum_itable[INSN_JMP].pop;   //will use the fact they all occupy one row
  static const U8 POP_CBR_X  = tachyum_itable[INSN_BOZ_RR].pop;  //Extra CBRs in this major row
  static const U8 POP_CBR_R  = tachyum_itable[INSN_BEQ_RR].pop;
  static const U8 POP_CBR_I  = tachyum_itable[INSN_BEQ_RI].pop;
  static const U8 POP_CBR4_I = tachyum_itable[INSN_BEQ_WI].pop;
#else
  /* Prevent clang to fail on "initializer element is not a compile-time constant" */
  #define CBR_TARGET_ALIGN_BITS 3
  #define JMP_TARGET_ALIGN_BITS 3
  #define JSR_TARGET_ALIGN_BITS 4
  #define JMP_REL_MASK_BITS     12
  #define JSR_REL_MASK_BITS     12

  /* XXX Add static assert that values match the table */

  #define POP_XIMM   (tachyum_itable[INSN_XIMM].pop)  //assumes all XIMM is in one major row
  #define POP_SCC_I  (tachyum_itable[INSN_SEQ].pop)   //assumes all S<CC> is in one major row
  #define POP_JUMP   (tachyum_itable[INSN_JMP].pop)   //will use the fact they all occupy one row
  #define POP_CBR_X  (tachyum_itable[INSN_BOZ_RR].pop)   //Extra CBRs in this major row
  #define POP_CBR_R  (tachyum_itable[INSN_BEQ_RR].pop)
  #define POP_CBR_I  (tachyum_itable[INSN_BEQ_RI].pop)
  #define POP_CBR4_I (tachyum_itable[INSN_BEQ_WI].pop)
#endif

#define CBR_TARGET_ALIGN (1 << CBR_TARGET_ALIGN_BITS)

/* bits in primary+secondary opcodes */
#define P_OPS_BITS  (5+4)
#define TACHYUM_POP_POS (27)

#define N_POPS (1 << P_OPS_BITS)

#define SIZEOF_TAB(x) (int)(sizeof(x)/sizeof(x[0]))

#define TACHYUM_CONSTRUCT_OPCODE(insn) ((((TACHYUM_OPC)tachyum_itable[insn].pop) << TACHYUM_POP_POS) | tachyum_itable[insn].sop)

#define TACHYUM_IS_OP_REG(NUM, PROTO) ((PROTO >> (9 * (NUM))) & 0x100)

// For register operands, the encoding is:
//    +---+------+------+
//    | 1 | type | size |
//    +---+------+------+
//      8  7    5 4    0
// This allows for 8 register types and 32 register sizes

static inline Operand_Reg_Type
TACHYUM_GET_OP_REG_TYPE(int NUM, uint64_t PROTO)
{
    unsigned operand = PROTO >> (9 * NUM);
    return (Operand_Reg_Type)((operand >> 5) & 0x7);
}

static inline Operand_Reg_Size
TACHYUM_GET_OP_REG_SIZE(int NUM, uint64_t PROTO)
{
    unsigned operand = PROTO >> (9 * NUM);
    return (Operand_Reg_Size)(operand & 0x1F);
}

// For immediate operands, the encoding is:
//    +---+------+
//    | 0 | type |
//    +---+------+
//      8  7    0
// This allows for 256 immediate types

static inline Operand_Imm_Type
TACHYUM_GET_OP_IMM_TYPE(int NUM, uint64_t PROTO)
{
    unsigned operand = PROTO >> (9 * NUM);
    return (Operand_Imm_Type)(operand & 0xFF);
}

/*--------------------------------------------*/
/* table used for parsing special registers   */
/*--------------------------------------------*/
#include "tachyum-spr.h"

// XXX - unused
static inline __attribute__((always_inline))
bool is_cbr(OPC_32_t opcode)
{
    // assumes CBRs start with a row of R,R format followed by 4 rows of R,I
    U8 pop = get_F_POP(opcode.word);
    return (POP_CBR_R <= pop && pop <= (POP_CBR4_I+1)) ||
           (pop == POP_CBR_X && get_F_SOP(opcode.word) > 0b0001);
}

static inline __attribute__((always_inline))
bool is_XIMM(OPC_32_t opcode)
{
    U16 ximm_mop_start = POP_XIMM << 4 | 0b0000;
    U16 ximm_mop_end   = POP_XIMM << 4 | 0b1111;
    U16 mop = get_F_MOP(opcode.word);
    return mop >= ximm_mop_start &&
           mop <= ximm_mop_end;
}

static const TACHYUM_itab *l1_lookup[N_POPS];
static const TACHYUM_itab *l2_lookup[N_POPS];
static const TACHYUM_itab *l3_lookup[256];
static bool lookups_ready = false;

static inline const TACHYUM_itab* find_insn(OPC_32_t ximm_opc, OPC_32_t opc);

// XXX - Consider using a new pseudo insn INSN_UNKNOWN or INSN_INVALID
//       instead of INSN_ILLOP for opcodes which don't have a valid encoding
static inline void
tachyum_init_insn_lookups(void)
{
    for (unsigned j = 0; j < N_POPS; j++) {
        l1_lookup[j] = &tachyum_itable[INSN_ILLOP];
        l2_lookup[j] = NULL;
    }
    for (unsigned j = 0; j < 256; j++)
        l3_lookup[j] = &tachyum_itable[INSN_ILLOP];

    for (TACHYUM_OP_type i = (TACHYUM_OP_type) (INSN_NONE + 1); i < INSN_LAST; i = (TACHYUM_OP_type) (i + 1)) {
        int pop_sop;
        if (tachyum_itable[i].op != i)
            printf("BAD placement for %s\n", tachyum_itable[i].iname);

        pop_sop = tachyum_itable[i].pop << 4 | tachyum_itable[i].sop >> 23;

        switch (tachyum_itable[i].sop_mask) {
        case TACHYUM_SOP_MASK_SOP:
            /* we have unique pop+sop slot pointing to a single instruction */
            if (l1_lookup[pop_sop] == &tachyum_itable[INSN_ILLOP])
                l1_lookup[pop_sop] = &tachyum_itable[i];
            break;
        case SOP_4slots(0b11): // for insns taking 4 sop slots
            if (l1_lookup[pop_sop] == &tachyum_itable[INSN_ILLOP]) {
                l1_lookup[pop_sop]     = &tachyum_itable[i];
                l1_lookup[pop_sop + 1] = &tachyum_itable[i];
                l1_lookup[pop_sop + 2] = &tachyum_itable[i];
                l1_lookup[pop_sop + 3] = &tachyum_itable[i];
            }
            break;
        case SOP_8slots(0b1): // for insns taking 8 sop slots
            if (l1_lookup[pop_sop] == &tachyum_itable[INSN_ILLOP]) {
                l1_lookup[pop_sop]     = &tachyum_itable[i];
                l1_lookup[pop_sop + 1] = &tachyum_itable[i];
                l1_lookup[pop_sop + 2] = &tachyum_itable[i];
                l1_lookup[pop_sop + 3] = &tachyum_itable[i];
                l1_lookup[pop_sop + 4] = &tachyum_itable[i];
                l1_lookup[pop_sop + 5] = &tachyum_itable[i];
                l1_lookup[pop_sop + 6] = &tachyum_itable[i];
                l1_lookup[pop_sop + 7] = &tachyum_itable[i];
            }
            break;
        default:
            /* case of escaped instructions: use L3 for ESC/A_1 or save pointer to start linear search into L2 */
            if (l2_lookup[pop_sop] == NULL) {
                if (l1_lookup[pop_sop] != &tachyum_itable[INSN_ILLOP])
                    l2_lookup[pop_sop] = l1_lookup[pop_sop];
                else
                    l2_lookup[pop_sop] = &tachyum_itable[i];
                l1_lookup[pop_sop] = NULL;
            }
            if (pop_sop == 0b000000000)
                l3_lookup[tachyum_itable[i].sop & 0xFF] = &tachyum_itable[i];
        }
    }
    lookups_ready = true;
}

/* ------------------------------ */
/*  find the opcode in the table  */
/* ------------------------------ */
static inline const TACHYUM_itab *
find_insn(OPC_32_t ximm_opc, OPC_32_t opc)
{
    const TACHYUM_itab *insn, *ximm_insn;
    U32 ximm_mop;
    TACHYUM_Prefix ximm_op;

    U32 mop = get_F_MOP(opc.word); // extract major opcode

    if (!lookups_ready) {
        tachyum_init_insn_lookups();
#ifdef TACHYUM_CHECK_ASSERTS
        // now let's validate. construct every op and try to decode it
        bool failed = false;

        for (TACHYUM_OP_type i = (TACHYUM_OP_type) (INSN_NONE + 1); i < INSN_LAST; i = (TACHYUM_OP_type) (i + 1)) {
            OPC_64_t xopc;
            const TACHYUM_itab *found;

            if (tachyum_itable[i].iname[0] == '#')
                continue; // skip fake internal instructions

            xopc.word = TACHYUM_CONSTRUCT_OPCODE(i);
            xopc.ximm_word = TACHYUM_CONSTRUCT_OPCODE(tachyum_itable[i].prefix);
            xopc.word |= ~(0xF8000000 | tachyum_itable[i].sop_mask);
//printf("Checking for %s: prefix %08x, main %08x\n", tachyum_itable[i].iname, xopc.ximm_word, xopc.word);
            found = find_insn(xopc.ximm_opc, xopc.opc);
            if (found != &tachyum_itable[i]) {
                printf("can't properly decode %s got %s\n", tachyum_itable[i].iname, found->iname);
                failed = true;
            }
        }
        if (failed)
            exit(1);
#endif
    }

    // XXX - Fix this ugly hack!
    if (mop == 0b000000000 &&
        (opc.word & 0xF0) != 0x30 &&
        (opc.word & 0xF0) != 0x40 &&
        (opc.word & 0xF0) != 0x50 &&
        (opc.word & 0xF0) != 0x90 &&
        (opc.word & 0xF0) != 0xB0 &&
        (opc.word & 0xF0) != 0xE0)
        return l3_lookup[opc.word & 0xFF];

    insn = l1_lookup[mop];
//printf("l1_lookup: %s\n", insn ? insn->iname : "NULL");

    if (!insn) {
        U32 esc_sop;
        insn = l2_lookup[mop];
//printf("l2_lookup: %s\n", insn ? insn->iname : "NULL");

        esc_sop = get_F_SOP(insn->sop);

        for (; insn->op != INSN_LAST; insn++) {
            if (get_F_SOP(insn->sop) != esc_sop)
                // we left the range of given escape sequence without finding insn
                return &tachyum_itable[INSN_ILLOP];

//printf("Checking %s\n", insn->iname);
            if ((opc.word & insn->sop_mask) == insn->sop)
                /* either matching to a single insn or to a group different by XIMM being used */
                break;
        }
    }

    if (!is_XIMM(ximm_opc) &&
        (insn->prefix == PREFIX_NONE ||
         insn->prefix == PREFIX_XIMM_OPT))
        return insn;

    ximm_mop = get_F_MOP(ximm_opc.word);

    ximm_insn = l1_lookup[ximm_mop];
    ximm_op = ximm_insn ? (TACHYUM_Prefix)ximm_insn->op : PREFIX_NONE;

    for (const TACHYUM_itab *prefix_insn = insn; prefix_insn->op != INSN_LAST; prefix_insn++) {
// XXX - Can stop this loop earlier if we check that we've left the POP+SOP match
//       (that much is guaranteed by the sorting of the itable)
//printf("mop=%x Checking %s against prefix %s\n", ximm_mop, prefix_insn->iname, ximm_insn ? ximm_insn->iname : "NULL");
        if (get_F_POP(opc.word) == prefix_insn->pop &&
            (opc.word & prefix_insn->sop_mask) == prefix_insn->sop &&
            ((prefix_insn->prefix == PREFIX_XIMM_OPT && (ximm_op == PREFIX_NONE || ximm_op == PREFIX_XIMM)) ||
             (prefix_insn->prefix == ximm_op))) {
            insn = prefix_insn;
            break;
        }
    }

//printf("find_insn: %s\n", insn->iname);
    return insn;
}

static inline bool
is_ret(OPC_64_t opcode)
{
    return get_F_SOP(opcode.xopc) == 0b0000;
}

static inline bool
is_jmp(OPC_64_t opcode)
{
    return get_F_POP(opcode.word) == POP_JUMP && tachyum_itable[INSN_JMP].sop == (opcode.word & tachyum_itable[INSN_JMP].sop_mask);
}

static inline bool
is_call(OPC_64_t opcode)
{
    return get_F_POP(opcode.word) == POP_JUMP &&
           (  tachyum_itable[INSN_JSR].sop  == (opcode.word & tachyum_itable[INSN_JSR].sop_mask)
           || tachyum_itable[INSN_JSR8].sop == (opcode.word & tachyum_itable[INSN_JSR8].sop_mask));
}

static inline bool
is_jmp_r(OPC_64_t opcode)
{
    return get_F_SOP(opcode.xopc) == 0b0001 && (opcode.xopc & 0x100000);
}

static inline bool
is_call_r(OPC_64_t opcode)
{
    return get_F_SOP(opcode.xopc) == 0b0001 && !(opcode.xopc & 0x100000);
}

static inline bool
is_nop(OPC_64_t opcode)
{
    return opcode.word == TACHYUM_CONSTRUCT_OPCODE(INSN_NOP);
}

typedef enum __attribute__((packed)) br_type {
    BR_TYPE_NONE,

    BR_TYPE_CBR,
    BR_TYPE_JMP,
    BR_TYPE_JMP_R,
    BR_TYPE_CALL_R,
    BR_TYPE_CALL,
    BR_TYPE_RET,

    /* XXX - are these still used? */
    /* not types extracted from opcodes but used for convenience */
    BR_TYPE_EXCP,

    BR_TYPE_LAST
} br_type_t;

static inline br_type_t
get_br_type(OPC_64_t opcode)
{
    U32 pop = get_F_POP(opcode.xopc);

    // XXX - create define for 0b01111 or 0b10000 POP value
    // XXX - create define for 0b01001 (unconditional indirect branches) POP value
    if (pop < 0b01001 || pop > 0b01111)
        return BR_TYPE_NONE;

    if (pop >= POP_CBR_R)      return BR_TYPE_CBR;
    if (pop == POP_CBR_X && get_F_SOP(opcode.xopc) > 0b0001) return BR_TYPE_CBR;

    if (is_ret(opcode))        return BR_TYPE_RET;
    if (is_jmp(opcode))        return BR_TYPE_JMP;
    if (is_call(opcode))       return BR_TYPE_CALL;
    if (is_call_r(opcode))     return BR_TYPE_CALL_R;
    if (is_jmp_r(opcode))      return BR_TYPE_JMP_R;

    //assert(0); // Should not happen
    return BR_TYPE_NONE;
}

static inline ADDR
get_pcrel1_target(ADDR pc, OPC_64_t xopc, bool uses_ximm)
{
    U64 pcrel_tgt_abs = __get_OP_PCREL1_ABS(xopc.xopc, false);
    I64 pcrel_tgt_rel = __get_OP_PCREL_REL(xopc.xopc, uses_ximm);

    pc &= ~MASK_U64(TGT_ABS_BITS);
    U64 rel = pc - pcrel_tgt_rel;

    return rel | pcrel_tgt_abs;
}

static inline ADDR
get_pcrel2_target(ADDR pc, OPC_64_t xopc, bool uses_ximm)
{
    U64 pcrel_tgt_abs = __get_OP_PCREL2_ABS(xopc.xopc, false);
    I64 pcrel_tgt_rel = __get_OP_PCREL_REL(xopc.xopc, uses_ximm);

    pc &= ~MASK_U64(TGT_ABS_BITS);
    U64 rel = pc - pcrel_tgt_rel;

    return rel | pcrel_tgt_abs;
}

static inline ADDR
get_pcrel4_target(ADDR pc, OPC_64_t xopc, bool uses_ximm)
{
    U64 pcrel_tgt_abs = __get_OP_PCREL4_ABS(xopc.xopc, false);
    I64 pcrel_tgt_rel = __get_OP_PCREL_REL(xopc.xopc, uses_ximm);

    pc &= ~MASK_U64(TGT_ABS_BITS);
    U64 rel = pc - pcrel_tgt_rel;

    return rel | pcrel_tgt_abs;
}

static inline ADDR
get_pcrel8_target(ADDR pc, OPC_64_t xopc, bool uses_ximm)
{
    U64 pcrel_tgt_abs = __get_OP_PCREL8_ABS(xopc.xopc, false);
    I64 pcrel_tgt_rel = __get_OP_PCREL_REL(xopc.xopc, uses_ximm);

    pc &= ~MASK_U64(TGT_ABS_BITS);
    U64 rel = pc - pcrel_tgt_rel;

    return rel | pcrel_tgt_abs;
}

static inline ADDR
get_cbr_target(ADDR pc, OPC_64_t xopc, bool uses_ximm)
{
    U64 cbr_tgt_abs = __get_OP_CBR_ABS(xopc.xopc, false);
    I64 cbr_tgt_rel = __get_OP_CBR_REL(xopc.xopc, uses_ximm);

    U64 rel = (pc & ~MASK_U64(TGT_ABS_BITS)) - cbr_tgt_rel;

    return rel | cbr_tgt_abs;
}

static inline ADDR
get_jsr_target(ADDR pc, OPC_32_t opc)
{
    U64 tgt_abs = __get_OP_JSR_ABS(opc.word, false);
    I64 tgt_rel = __get_OP_JSR_REL(opc.word, false);

    U64 rel = (pc & ~MASK_U64(TGT_ABS_BITS)) - tgt_rel;

    return rel | tgt_abs;
}

static inline ADDR
get_jmp_target(ADDR pc, OPC_32_t opc)
{
    U64 tgt_abs = __get_OP_JMP_ABS(opc.word, false);
    I64 tgt_rel = __get_OP_JMP_REL(opc.word, false);

    U64 rel = (pc & ~MASK_U64(TGT_ABS_BITS)) - tgt_rel;

    return rel | tgt_abs;
}

#ifdef PSEUDO_RELATIVE_PC_RELATIVE
static inline U64
form_pcrel1_target(ADDR pc, U64 val, bool ximm_allowed)
{
    U64 page_mask   = ~(U64)0 << 12;
    U64 pc_page     = pc & page_mask;
    U64 target      = pc + val;
    U64 target_page = target & page_mask;
    U64 pages_delta = pc_page - target_page;

    U64 abs_part = form_OP_PCREL1_ABS(target & ~page_mask, false);
    U64 rel_part = form_OP_PCREL_REL(pages_delta, ximm_allowed);

    return rel_part | abs_part;
}

static inline U64
form_pcrel4_target(ADDR pc, U64 val, bool ximm_allowed)
{
    U64 page_mask   = ~(U64)0 << 12;
    U64 pc_page     = pc & page_mask;
    U64 target      = pc + val;
    U64 target_page = target & page_mask;
    U64 pages_delta = pc_page - target_page;

    U64 abs_part = form_OP_PCREL4_ABS(target & ~page_mask, false);
    U64 rel_part = form_OP_PCREL_REL(pages_delta, ximm_allowed);

    return rel_part | abs_part;
}

static inline U64
form_pcrel8_target(ADDR pc, U64 val, bool ximm_allowed)
{
    U64 page_mask   = ~(U64)0 << 12;
    U64 pc_page     = pc & page_mask;
    U64 target      = pc + val;
    U64 target_page = target & page_mask;
    U64 pages_delta = pc_page - target_page;

    U64 abs_part = form_OP_PCREL8_ABS(target & ~page_mask, false);
    U64 rel_part = form_OP_PCREL_REL(pages_delta, ximm_allowed);

    return rel_part | abs_part;
}
#endif

static inline
U64 get_OP_PCREL1_OFS(U64 opc_raw, bool use_ximm)
{
    OPC_64_t xopc;
    xopc.xopc = opc_raw;
    return get_pcrel1_target(0, xopc, use_ximm);
}

static inline
U64 get_OP_PCREL2_OFS(U64 opc_raw, bool use_ximm)
{
    OPC_64_t xopc;
    xopc.xopc = opc_raw;
    return get_pcrel2_target(0, xopc, use_ximm);
}

static inline
U64 get_OP_PCREL4_OFS(U64 opc_raw, bool use_ximm)
{
    OPC_64_t xopc;
    xopc.xopc = opc_raw;
    return get_pcrel4_target(0, xopc, use_ximm);
}

static inline
U64 get_OP_PCREL8_OFS(U64 opc_raw, bool use_ximm)
{
    OPC_64_t xopc;
    xopc.xopc = opc_raw;
    return get_pcrel8_target(0, xopc, use_ximm);
}

static inline
U64 get_OP_CBR_OFS(U64 opc_raw, bool use_ximm)
{
    OPC_64_t xopc;
    xopc.xopc = opc_raw;
    return get_cbr_target(0, xopc, use_ximm);
}

static inline
U64 get_OP_JMP_OFS(U64 opc_raw, bool use_ximm)
{
    OPC_32_t opc;
    opc.word = opc_raw;
    (void)use_ximm;
    return get_jmp_target(0, opc);
}

static inline
U64 get_OP_JSR_OFS(U64 opc_raw, bool use_ximm)
{
    OPC_32_t opc;
    opc.word = opc_raw;
    (void)use_ximm;
    return get_jsr_target(0, opc);
}

static inline
U64 get_OP_SHL_4(U64 opc_raw, bool use_ximm)
{
    (void)use_ximm;
    return (64 - get_F_IMM6(opc_raw)) & 31;
}

static inline
U64 get_OP_SHL_8(U64 opc_raw, bool use_ximm)
{
    (void)use_ximm;
    return (64 - get_F_IMM6(opc_raw)) & 63;
}

static inline
U64 form_OP_SHL_4(U64 val, bool ximm_allowed)
{
    (void)ximm_allowed;
    return form_F_IMM6(64 - val);
}

static inline
U64 form_OP_SHL_8(U64 val, bool ximm_allowed)
{
    (void)ximm_allowed;
    return form_F_IMM6(64 - val);
}

#define RET_TARGET_ALIGN 16

static inline ADDR
get_ret_target(ADDR call_addr)
{
    ADDR ret_addr = call_addr + RET_TARGET_ALIGN;
    #if RET_TARGET_ALIGN > 4
        ret_addr &= ~(RET_TARGET_ALIGN-1);
    #endif
    return ret_addr;
}

/* returns:
 *  0 - fits in main opcode area,
 *  1 - fits but needs XIMM,
 * -1 - doesn't fit at all
 */
static inline
int check_fit(Operand_Imm_Type op, I64 imm)
{
   I64 __val__ = imm;
   I64 __xval__ = imm;

   I64 m_min = TACHYUM_optable[op].min;
   I64 m_max = TACHYUM_optable[op].max;
   I64 x_min = TACHYUM_optable[op].xmin;
   I64 x_max = TACHYUM_optable[op].xmax;

   if (TACHYUM_optable[op].shift > 0)
        __val__  &=  ~MASK_I64(TACHYUM_optable[op].shift);
   if (TACHYUM_optable[op].xshift > 0)
        __xval__ &=  ~MASK_I64(TACHYUM_optable[op].xshift);

   if (__val__  == imm && __val__ >= m_min && __val__ <= m_max)
        return 0;
   if (__xval__ == imm && __val__ >= x_min && __val__ <= x_max)
        return 1;
   return -1;
}
