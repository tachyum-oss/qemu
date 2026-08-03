#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "qemu/host-utils.h"
#include "accel/tcg/cpu-ldst.h"
#include "tcg/tcg-gvec-desc.h"
#include "exec/helper-proto.h"
#include "math_helper.h"
#include "predicate.h"
/* Shared predicate-producing compare bodies, for the vclass_p family. */
#include "vrf-cmp-pred-body.h"

/* Leaf value-macros shared by >=2 of {integer-arith, floating-point, horizontal}. */
#include "vrf-valuemacros.h"

/*
 * Integer-exclusive leaf value-macros (moved verbatim from vec_helper.c's
 * prelude), the gvec_madd DO_MADD helpers + clear_tail, and the saturating
 * madd helper-function generators they depend on.
 */


#define _E_BIT(no)    (1UL << (no))
#define _E_MASK(bits) (_E_BIT(bits) - 1)

/*
 * Saturation bounds for a BYTES-wide type.  Built out of unsigned shifts so no
 * shift ever runs into a sign bit: the obvious spellings `1L << (8*bytes - 1)`
 * and `-1L << (8*bytes - 1)` are formally UB at bytes == 8.
 */
#define SSAT_MAX(bytes) ((int64_t)_E_MASK(8 * (bytes) - 1))
#define SSAT_MIN(bytes) (-SSAT_MAX(bytes) - 1)
#define USAT_MAX(bytes) (-1UL >> (64 - 8 * (bytes)))

#define SSADD(x,y) ({ \
    typeof(x) smin = SSAT_MIN(sizeof x), smax = SSAT_MAX(sizeof x), res; \
    __builtin_add_overflow(x, y, &res) ? x < 0 ? smin : smax : res; \
})
#define USADD(x,y) ({ \
    typeof(x) umax = USAT_MAX(sizeof x), res; \
    __builtin_add_overflow(x, y, &res) ? umax : res; \
})

#define SUB(x,y)   ((x) - (y))
#define SSSUB(x,y) ({ \
    typeof(x) smin = SSAT_MIN(sizeof x), smax = SSAT_MAX(sizeof x), res; \
    __builtin_sub_overflow(x, y, &res) ? x < 0 ? smin : smax : res; \
})
#define USSUB(x,y) ((x) < (y) ? 0 : (x) - (y))

// ABS, MIN, and MAX are already defined by glib

#define MSUB(a, b, c)   ((a) * (b) - (c))
#define NMADD(a, b, c)   (-((a) * (b)) + (c))

static inline void clear_tail(void *vd, uintptr_t opr_sz, uintptr_t max_sz)
{
    uint64_t *d = vd + opr_sz;
    uintptr_t i;

    for (i = opr_sz; i < max_sz; i += 8) {
        *d++ = 0;
    }
}

#define DO_MADD(NAME, TYPE)                                              \
void HELPER(NAME)(void *vd, void *va, void *vb, void *vc, uint32_t desc) \
{                                                                        \
    intptr_t i, oprsz = simd_oprsz(desc);                                \
    TYPE *d = vd, *a = va, *b = vb, *c = vc;                             \
                                                                         \
    for (i = 0; i < oprsz / sizeof(TYPE); i++) {                         \
        d[i] = a[i] * b[i] + c[i];                                       \
    }                                                                    \
    clear_tail(d, oprsz, simd_maxsz(desc));                              \
}

DO_MADD(gvec_madd_b, int8_t)
DO_MADD(gvec_madd_h, int16_t)
DO_MADD(gvec_madd_w, int32_t)
DO_MADD(gvec_madd_l, int64_t)

#define DO_MSUB(NAME, TYPE)                                              \
void HELPER(NAME)(void *vd, void *va, void *vb, void *vc, uint32_t desc) \
{                                                                        \
    intptr_t i, oprsz = simd_oprsz(desc);                                \
    TYPE *d = vd, *a = va, *b = vb, *c = vc;                             \
                                                                         \
    for (i = 0; i < oprsz / sizeof(TYPE); i++) {                         \
        d[i] = a[i] * b[i] - c[i];                                       \
    }                                                                    \
    clear_tail(d, oprsz, simd_maxsz(desc));                              \
}

DO_MSUB(gvec_msub_b, int8_t)
DO_MSUB(gvec_msub_h, int16_t)
DO_MSUB(gvec_msub_w, int32_t)
DO_MSUB(gvec_msub_l, int64_t)

#define AVG(x,y)   (((x) + (y)) >> 1)
#define AVGC(x,y)  (((x) + (y) + 1) >> 1)

#define ANN(x,y)   ((x) & ~(y))
#define ORC(x,y)   ((x) | ~(y))
#define EQV(x,y)   ((x) ^ ~(y))
#define NOT(x)     (~(x))
#define IDENT(x)   ((x))

#define SIGN(x,y)  ((x) < 0 ? -(y) : (x) > 0 ? (y) : 0)
#define NSIGN(x,y) (-SIGN(x,y))

#define SHL(x,y)   ((y) < 8 * sizeof x ? (x) << (y) : 0)
#define SHR(x,y)   ((y) < 8 * sizeof x ? (x) >> (y) : 0)
#define SAR(x,y)   ((y) < 8 * sizeof x ? (x) >> (y) : (x) < 0 ? -(typeof(x))1 : 0)

#define ROL(x,y,sz) ((x) << ((y) % (sz)) | (x) >> (-(y) & ((sz)-1)))
#define ROL8(x,y)   ROL(x,y,8)
#define ROL16(x,y)  ROL(x,y,16)
#define ROL32(x,y)  ROL(x,y,32)
#define ROL64(x,y)  ROL(x,y,64)

#define ROR(x,y,sz) ((x) >> ((y) % (sz)) | (x) << (-(y) & ((sz)-1)))
#define ROR8(x,y)   ROR(x,y,8)
#define ROR16(x,y)  ROR(x,y,16)
#define ROR32(x,y)  ROR(x,y,32)
#define ROR64(x,y)  ROR(x,y,64)

#define SXB16(x)   ((int16_t)(int8_t)(x))
#define SXB32(x)   ((int32_t)(int8_t)(x))
#define SXB64(x)   ((int64_t)(int8_t)(x))
#define SXH32(x)   ((int32_t)(int16_t)(x))
#define SXH64(x)   ((int64_t)(int16_t)(x))
#define SXW64(x)   ((int64_t)(int32_t)(x))

#define XADDSUB(x, y) { x.p0 + y.p0, x.p1 - y.p1 }
#define XSUBADD(x, y) { x.p0 - y.p0, x.p1 + y.p1 }

#define MMADD_I8(a, b, c, i, j, inner)                         \
   ({                                                          \
       int acc = c;                                            \
                                                               \
       for (unsigned k = 0; k < inner; k++)                    \
           acc += a.u8[i * inner + k] * b.u8[j * inner + k];   \
       acc;                                                    \
   })

#define MMADDS_I8(a, b, c, i, j, inner)                        \
   ({                                                          \
       int acc = c;                                            \
                                                               \
       for (unsigned k = 0; k < inner; k++)                    \
           acc += a.i8[i * inner + k] * b.i8[j * inner + k];   \
       acc;                                                    \
   })

#define MMADDSU_I8(a, b, c, i, j, inner)                       \
   ({                                                          \
       int acc = c;                                            \
                                                               \
       for (unsigned k = 0; k < inner; k++)                    \
           acc += a.i8[i * inner + k] * b.u8[j * inner + k];   \
       acc;                                                    \
   })

#define MMADDUS_I8(a, b, c, i, j, inner)                       \
   ({                                                          \
       int acc = c;                                            \
                                                               \
       for (unsigned k = 0; k < inner; k++)                    \
           acc += a.u8[i * inner + k] * b.i8[j * inner + k];   \
       acc;                                                    \
   })

#define VADDLTM(x, y) ((x) < 0 ? (x) + _E_MASK((y)) : (x))
#define VANDM(x, y) ((x) &  _E_MASK((y)))
#define VANNM(x, y) ((x) & ~_E_MASK((y)))
#define VORM(x, y)  ((x) |  _E_MASK((y)))
#define VORNM(x, y) ((x) | ~_E_MASK((y)))
#define VXORM(x, y) ((x) ^  _E_MASK((y)))
#define VXNRM(x, y) ((x) ^ ~_E_MASK((y)))

// 'a' and 'b' are 128b integers, 'c' is bits count to shift right
// handle 0 shift explicitly because b << 128 is UB (usually b)
#define SHREL128_3OP(a, b, c) (c == 0 ? a : (c >= 128 ? ( (c >= 256) ? 0 : b >> (c - 128) ) : ( (a >> c) | (b << (128 - c)) ) ) )

#define NEG(x)     (-(x))
#define MOV(x)     (x)

/*
 * High half of a same-width multiply, per element signedness.  The sub-64
 * widths compute the full product in the next-wider type and take its top
 * `bits` -- the shift keeps only bits the truncating store would keep, so
 * signed and logical shifts agree.  The 64-bit forms take the high word of
 * the 128-bit product directly.
 */
#define MULH8U(a, b)   (((uint32_t)(a) * (b)) >> 8)
#define MULH16U(a, b)  (((uint32_t)(a) * (b)) >> 16)
#define MULH32U(a, b)  (((uint64_t)(a) * (b)) >> 32)
#define MULH8S(a, b)   (((int32_t)(a) * (b)) >> 8)
#define MULH16S(a, b)  (((int32_t)(a) * (b)) >> 16)
#define MULH32S(a, b)  (((int64_t)(a) * (int64_t)(b)) >> 32)
#define MULH64U(a, b)  ({ uint64_t lo, hi; mulu64(&lo, &hi, (a), (b)); hi; })
#define MULH64S(a, b)  ({ uint64_t lo, hi; muls64(&lo, &hi, (a), (b)); hi; })

#define CLZ8(x)    (clz32(x) - 24)
#define CLZ16(x)   (clz32(x) - 16)
#define CTZ8(x)    (x ? ctz32(x) : 8)
#define CTZ16(x)   (x ? ctz32(x) : 16)
#define PAR8(x)    (ctpop8(x) & 1)
#define PAR16(x)   (ctpop16(x) & 1)
#define PAR32(x)   (ctpop32(x) & 1)
#define PAR64(x)   (ctpop64(x) & 1)

#define SAD_EL(a, shr)  (((a) >> (shr)) & 0xFF)
#define SAD64(a, b)     (SAD_ABS(SAD_EL(a,  0), SAD_EL(b,  0)) + \
                         SAD_ABS(SAD_EL(a,  8), SAD_EL(b,  8)) + \
                         SAD_ABS(SAD_EL(a, 16), SAD_EL(b, 16)) + \
                         SAD_ABS(SAD_EL(a, 24), SAD_EL(b, 24)) + \
                         SAD_ABS(SAD_EL(a, 32), SAD_EL(b, 32)) + \
                         SAD_ABS(SAD_EL(a, 40), SAD_EL(b, 40)) + \
                         SAD_ABS(SAD_EL(a, 48), SAD_EL(b, 48)) + \
                         SAD_ABS(SAD_EL(a, 56), SAD_EL(b, 56)))

#define SADA64(a, b, c) ((SAD64(a, b) + (c)) & 0xFFFFFF)

#define ADDC(a, b, c)   ((a) + (b) + ((c) & 1))

#define ADDCO(a, b, type, shr)  (((type)(a) + (type)(b)) >> (shr))
#define ADDCO8(a, b)        ADDCO(a, b, uint16_t, 8)
#define ADDCO16(a, b)       ADDCO(a, b, uint32_t, 16)
#define ADDCO32(a, b)       ADDCO(a, b, uint64_t, 32)
#define ADDCO64(a, b)       ADDCO(a, b, __uint128_t, 64)

#define ADDCO_X(a, b, c, type, shr) (((type)(a) + (type)(b) + ((c) & 1)) >> (shr))
#define ADDCO_X8(a, b, c)   ADDCO_X(a, b, c, uint16_t, 8)
#define ADDCO_X16(a, b, c)  ADDCO_X(a, b, c, uint32_t, 16)
#define ADDCO_X32(a, b, c)  ADDCO_X(a, b, c, uint64_t, 32)
#define ADDCO_X64(a, b, c)  ADDCO_X(a, b, c, __uint128_t, 64)

#define SUBC(a, b, c)   ((a) + (~(b)) + ((c) & 1))

// Note: bit negation of 8/16 bits is first promoted to 32 bits (= all top bits will be set)
// => cut it back to 8/16 bits otherwise it will mess the computation
#define SUBCO8(a, b)            ADDCO_X(a, (uint8_t)~(b), 1, uint16_t, 8)
#define SUBCO16(a, b)           ADDCO_X(a, (uint16_t)~(b), 1, uint32_t, 16)
#define SUBCO32(a, b)           ADDCO_X(a, ~(b), 1, uint64_t, 32)
#define SUBCO64(a, b)           ADDCO_X(a, ~(b), 1, __uint128_t, 64)

#define SUBCO_X8(a, b, c)           ADDCO_X(a, (uint8_t)~(b), c, uint16_t, 8)
#define SUBCO_X16(a, b, c)          ADDCO_X(a, (uint16_t)~(b), c, uint32_t, 16)
#define SUBCO_X32(a, b, c)          ADDCO_X(a, ~(b), c, uint64_t, 32)
#define SUBCO_X64(a, b, c)          ADDCO_X(a, ~(b), c, __uint128_t, 64)

GEN_MADDS(8,    int16_t);
GEN_MADDS(16,   int32_t);
GEN_MADDS(32,   int64_t);
GEN_MADDS(64, __int128_t);

GEN_MADDU(8,    uint16_t);
GEN_MADDU(16,   uint32_t);
GEN_MADDU(32,   uint64_t);
GEN_MADDU(64, __uint128_t);

#define MULHRSC8(a, b)   ((int8_t) ((( ((int16_t)(a) * (int16_t)(b)) >>  6) + 1) >> 1))
#define MULHRSC16(a, b)  ((int16_t)((( ((int32_t)(a) * (int32_t)(b)) >> 14) + 1) >> 1))

#define MADD52L(a, b, c)  ( (_E_MASK(52) & ((a) * (b))) + (c))
#define MADD52H(a, b, c)  ( (_E_MASK(52) & (((__uint128_t)(a) * (__uint128_t)(b)) >> 52)) + (c))

/*
 * helper-proto.h above already pulled this family's table in decl mode.
 * That include self-cleaned its macros, so no #undef wall is needed here.
 */
#define GEN_VEC_HELPER_DEFINES
#include "vrf-int.h.inc"
