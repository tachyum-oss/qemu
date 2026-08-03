/*
 * Tachyum predicate-producing compare bodies, shared by the integer and FP
 * compare families (vrf_cmp_int_helper.c, vrf_cmp_fp_helper.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TARGET_TACHYUM_VRF_CMP_PRED_BODY_H
#define TARGET_TACHYUM_VRF_CMP_PRED_BODY_H

#include "predicate.h"

/*
 * Shared bodies for the predicate-producing compares, integer and FP alike.
 *
 * The result is assembled 64 bits at a time.  A predicate is byte-granular, so
 * an element of `step` bytes owns `step` consecutive bits; step divides 64, so
 * no element straddles a word and the shift that places one is a 64-bit shift
 * by less than 64.  The obvious `p |= ... << i * step` instead shifts the whole
 * PRED_T, which is 128 bits wide at VLEN 1024 -- a multi-instruction sequence
 * per lane, and ~26% of the helper's self time (issue #426).
 *
 * Predication mode is picked at translate time, so no arm tests it per lane:
 *   _p_p0     every lane compares; never reads a predicate register
 *   _p_zero   pN, or m0; unselected lanes -> 0
 *   _p_merge  mN (N>=1); unselected lanes keep the destination's own bits
 * m0 reaches _p_zero because is_merge_mode(m0) is false, and is handled once up
 * front rather than by a per-lane test.  p0 must not reach _p_zero: that arm
 * reads predr[pred & PRED_mask], which for p0 would be predicate register 0's
 * contents rather than "all lanes" -- GEN_VF_*OP_PRED guarantees it.
 *
 * CMP is the comparison expression for element i.  The zero/merge arms
 * evaluate it only for selected lanes, matching what the FP twins need.
 *
 * ENTER and RAISE are hooks for the FP users, whose comparisons run softfloat
 * and can raise an enabled exception the integer ones cannot (issue #433).
 * ENTER runs before any comparison, RAISE after the last one -- and, load
 * bearing, *before* the single store below.  An FP exception is a fault, so an
 * op that raises must leave the destination predicate as it was; because these
 * bodies accumulate into w[] and publish once at the end, putting the raise
 * ahead of that store is all it takes, with none of the snapshot-and-restore
 * the arithmetic helpers need (fp-check.h).
 *
 * Integer callers use the unsuffixed macros, which pass no-ops, so nothing
 * about them changes.  The FP hooks themselves live in vrf_cmp_fp_helper.c --
 * this header is shared with the integer compares and stays FP-agnostic.
 */
#define PRED_CMP_NO_HOOK() ((void)0)

/*
 * A predicate holds one bit per vector *byte*, so the lanes that exist at the
 * current UVCR.VL occupy exactly the low env->vec_size bits and the rest of the
 * register describes lanes that are not there.  These compares must therefore
 * stop at the runtime width like every other vector op (issue #459) -- and,
 * as with a vector register, leave the bits above it exactly as they were:
 * widening UVCR.VL later exposes them, and nothing clears them on the way.
 *
 * PRED_CMP_NBITS() is how many of word k's 64 bits are in width (0 once the
 * word is entirely past it), and PRED_CMP_TAIL() picks the out-of-width bits
 * of a word back out of the destination's old value.  The shift is guarded
 * because a shift by 64 is undefined.
 */
#define PRED_CMP_NBITS(env, k)               \
    ((env)->vec_size <= (k) * 64 ? 0         \
     : (env)->vec_size - (k) * 64 >= 64 ? 64 \
     : (env)->vec_size - (k) * 64)
#define PRED_CMP_TAIL(word, nb) \
    ((nb) >= 64 ? (uint64_t)0 : ((word) & (~(uint64_t)0 << (nb))))

#define PRED_CMP_BODY_P0(sz, CMP)                                             \
    PRED_CMP_BODY_P0_H(sz, CMP, PRED_CMP_NO_HOOK, PRED_CMP_NO_HOOK)
#define PRED_CMP_BODY_ZERO(sz, CMP)                                           \
    PRED_CMP_BODY_ZERO_H(sz, CMP, PRED_CMP_NO_HOOK, PRED_CMP_NO_HOOK)
#define PRED_CMP_BODY_MERGE(sz, CMP)                                          \
    PRED_CMP_BODY_MERGE_H(sz, CMP, PRED_CMP_NO_HOOK, PRED_CMP_NO_HOOK)

#define PRED_CMP_BODY_P0_H(sz, CMP, ENTER, RAISE)                             \
    {                                                                         \
        const unsigned step = (sz) / 8;                                       \
        const uint64_t lo = (uint64_t)0xff >> (8 - step);                     \
        const unsigned lanes = VEC_LANES(env, sz);                            \
        uint64_t w[PRED_WORDS];                                               \
        unsigned i = 0;                                                       \
        ENTER();                                                              \
                                                                              \
        pred_raw_words(env->predr[dst & PRED_mask], w);                       \
        for (unsigned k = 0; k < PRED_WORDS && i < lanes; k++) {              \
            uint64_t acc = 0;                                                 \
            unsigned b;                                                       \
            for (b = 0; b < 64 && i < lanes; b += step, i++)                  \
                if (CMP)                                                      \
                    acc |= lo << b;                                           \
            w[k] = acc | PRED_CMP_TAIL(w[k], b);                              \
        }                                                                     \
        RAISE();                                                              \
        env->predr[dst & PRED_mask] = pred_from_words(w);                     \
    }

#define PRED_CMP_BODY_ZERO_H(sz, CMP, ENTER, RAISE)                           \
    {                                                                         \
        const unsigned step = (sz) / 8;                                       \
        const unsigned lanes = VEC_LANES(env, sz);                            \
        const uint64_t lo = (uint64_t)0xff >> (8 - step);                     \
        uint64_t sel[PRED_WORDS], w[PRED_WORDS];                              \
        unsigned i = 0;                                                       \
        ENTER();                                                              \
                                                                              \
        pred_raw_words(env->predr[dst & PRED_mask], w);                       \
        if (pred == PRED_m0) {                                                \
            /* element 0 only; every other in-width lane zeroes */            \
            for (unsigned k = 0; k < PRED_WORDS; k++) {                       \
                const unsigned nb = PRED_CMP_NBITS(env, k);                   \
                if (nb == 0)                                                  \
                    continue;                                                 \
                w[k] = PRED_CMP_TAIL(w[k], nb);                               \
            }                                                                 \
            if (CMP)                                                          \
                w[0] |= lo;                                                   \
        } else {                                                              \
            pred_to_words(env->predr[pred & PRED_mask], step, sel);           \
            for (unsigned k = 0; k < PRED_WORDS && i < lanes; k++) {          \
                uint64_t acc = 0;                                             \
                unsigned b;                                                   \
                for (b = 0; b < 64 && i < lanes; b += step, i++)              \
                    if (((sel[k] >> b) & 1) && (CMP))                         \
                        acc |= lo << b;                                       \
                w[k] = acc | PRED_CMP_TAIL(w[k], b);                          \
            }                                                                 \
        }                                                                     \
        RAISE();                                                              \
        env->predr[dst & PRED_mask] = pred_from_words(w);                     \
    }

#define PRED_CMP_BODY_MERGE_H(sz, CMP, ENTER, RAISE)                           \
    {                                                                          \
        const unsigned step = (sz) / 8;                                        \
        const unsigned lanes = VEC_LANES(env, sz);                             \
        const uint64_t lo = (uint64_t)0xff >> (8 - step);                      \
        uint64_t sel[PRED_WORDS], pd[PRED_WORDS], w[PRED_WORDS];               \
        unsigned i = 0;                                                        \
        ENTER();                                                               \
                                                                               \
        pred_to_words(env->predr[pred & PRED_mask], step, sel);                \
        pred_raw_words(env->predr[dst & PRED_mask], pd);                       \
        memcpy(w, pd, sizeof(w));                                              \
        for (unsigned k = 0; k < PRED_WORDS && i < lanes; k++) {               \
            uint64_t acc = 0;                                                  \
            unsigned b;                                                        \
            for (b = 0; b < 64 && i < lanes; b += step, i++) {                 \
                if ((sel[k] >> b) & 1) {                                       \
                    if (CMP)                                                   \
                        acc |= lo << b;                                        \
                } else {                                                       \
                    acc |= pd[k] & (lo << b);                                  \
                }                                                              \
            }                                                                  \
            w[k] = acc | PRED_CMP_TAIL(pd[k], b);                              \
        }                                                                      \
        RAISE();                                                               \
        env->predr[dst & PRED_mask] = pred_from_words(w);                      \
    }

#endif /* TARGET_TACHYUM_VRF_CMP_PRED_BODY_H */
