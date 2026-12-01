/*
 * instance.c - At most one server per project directory (fcntl lock).
 */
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

/* Report who holds the lock on `fd` (called after F_SETLK failed). */
static void report_holder(int fd, const struct flock *wanted)
{
    struct flock holder = *wanted;
    if (fcntl(fd, F_GETLK, &holder) == 0 && holder.l_type != F_UNLCK)
        log_error("a server is already running in this directory (pid %ld)",
                  (long)holder.l_pid);
    else
        log_error("a server is already running in this directory");
}

/* True if SPOOL_LOCK_FILE is still the file open on `fd`. */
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
    fl.l_whence = SEEK_SET; /* l_start = l_len = 0: the whole file */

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
        /* A server that was exiting may have unlinked the file between our
         * open() and fcntl(): then we locked an orphan, so start again. */
        if (still_linked(lock_fd))
            break;
        close(lock_fd);
    }

    /* For humans: `cat .spooler.lock` shows the server's pid. */
    char pid[32];
    int len = snprintf(pid, sizeof pid, "%ld\n", (long)getpid());
    if (ftruncate(lock_fd, 0) == -1 || write(lock_fd, pid, (size_t)len) != len)
        log_errno("cannot write %s", SPOOL_LOCK_FILE); /* lock still held */
    return 0;
}

void instance_unlock(void)
{
    if (lock_fd != -1) {
        unlink(SPOOL_LOCK_FILE); /* still locked by us: no other server */
        close(lock_fd);          /* releases the lock */
        lock_fd = -1;
    }
}
