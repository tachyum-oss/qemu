/*
 * Tachyum zcl1/zcl2/zcln cache-line zero test (issue #461 item 5).
 *
 * The translator emits the 128-byte zero as guest stores; it used to emit 16
 * MO_64 ones and now emits 8 MO_128 ones.  Widening the chunk must not move
 * anything a guest can see, so this pins:
 *
 *   bytes      exactly 128 bytes starting at Ra are zeroed, neighbours
 *              untouched -- at a cache-line-aligned base and at a base that
 *              is 8- but not 16-aligned (a chunk demanding its natural
 *              128-bit alignment would fault on the latter).
 *
 *   alignment  a base aligned to less than 8 faults, and the faulting
 *              instruction has written nothing -- the check precedes the
 *              first chunk, as it did when the first 64-bit store carried it.
 *
 * Operand syntax (from the binutils opcode PROTO_ tables):
 *   zcl1/zcl2/zcln  Ra    PROTO_Ra
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LINE 128
#define FILL 0xA5

static uint8_t buf[4 * LINE] __attribute__((aligned(LINE)));

static sigjmp_buf fault_jmp;

static void on_fault(int sig)
{
    siglongjmp(fault_jmp, sig);
}

static int failures;

#define ZCL(mnem, addr) \
    asm volatile(mnem " %0" : : "r"(addr) : "memory")

/* Zero LINE bytes at buf + off and check the write is exact. */
static void check_zcl_at(const char *mnem, void (*zcl)(uint8_t *), long off)
{
    memset(buf, FILL, sizeof(buf));
    zcl(buf + LINE + off);

    for (long i = 0; i < (long)sizeof(buf); i++) {
        uint8_t want = (i >= LINE + off && i < 2 * LINE + off) ? 0 : FILL;
        if (buf[i] != want) {
            printf("FAIL: %s at +%ld: buf[%ld] = %02x, want %02x\n",
                   mnem, off, i, buf[i], want);
            failures++;
            return;
        }
    }
}

static void zcl1_at(uint8_t *p) { ZCL("zcl1", p); }
static void zcl2_at(uint8_t *p) { ZCL("zcl2", p); }
static void zcln_at(uint8_t *p) { ZCL("zcln", p); }

static void check_unaligned_faults(void)
{
    int sig;

    memset(buf, FILL, sizeof(buf));
    signal(SIGBUS, on_fault);
    signal(SIGSEGV, on_fault);

    sig = sigsetjmp(fault_jmp, 1);
    if (sig == 0) {
        zcl1_at(buf + LINE + 4);        /* 4-aligned: must fault */
        printf("FAIL: zcl1 at +4 did not fault\n");
        failures++;
        return;
    }

    for (long i = 0; i < (long)sizeof(buf); i++) {
        if (buf[i] != FILL) {
            printf("FAIL: faulting zcl1 wrote buf[%ld] = %02x\n", i, buf[i]);
            failures++;
            return;
        }
    }
}

int main(void)
{
    /* Cache-line-aligned base, and 8-but-not-16-aligned bases. */
    check_zcl_at("zcl1", zcl1_at, 0);
    check_zcl_at("zcl2", zcl2_at, 0);
    check_zcl_at("zcln", zcln_at, 0);
    check_zcl_at("zcl1", zcl1_at, 8);
    check_zcl_at("zcl1", zcl1_at, 24);

    check_unaligned_faults();

    if (failures) {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
