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

#ifndef TARGET_TACHYUM_TIME_H
#define TARGET_TACHYUM_TIME_H

#include "qemu/timer.h"

/*
 * Frequency of the architectural xTIME counter, in Hz.  This is what the
 * timer device runs at and what the FDT advertises as timebase-frequency,
 * so it is also the unit qemu-tachyum has to report from UTIME.
 */
#define TACHYUM_TIME_FREQ 50000000

/*
 * Guest-visible time base, in nanoseconds, counted from the start of the
 * emulation.  Never the host TSC: that ties guest time to the host clock
 * frequency and defeats -icount / record-replay.
 */
int64_t tachyum_time_ns(void);

/* Guest-visible time base in TACHYUM_TIME_FREQ ticks, i.e. the xTIME unit. */
static inline uint64_t tachyum_time_ticks(void)
{
    return muldiv64(tachyum_time_ns(), TACHYUM_TIME_FREQ,
                    NANOSECONDS_PER_SECOND);
}

#endif /* TARGET_TACHYUM_TIME_H */
