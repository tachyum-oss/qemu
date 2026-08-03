/*
 * Tachyum pld/pst test: a predicate save/restore moves exactly the live
 * predicate, at every vector width.
 *
 * pld and pst transfer ctx->pred_size bytes -- 4, 8 or 16, one bit per vector
 * byte -- and the translator picks the access shape from that width, a single
 * i32, i64 or i128 guest access.  Two things can go wrong silently there and
 * nothing else in the suite looks at either: a transfer of the wrong width
 * (bytes past the live predicate written, or live bytes left behind), and a
 * round-trip that does not reproduce the value it saved.
 *
 * So each case stores a known predicate into a buffer pre-filled with a
 * sentinel, checks the sentinel survives from the live width onwards, loads it
 * back into a different predicate register, and reads that one out again.
 *
 * The bits above the live width are deliberately not asserted on the load
 * side: pld writes only the live bytes, so what sits above them is whatever
 * the register held before, and pinning that would pin an implementation
 * detail rather than the architecture.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   pld   pD, [Ra]     PROTO_PRO4
 *   pst   [Ra], pD     PROTO_ROP4
 *   pins  pD, Ra, imm3 PROTO_PRU3  -- write 64-bit word (imm*8)%16 of pD
 *   pxtr  Rd, pA, imm5 PROTO_RPU5  -- read that word back
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* UVCR.VL encodings: 1 = 256b, 2 = 512b, 3 = 1024b. */
#define VL_256  1
#define VL_512  2
#define VL_1024 3

#define STALE 0x5A              /* buffer fill: "pst did not write here" */
#define DIRT  0xA5              /* pre-load predicate fill */

#define BUF_BYTES 64            /* well past the widest 16-byte predicate */

typedef unsigned __int128 u128;

static _Alignas(16) unsigned char buf[BUF_BYTES];

static int failures;
static unsigned checks;

/* Live predicate width in bytes: one bit per vector byte. */
static unsigned pred_bytes(unsigned vl)
{
    return 4u << (vl - 1);
}

static u128 live(u128 v, unsigned vl)
{
    unsigned n = pred_bytes(vl) * 8;

    return n >= 128 ? v : v & ((((u128)1) << n) - 1);
}

/*
 * Save p2 (built register-wide at full width) into buf at UVCR.VL `vl`, load
 * it back into p3, and return p3's low two words.  The narrowed region covers
 * the transfers alone -- compiled code around it assumes the width it was
 * built for.
 */
static void save_restore(unsigned vl, u128 val, uint64_t *lo, uint64_t *hi)
{
    uint64_t vlo = (uint64_t)val, vhi = (uint64_t)(val >> 64);
    uint64_t dirt = 0x0101010101010101ULL * DIRT;
    register uint64_t rlo __asm__("r5");
    register uint64_t rhi __asm__("r6");

    memset(buf, STALE, sizeof buf);

    __asm__ __volatile__(
        "pins p2, %[vlo], 0\n\t"
        "pins p2, %[vhi], 1\n\t"
        "pins p3, %[dirt], 0\n\t"
        "pins p3, %[dirt], 1\n\t"
        "mts  uvcr, %[narrow]\n\t"
        "pst  [%[buf]], p2\n\t"
        "pld  p3, [%[buf]]\n\t"
        "mts  uvcr, %[full]\n\t"
        "pxtr r5, p3, 0\n\t"
        "pxtr r6, p3, 1\n\t"
        : "=&r"(rlo), "=&r"(rhi)
        : [vlo] "r"(vlo), [vhi] "r"(vhi), [dirt] "r"(dirt), [buf] "r"(buf),
          [narrow] "r"((unsigned long)vl), [full] "r"((unsigned long)VL_1024)
        : "p2", "p3", "memory");

    *lo = rlo;
    *hi = rhi;
}

/*
 * peqz/pnez: does the *live* predicate read as all-zero?
 *
 * The result is early-clobber: it lands in r5 before the trailing mts reads
 * %[full], so an input sharing that register would restore UVCR.VL from the
 * result instead -- and VL 0 is reserved, so that faults rather than
 * misbehaving quietly.
 */
#define GEN_ZTEST(name, insn)                                             \
    static uint64_t name(unsigned vl, u128 val)                           \
    {                                                                     \
        uint64_t vlo = (uint64_t)val, vhi = (uint64_t)(val >> 64);        \
        register uint64_t res __asm__("r5");                              \
                                                                          \
        __asm__ __volatile__(                                             \
            "pins  p2, %[vlo], 0\n\t"                                     \
            "pins  p2, %[vhi], 1\n\t"                                     \
            "mts   uvcr, %[narrow]\n\t"                                   \
            #insn " z5, p2\n\t"                                           \
            "mts   uvcr, %[full]\n\t"                                     \
            : "=&r"(res)  /* early-clobber, see below */                  \
            : [vlo] "r"(vlo), [vhi] "r"(vhi),                             \
              [narrow] "r"((unsigned long)vl),                            \
              [full] "r"((unsigned long)VL_1024)                          \
            : "p2");                                                      \
        return res;                                                       \
    }

GEN_ZTEST(peqz, peqz)
GEN_ZTEST(pnez, pnez)

static void check_u64(const char *what, unsigned vl, uint64_t got, uint64_t exp)
{
    checks++;
    if (got != exp) {
        printf("FAIL %-14s VL=%u got 0x%016" PRIx64 " exp 0x%016" PRIx64 "\n",
               what, vl, got, exp);
        failures++;
    }
}

int main(void)
{
    static const u128 vals[] = {
        0,
        ~(u128)0,
        (u128)0xfedcba9876543210ULL << 64 | 0x0123456789abcdefULL,
        /* Live only above 32 bits, so a too-narrow transfer loses it. */
        (u128)0x1111111111111111ULL << 64 | 0x2222222200000000ULL,
        /* Live only in the low 32 bits, so a too-wide one drags in junk. */
        0x00000000deadbeefULL,
    };
    const unsigned vls[] = { VL_256, VL_512, VL_1024 };

    for (unsigned i = 0; i < sizeof vals / sizeof vals[0]; i++) {
        for (unsigned j = 0; j < sizeof vls / sizeof vls[0]; j++) {
            unsigned vl = vls[j];
            unsigned n = pred_bytes(vl);
            u128 want = live(vals[i], vl);
            uint64_t lo, hi;

            save_restore(vl, vals[i], &lo, &hi);

            /* pst wrote the live predicate, and stopped there. */
            if (memcmp(buf, &want, n)) {
                printf("FAIL pst bytes    VL=%u: stored value differs\n", vl);
                failures++;
            }
            checks++;
            for (unsigned k = n; k < BUF_BYTES; k++) {
                if (buf[k] != STALE) {
                    printf("FAIL pst overrun  VL=%u: byte %u written\n", vl, k);
                    failures++;
                    break;
                }
            }
            checks++;

            /* pld read it back; only the live half is the load's business. */
            check_u64("pld lo", vl, lo & (uint64_t)live(~(u128)0, vl),
                      (uint64_t)want);
            if (n == 16) {
                check_u64("pld hi", vl, hi, (uint64_t)(want >> 64));
            }

            check_u64("peqz", vl, peqz(vl, vals[i]), want == 0);
            check_u64("pnez", vl, pnez(vl, vals[i]), want != 0);
        }
    }

    if (failures) {
        printf("FAILED: %d of %u checks\n", failures, checks);
        return 1;
    }
    printf("OK: %u checks\n", checks);
    return 0;
}
