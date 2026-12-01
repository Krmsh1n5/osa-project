/*
 * printer.c - The simulated printer: copy a text file line by line.
 */
#include "printer.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "util.h"

/* Open `path` for reading; fail unless it is a regular file. */
static int open_input(const char *path)
{
    /* O_NONBLOCK: opening a FIFO must not hang the server. */
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd == -1)
        return -1;

    struct stat st;
    if (fstat(fd, &st) == -1) {
        int err = errno;
        close(fd);
        errno = err;
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        close(fd);
        errno = S_ISDIR(st.st_mode) ? EISDIR : EINVAL;
        return -1;
    }

    /* Regular file: switch back to ordinary blocking reads. */
    int flags = fcntl(fd, F_GETFL);
    if (flags == -1 || fcntl(fd, F_SETFL, flags & ~O_NONBLOCK) == -1) {
        int err = errno;
        close(fd);
        errno = err;
        return -1;
    }
    return fd;
}

int input_check(const char *path)
{
    if (path[0] == '\0')
        return ENOENT;

    int fd = open_input(path);
    if (fd == -1)
        return errno;
    close(fd);
    return 0;
}

int output_dir_ready(void)
{
    if (mkdir(SPOOL_OUTPUT_DIR, 0755) == 0)
        return 0;
    if (errno != EEXIST)
        return -1;

    struct stat st;
    if (stat(SPOOL_OUTPUT_DIR, &st) == -1)
        return -1;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    return 0;
}

/* write() until every byte is out (short writes are legal). */
static int write_all(int fd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

/* "A: " for a labelled printer, "" for the single printer of version 1. */
static void log_progress(const char *label, int job_id, const char *what)
{
    if (label[0] != '\0')
        log_line("%s: %s (job %d)", label, what, job_id);
    else
        log_line("%s", what);
}

PrintResult print_job(const PrintJob *job, const char *label,
                      unsigned delay_ms, PrintHook hook, void *ctx)
{
    char out_path[sizeof SPOOL_OUTPUT_DIR + 32];
    char note[SPOOL_PATH_MAX + 128];
    snprintf(out_path, sizeof out_path, "%s/job_%d.txt", SPOOL_OUTPUT_DIR,
             job->id);

    int in_fd = open_input(job->path);
    if (in_fd == -1) {
        snprintf(note, sizeof note, " cannot open %s: %s", job->path,
                 strerror(errno));
        log_progress(label, job->id, note);
        return PRINT_FAILED;
    }
    FILE *in = fdopen(in_fd, "r");
    if (in == NULL) {
        snprintf(note, sizeof note, " cannot read input: %s", strerror(errno));
        log_progress(label, job->id, note);
        close(in_fd);
        return PRINT_FAILED;
    }

    int out_fd = -1;
    if (output_dir_ready() == 0)
        out_fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out_fd == -1) {
        snprintf(note, sizeof note, " cannot create %s: %s", out_path,
                 strerror(errno));
        log_progress(label, job->id, note);
        fclose(in);
        return PRINT_FAILED;
    }

    PrintResult result = PRINT_OK;
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    unsigned long lineno = 0;

    /* getline() keeps the '\n' and reports the exact length, so every byte
     * (including a last line without '\n', or '\0' bytes) is preserved. */
    while ((len = getline(&line, &cap, in)) != -1) {
        if (delay_ms > 0)
            sleep_ms(delay_ms);
        if (hook != NULL && !hook(ctx)) {
            result = PRINT_ABORTED;
            break;
        }
        if (write_all(out_fd, line, (size_t)len) == -1) {
            snprintf(note, sizeof note, " write error: %s", strerror(errno));
            log_progress(label, job->id, note);
            result = PRINT_FAILED;
            break;
        }
        snprintf(note, sizeof note, " Copied line %lu", ++lineno);
        log_progress(label, job->id, note);
    }
    if (result == PRINT_OK && ferror(in)) {
        log_progress(label, job->id, " read error");
        result = PRINT_FAILED;
    }
    free(line);
    fclose(in);

    /* The job is DONE only once the copy is closed successfully. */
    if (close(out_fd) == -1 && result == PRINT_OK) {
        snprintf(note, sizeof note, " close error: %s", strerror(errno));
        log_progress(label, job->id, note);
        result = PRINT_FAILED;
    }
    if (result != PRINT_OK)
        unlink(out_path); /* never leave a half-printed document behind */
    return result;
}
