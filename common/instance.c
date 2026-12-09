/* instance.c - one server per directory, using an fcntl() lock. */
#include "instance.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "util.h"

static int lock_fd = -1;

static void report_holder(int fd, const struct flock *wanted)
{
    struct flock holder = *wanted;
    if (fcntl(fd, F_GETLK, &holder) == 0 && holder.l_type != F_UNLCK)
        log_error("a server is already running in this directory (pid %ld)",
                  (long)holder.l_pid);
    else
        log_error("a server is already running in this directory");
}

static bool still_linked(int fd)
{
    struct stat by_fd, by_name;
    return fstat(fd, &by_fd) == 0 && stat(SPOOL_LOCK_FILE, &by_name) == 0 &&
           by_fd.st_dev == by_name.st_dev && by_fd.st_ino == by_name.st_ino;
}

int instance_lock(void)
{
    struct flock fl;
    memset(&fl, 0, sizeof fl);
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;

    for (;;) {
        lock_fd = open(SPOOL_LOCK_FILE, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (lock_fd == -1) {
            log_errno("cannot open %s", SPOOL_LOCK_FILE);
            return -1;
        }
        if (fcntl(lock_fd, F_SETLK, &fl) == -1) {
            if (errno == EACCES || errno == EAGAIN)
                report_holder(lock_fd, &fl);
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
    if (ftruncate(lock_fd, 0) == -1 || write(lock_fd, pid, (size_t)len) != len)
        log_errno("cannot write %s", SPOOL_LOCK_FILE);
    return 0;
}

void instance_unlock(void)
{
    if (lock_fd != -1) {
        unlink(SPOOL_LOCK_FILE);
        close(lock_fd);
        lock_fd = -1;
    }
}
