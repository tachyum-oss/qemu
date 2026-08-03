/*
 * Tachyum user-mode UTIME timebase regression test (issue #349).
 *
 * `mfs Rd, utime` must report the architectural xTIME counter, i.e. a
 * monotonic 50 MHz tick (TACHYUM_TIME_FREQ) counted from the start of
 * emulation -- the same thing qemu-system-tachyum's timer device reports and
 * the same frequency the virt machine advertises to the guest as
 * timebase-frequency.  qemu-tachyum used to return the raw host TSC instead,
 * so the tick rate was whatever the host CPU happened to run at and the
 * absolute value leaked the host's uptime into guest-visible state.
 *
 * The frequency is checked as a ratio against CLOCK_MONOTONIC rather than
 * against a fixed expected delta, so an overloaded host that oversleeps
 * cannot make the test flake: both clocks stretch together.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

/* Architectural xTIME frequency, in Hz -- must match TACHYUM_TIME_FREQ. */
#define UTIME_FREQ 50000000.0

/* Accepted deviation of the measured tick rate from UTIME_FREQ. */
#define FREQ_TOLERANCE 0.5

/* The first read must not be further than this into the emulation. */
#define START_LIMIT_TICKS ((uint64_t)UTIME_FREQ)   /* 1 second */

#define SAMPLE_NS 200000000L                       /* 200 ms */

static inline uint64_t rd_utime(void)
{
    uint64_t v;
    __asm__ __volatile__("mfs %0, utime" : "=r"(v) :: "memory");
    return v;
}

static int64_t host_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

int main(void)
{
    struct timespec nap = { .tv_sec = 0, .tv_nsec = SAMPLE_NS };
    uint64_t t0, t1, prev;
    int64_t h0, h1;
    double elapsed_s, freq;
    int errors = 0;

    /*
     * Emulation-relative, so this is close to zero.  On the host TSC it was a
     * host-uptime-sized number instead.
     */
    t0 = rd_utime();
    h0 = host_ns();
    if (t0 >= START_LIMIT_TICKS) {
        printf("FAIL: utime starts at %" PRIu64 ", expected < %" PRIu64 "\n",
               t0, (uint64_t)START_LIMIT_TICKS);
        errors++;
    }

    /* Monotonic: a back-to-back sequence must never go backwards. */
    prev = t0;
    for (int i = 0; i < 1000; i++) {
        uint64_t now = rd_utime();
        if (now < prev) {
            printf("FAIL: utime went backwards: %" PRIu64 " -> %" PRIu64 "\n",
                   prev, now);
            errors++;
            break;
        }
        prev = now;
    }

    nanosleep(&nap, NULL);

    t1 = rd_utime();
    h1 = host_ns();

    elapsed_s = (double)(h1 - h0) / 1e9;
    freq = (double)(t1 - t0) / elapsed_s;

    if (freq < UTIME_FREQ * (1.0 - FREQ_TOLERANCE) ||
        freq > UTIME_FREQ * (1.0 + FREQ_TOLERANCE)) {
        printf("FAIL: utime ticks at %.3f MHz over %.3f s, expected %.3f MHz\n",
               freq / 1e6, elapsed_s, UTIME_FREQ / 1e6);
        errors++;
    }

    if (errors) {
        printf("test-utime: %d failure(s)\n", errors);
        return 1;
    }

    printf("test-utime: PASS (%.3f MHz)\n", freq / 1e6);
    return 0;
}
