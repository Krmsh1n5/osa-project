/* printer.c - the simulated printer. */
#include "printer.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "util.h"

static int open_input(const char *path)
{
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

/* Refuse an old run's numbered outputs, rather than deleting user data. */
int output_dir_fresh(void)
{
    if (output_dir_ready() == -1)
        return -1;
    DIR *dir = opendir(SPOOL_OUTPUT_DIR);
    if (dir == NULL)
        return -1;
    int err = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (entry == NULL) {
            err = errno;
            break;
        }
        const char *name = entry->d_name;
        if (strncmp(name, "job_", 4) != 0)
            continue;
        const char *end = name + 4;
        while (*end >= '0' && *end <= '9')
            end++;
        if (end != name + 4 && strcmp(end, ".txt") == 0) {
            err = EEXIST;
            break;
        }
    }
    if (closedir(dir) == -1 && err == 0)
        err = errno;
    if (err != 0) {
        errno = err;
        return -1;
    }
    return 0;
}

static int write_all(int fd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0) {
            errno = EIO;
            return -1;
        }
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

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

    char tmp_path[sizeof SPOOL_OUTPUT_DIR + 32];
    snprintf(tmp_path, sizeof tmp_path, "%s/.job_%d.XXXXXX", SPOOL_OUTPUT_DIR,
             job->id);
    int out_fd = -1;
    if (output_dir_ready() == 0)
        out_fd = mkstemp(tmp_path);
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

    while ((len = getline(&line, &cap, in)) != -1) {
        unsigned remaining = delay_ms;
        while (remaining > 0) {
            if (hook != NULL && !hook(ctx))
                break;
            unsigned step = remaining > 50 ? 50 : remaining;
            sleep_ms(step);
            remaining -= step;
        }
        if (remaining > 0 || (hook != NULL && !hook(ctx))) {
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
    if (fclose(in) == EOF && result == PRINT_OK) {
        log_progress(label, job->id, " input close error");
        result = PRINT_FAILED;
    }
    if (result == PRINT_OK && hook != NULL && !hook(ctx))
        result = PRINT_ABORTED;

    if (close(out_fd) == -1 && result == PRINT_OK) {
        snprintf(note, sizeof note, " close error: %s", strerror(errno));
        log_progress(label, job->id, note);
        result = PRINT_FAILED;
    }
    if (result == PRINT_OK && link(tmp_path, out_path) == -1) {
        snprintf(note, sizeof note, " cannot publish %s: %s", out_path,
                 strerror(errno));
        log_progress(label, job->id, note);
        result = PRINT_FAILED;
    }
    if (unlink(tmp_path) == -1) {
        snprintf(note, sizeof note, " cannot remove temporary file: %s",
                 strerror(errno));
        log_progress(label, job->id, note);
    }
    return result;
}
