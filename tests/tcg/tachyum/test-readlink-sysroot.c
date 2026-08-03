/*
 * readlinkat(2) against a -L sysroot.
 *
 * A sysroot cannot contain the kernel's virtual filesystems, so it carries
 * passthrough symlinks instead -- the ones we ship have tmp -> /tmp,
 * proc -> /proc and dev -> /dev.  Every syscall that follows the final
 * component reaches the same host file through either path, so readlink() is
 * the one that has to choose, and choosing the sysroot's copy hands the guest
 * a link that points at itself: glibc's realpath() then reads "/tmp", is told
 * "/tmp", and starts over until it gives up with ELOOP.
 *
 * So readlink answers a *passthrough* link from the host -- and nothing else,
 * because for every other path the sysroot outranks the host, exactly as it
 * does in every other syscall.  Both halves are checked here: dropping the
 * special case breaks the first, and widening it to "exists in both" (which is
 * what we used to do) breaks the second.
 *
 * Run with -L pointing at a sysroot the Makefile builds; see issue #386.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>

static int fails;

/* Every link in the scratch sysroot points here; /tmp is always a host dir. */
#define TARGET "/tmp"

static void expect_link(const char *what, const char *p, const char *want)
{
    char buf[PATH_MAX];
    ssize_t n = readlink(p, buf, sizeof(buf) - 1);

    if (n < 0) {
        printf("FAIL %s: readlink(\"%s\") failed with %s, expected \"%s\"\n",
               what, p, strerror(errno), want);
        fails++;
        return;
    }
    buf[n] = '\0';
    if (strcmp(buf, want) != 0) {
        printf("FAIL %s: readlink(\"%s\") = \"%s\", expected \"%s\"\n",
               what, p, buf, want);
        fails++;
    }
}

static void expect_not_a_link(const char *what, const char *p)
{
    char buf[PATH_MAX];
    ssize_t n = readlink(p, buf, sizeof(buf) - 1);

    if (n >= 0) {
        buf[n] = '\0';
        printf("FAIL %s: readlink(\"%s\") = \"%s\", expected EINVAL -- the "
               "sysroot's passthrough link was answered instead of the host\n",
               what, p, buf);
        fails++;
    } else if (errno != EINVAL) {
        printf("FAIL %s: readlink(\"%s\") failed with %s, expected EINVAL\n",
               what, p, strerror(errno));
        fails++;
    }
}

int main(void)
{
    char out[PATH_MAX];

    /*
     * The sysroot has tmp -> /tmp, which maps back onto itself.  Answering it
     * from the host reports /tmp as what it is there: a directory.
     */
    expect_not_a_link("passthrough link", "/tmp");

    /*
     * proc -> /tmp exists in the sysroot *and* on the host, but is not
     * self-referential, so the sysroot keeps precedence.  Reporting the host's
     * /proc (a directory, so EINVAL) is the bug this pins.
     */
    expect_link("present in both", "/proc", TARGET);

    /* Present only in the sysroot: nothing to choose between. */
    expect_link("sysroot only", "/sysroot-only", TARGET);

    /* What the passthrough handling exists to keep working. */
    if (!realpath("/tmp", out)) {
        printf("FAIL realpath(\"/tmp\"): %s%s\n", strerror(errno),
               errno == ELOOP ? " -- the passthrough link points at itself"
                              : "");
        fails++;
    }

    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("readlink sysroot precedence: OK\n");
    return 0;
}
