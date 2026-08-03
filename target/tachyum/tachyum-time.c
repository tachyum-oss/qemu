/*
 * Tachyum guest time base.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2 or later, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "qemu/atomic.h"
#include "tachyum-time.h"

#if defined(CONFIG_USER_ONLY)

/*
 * linux-user has neither icount nor a virtual clock, so the best available
 * source is the host monotonic clock.  Rebase it on the first read so that
 * guest time starts near zero the way QEMU_CLOCK_VIRTUAL does in system
 * mode, instead of leaking the host's uptime into guest-visible state.
 */
int64_t tachyum_time_ns(void)
{
    static int64_t base;
    int64_t now = get_clock();
    int64_t start = qatomic_read(&base);

    if (unlikely(start == 0)) {
        start = qatomic_cmpxchg(&base, 0, now);
        if (start == 0) {
            start = now;
        }
    }

    /*
     * Another thread can win the race above with a timestamp taken after our
     * own, which would make the difference negative; clamp rather than let it
     * wrap around in the unsigned tick conversion.
     */
    return now > start ? now - start : 0;
}

#else

int64_t tachyum_time_ns(void)
{
    /*
     * Resolves to the instruction counter under -icount and is replayed by
     * record-replay, so guest time is a deterministic function of the guest
     * instruction stream.
     */
    return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
}

#endif
