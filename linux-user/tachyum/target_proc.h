/*
 * Tachyum specific proc functions for linux-user
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef TACHYUM_TARGET_PROC_H
#define TACHYUM_TARGET_PROC_H

static int open_cpuinfo(CPUArchState *cpu_env, int fd)
{
    dprintf(fd, "processor\t: 0\n");
    dprintf(fd, "cpu_hwid\t: 0\n");
    dprintf(fd, "BogoMIPS\t: 100.00\n");
    dprintf(fd, "Features\t:\n");
    dprintf(fd, "CPU architecture: Prodigy v1\n\n");
    return 0;
}
#define HAVE_ARCH_PROC_CPUINFO

#endif /* TACHYUM_TARGET_PROC_H */
