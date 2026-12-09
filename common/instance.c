/* instance.c - one server per directory, using a file lock. */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#else
#define _GNU_SOURCE
#endif
#include "instance.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "util.h"

static int lock_fd = -1;

static void report_holder(int fd)
{
    char text[32];
    ssize_t n = pread(fd, text, sizeof text - 1, 0);
    long pid;
    if (n > 0) {
        text[n] = '\0';
        text[strcspn(text, "\n")] = '\0';
        if (parse_long(text, 1, 2147483647L, &pid)) {
            log_error("a server is already running in this directory (pid %ld)", pid);
            return;
        }
    }
    log_error("a server is already running in this directory");
}

static bool still_linked(int fd)
{
    struct stat by_fd, by_name;
    return fstat(fd, &by_fd) == 0 && stat(SPOOL_LOCK_FILE, &by_name) == 0 &&
           by_fd.st_dev == by_name.st_dev && by_fd.st_ino == by_name.st_ino;
}

static int try_lock(int fd)
{
#ifdef F_OFD_SETLK
    struct flock fl;
    memset(&fl, 0, sizeof fl);
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    return fcntl(fd, F_OFD_SETLK, &fl);
#else
    return flock(fd, LOCK_EX | LOCK_NB);
#endif
}

int instance_lock(void)
{
    for (;;) {
        lock_fd = open(SPOOL_LOCK_FILE, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
        if (lock_fd == -1) {
            log_errno("cannot open %s", SPOOL_LOCK_FILE);
            return -1;
        }
        struct stat st;
        if (fstat(lock_fd, &st) == -1 || !S_ISREG(st.st_mode) || st.st_nlink != 1) {
            log_error("%s must be a regular file with no other hard links", SPOOL_LOCK_FILE);
            close(lock_fd);
            lock_fd = -1;
            return -1;
        }
        if (try_lock(lock_fd) == -1) {
            if (errno == EACCES || errno == EAGAIN)
                report_holder(lock_fd);
            else
                log_errno("cannot lock %s", SPOOL_LOCK_FILE);
            close(lock_fd);
            lock_fd = -1;
            return -1;
        }

        if (still_linked(lock_fd))
            break;
        close(lock_fd);
    }

    char pid[32];
    int len = snprintf(pid, sizeof pid, "%ld\n", (long)getpid());
    if (ftruncate(lock_fd, 0) == -1 || write(lock_fd, pid, (size_t)len) != len) {
        log_errno("cannot write %s", SPOOL_LOCK_FILE);
        instance_unlock();
        return -1;
    }
    return 0;
}

void instance_unlock(void)
{
    if (lock_fd != -1) {
        if (still_linked(lock_fd))
            unlink(SPOOL_LOCK_FILE);
        close(lock_fd);
        lock_fd = -1;
    }
}
