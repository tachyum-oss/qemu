// Instruction opcodes definitions header for Prodigy
#pragma once

#include <stdint.h>
#include <stdbool.h>

// Defines for specific instruction encodings
#define EBREAK    0x00000002
#define KCALL     0x000000d0

typedef uint8_t   U8;
typedef uint16_t  U16;
typedef uint32_t  U32;
typedef int32_t   I32;
typedef uint64_t  U64;
typedef int64_t   I64;

typedef uint32_t TACHYUM_OPC; // data type to hold full opcode

typedef uint64_t ADDR;

#define TARGET_ISA_HAS_MEMJUMPS 1

#define REG_OP(N,VAL,SZ) ((0x100 | (U64)T_OP_R##VAL << 5 | SZ) << 9*(N-1))

#define CONST_OP(N,VAL)  (((uint64_t)T_OP_##VAL) << 9*(N-1))
//#define CONSTR_OP(N,VAL) (((uint64_t)T_OP_##VAL << 2 | Cr) << 9*(N-1))
//#define CONSTX_OP(N,VAL) (((uint64_t)T_OP_##VAL << 2 | Cx) << 9*(N-1))

/* generate a mask value from number of bits */
// Note - naming this "MASK" conflicts with a macro in sim/common/sim-bits.h
#define OPC_MASK(bits) ((1   << (bits)) - 1)
#define MASK_I64(bits) ((1L  << (bits)) - 1)
#define MASK_U64(bits) ((1UL << (bits)) - 1)

typedef union { TACHYUM_OPC      word; } OPC_32_t;

typedef union {
    struct {
      TACHYUM_OPC      word;
      TACHYUM_OPC ximm_word;
    };
    struct {
      OPC_32_t      opc;
      OPC_32_t ximm_opc;
    };
    U64 xopc;
} OPC_64_t;
