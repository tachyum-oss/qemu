#ifndef TARGET_TACHYUM_PREDICATE_H
#define TARGET_TACHYUM_PREDICATE_H

#include "cpu.h"

// Predicate values
typedef enum {
    PRED_p0 = 0,
    PRED_p1,
    PRED_p2,
    PRED_p3,
    PRED_p4,
    PRED_p5,
    PRED_p6,
    PRED_p7,
    PRED_m0 = 8,
    PRED_m1,
    PRED_m2,
    PRED_m3,
    PRED_m4,
    PRED_m5,
    PRED_m6,
    PRED_m7,
    PRED_mask = 7,
    PRED_merge = 8,
} PRED_mode_t;

/**
 * Returns true if given predicate register number turns on merging mode
 * @param pred Predicate register number
 */
static inline bool is_merge_mode(uint32_t pred) { return pred >= PRED_m1; }

/**
 * Returns true if element gived by index i should be calculated according to the value
 * of the predicated register. Or if m0 register is used and we are handling the first element
 * @param pred Predicate register number
 * @param mask Value in predicate register
 * @param i Index of the element in the vector register
 * @param size Size of the element
 */
static inline bool is_elem_selected(uint32_t pred, PRED_T mask, int i, uint32_t size)
{
    return pred == PRED_p0 ||
          (pred == PRED_m0 && i == 0) ||
          (pred != PRED_m0 && (mask & ((PRED_T)1 << i * (size / 8))));
}


/**
 * Clamp a predicate mask to the runtime vector width. The mask is byte-granular
 * (one bit per byte), so bits at positions >= env->vec_size describe lanes that
 * do not exist at the current width.
 *
 * Those bits are not hypothetical: a predicate register keeps whatever it held
 * before, so a mask computed at VLEN 1024 and then used after the guest narrows
 * UVCR.VL still has its high bits set -- and a producer run at the narrow width
 * only rewrites the low ones.  A hand-built predicate (e.g. a GPR->predicate
 * move) can set them outright.  Any loop bounded by the mask rather than by the
 * lane count must therefore clamp, or it reads/writes guest memory past the
 * vector.
 */
static inline PRED_T clamp_pred_to_vec_size(PRED_T mask, uint32_t vec_size)
{
    if (vec_size < VLEN) {
        mask &= (((PRED_T)1 << vec_size) - 1);
    }
    return mask;
}

/**
 * Number of sz-bit lanes at the *runtime* vector width.
 *
 * Every loop over a vector register's elements wants this and not the
 * compile-time VRF_SZ##sz, which counts the elements of a VLEN_BITS (1024-bit)
 * register -- the storage maximum, not the architectural width.  At UVCR.VL < 3
 * the two differ by 2x or 4x and the lanes in between do not exist: gdbsim,
 * which compiles one executor per VL, cannot reach them at all, so a vector op
 * must leave them exactly as it found them.
 *
 * This binds both halves of an op.  Writing past the width commits results into
 * lanes the guest cannot address at the current VL, which become visible as
 * soon as it widens UVCR.VL again -- nothing clears the tail on a width change.
 * *Reading* past it is just as wrong for the lane-crossing ops: a shuffle, zip
 * or compress that indexes from the compile-time size permutes the wrong
 * elements, so its live lanes come out wrong, not merely its tail.
 *
 * Bounding a loop by this also subsumes clamp_pred_to_vec_size(): the predicate
 * bit for lane i sits at bit i * (sz / 8), so i < VEC_LANES() keeps every bit
 * tested below env->vec_size, and the stale high bits of a mask built at a
 * wider VL are never reached.
 */
#define VEC_LANES(env, sz) ((env)->vec_size / ((sz) / 8))

/*
 * Same count for generators whose "size" parameter is a vector-register *field*
 * name (u8/u16/.../u8p/...) rather than a bit width -- the element size comes
 * from the field itself, which also gets the paired (u<n>p) views right without
 * a second set of size constants.
 */
#define VEC_LANES_F(env, field) \
    ((env)->vec_size / sizeof((env)->temp1_vfpr.field[0]))

/**
 * Zero-fill rule for a *masked store*: does an inactive lane get 0 written to
 * its memory location?
 *
 * A masked store has three predication modes, not two:
 *   p1..p7  zeroing  -- inactive lanes are written with 0
 *   m1..m7  merging  -- inactive lanes are left alone
 *   m0      single   -- element 0 is stored and *nothing else is touched*
 *
 * m0 is the trap: it is neither merging nor zeroing, and is_merge_mode(m0) is
 * false, so the natural "else if (!is_merge_mode(pred)) store 0" arm zeroes
 * every lane but the first -- at scattered addresses, for vsctr.  Use this
 * predicate instead of a bare !is_merge_mode() wherever the "inactive" arm
 * writes *guest memory*.
 *
 * m0-on-a-store being a truly scalar store is settled ISA, not an inference
 * from what the two simulators happen to agree on: issue #406 was opened to
 * adjudicate the one case where they differ (vstd) and came back this way.  It
 * holds for every store in the family -- vst, vste, vsts, vstd, vsctr, mst --
 * including the ones whose zeroing mode has a defined tail.
 *
 * Ops whose inactive arm writes a *register* (vgthr, vld, ...) must NOT use
 * this: there m0 does zero the remaining destination lanes, which is likewise
 * what both simulators do.
 *
 * @param pred Predicate register number
 */
static inline bool store_zeroes_inactive(uint32_t pred)
{
    return pred != PRED_m0 && !is_merge_mode(pred);
}

/**
 * @brief Check the least significant bit for the given predicate
 *
 * @param mask The mask value
 * @param i The index of the predicate
 * @param size The size of the predicate
 * @return true if the LSB in the selected predicate is set
 */
static inline bool check_LSB(PRED_T mask, int i, uint32_t size)
{
    return mask & ((PRED_T)1 << i * (size / 8));
}

/*
 * Element-bit view of a predicate mask, as 64-bit words.
 *
 * predr[] is byte-granular: an element of `step` bytes is active when the bit
 * at its *first* byte is set, and the other step-1 bits of its group are
 * ignored.  The natural way to walk that -- `for (; mask; mask >>= step, i++)`
 * -- costs one shift of the whole PRED_T per element, and PRED_T is 128 bits
 * wide at VLEN 1024.  It dominated the masked-store profile: a single `shrd`
 * was 16.8% of helper_vst_l_merge's self time, with two more at 5.2% and 4.4%.
 *
 * Reducing the mask to 64-bit words once, with the ignored bits cleared, turns
 * lane iteration into ctz per active lane and the active-span computation into
 * ctz/clz.  Bit position b in this view is both the element's first byte and
 * its byte offset from the base of the vector, so b/step is the element index.
 */
#define PRED_WORDS ((PLEN_BITS + 63) / 64)

/*
 * Code that walks the words rather than the lanes relies on the words covering
 * the register exactly -- no partial last word, and every element group whole
 * inside one word (step divides 64).  Both hold for every PLEN_BITS the PRED_T
 * typedef above accepts; this is here so a future width cannot quietly break
 * the loop bounds.
 */
QEMU_BUILD_BUG_ON(PRED_WORDS * 64 != PLEN_BITS);

/* Bit at the first byte of each step-byte element group. */
static inline uint64_t pred_elem_selector(unsigned step)
{
    switch (step) {
    case 1:  return ~UINT64_C(0);
    case 2:  return UINT64_C(0x5555555555555555);
    case 4:  return UINT64_C(0x1111111111111111);
    case 8:  return UINT64_C(0x0101010101010101);
    default: g_assert_not_reached();
    }
}

/* Every bit, element selector or not -- for masks whose ignored bits matter. */
static inline void pred_raw_words(PRED_T mask, uint64_t w[PRED_WORDS])
{
    for (unsigned k = 0; k < PRED_WORDS; k++) {
        /* The shift is dead code when PRED_T is 64 bits (PRED_WORDS == 1). */
        w[k] = (uint64_t)(PRED_WORDS == 1 ? mask : mask >> (k * 64));
    }
}

static inline void pred_to_words(PRED_T mask, unsigned step,
                                 uint64_t w[PRED_WORDS])
{
    uint64_t sel = pred_elem_selector(step);

    pred_raw_words(mask, w);
    for (unsigned k = 0; k < PRED_WORDS; k++) {
        w[k] &= sel;
    }
}

/* The inverse: reassemble a predicate register value from its words. */
static inline PRED_T pred_from_words(const uint64_t w[PRED_WORDS])
{
    PRED_T p = w[0];

    for (unsigned k = 1; k < PRED_WORDS; k++) {
        p |= (PRED_T)w[k] << (k * 64);
    }
    return p;
}

/*
 * Byte span covered by the active lanes: from the first to the last, inclusive
 * of the inactive lanes between them.  Returns the length in bytes (0 when no
 * lane is active) and stores the offset of the first active lane in *offset.
 */
static inline uint64_t pred_active_span(const uint64_t w[PRED_WORDS],
                                        unsigned step, uint64_t *offset)
{
    int first = -1, last = -1;

    for (unsigned k = 0; k < PRED_WORDS; k++) {
        if (w[k]) {
            if (first < 0) {
                first = k * 64 + ctz64(w[k]);
            }
            last = k * 64 + 63 - clz64(w[k]);
        }
    }
    if (first < 0) {
        *offset = 0;
        return 0;
    }
    *offset = first;
    return (uint64_t)(last - first) + step;
}

/*
 * How many lanes are active.  For a *compacting* op (vldd/vstd) this is what
 * the active lanes pack down to, so it is the length of the contiguous run the
 * op touches -- the compacted equivalent of pred_active_span() above.
 */
static inline unsigned pred_active_count(const uint64_t w[PRED_WORDS])
{
    unsigned n = 0;

    for (unsigned k = 0; k < PRED_WORDS; k++) {
        n += ctpop64(w[k]);
    }
    return n;
}

/*
 * Iterate the active lanes of a pred_to_words() view, in increasing order,
 * binding `var` to each element index.  One ctz and one clear-lowest-bit per
 * active lane, and nothing at all for the inactive ones.
 */
#define PRED_FOREACH_ACTIVE(w, step, var)                                     \
    for (unsigned pfa_k = 0; pfa_k < PRED_WORDS; pfa_k++)                     \
        for (uint64_t pfa_b = (w)[pfa_k], var;                                \
             pfa_b && (var = (pfa_k * 64 + ctz64(pfa_b)) / (step), 1);        \
             pfa_b &= pfa_b - 1)

/* Is the lane at element index i active, in a pred_to_words() view? */
static inline bool pred_word_test(const uint64_t w[PRED_WORDS], unsigned step,
                                  unsigned i)
{
    unsigned bit = i * step;

    return (w[bit / 64] >> (bit % 64)) & 1;
}

#endif /* TARGET_TACHYUM_PREDICATE_H */
