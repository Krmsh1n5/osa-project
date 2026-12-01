/*
 * util.c - Logging, argument parsing and timing helpers.
 */
#include "util.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_DELAY_MS 1000L
#define MAX_DELAY_MS 60000L

static const char *program = "spooler";

void log_set_program(const char *name)
{
    const char *slash = strrchr(name, '/');
    program = slash ? slash + 1 : name;
}

void log_init(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
}

void log_line(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    flockfile(stdout); /* keep a line from interleaving with another thread */
    vprintf(fmt, ap);
    putchar('\n');
    funlockfile(stdout);
    va_end(ap);
}

static void vlog_error(int err, const char *fmt, va_list ap) SPOOL_PRINTF(2, 0);

static void vlog_error(int err, const char *fmt, va_list ap)
{
    flockfile(stderr);
    fprintf(stderr, "%s: ", program);
    vfprintf(stderr, fmt, ap);
    if (err != 0)
        fprintf(stderr, ": %s", strerror(err));
    fputc('\n', stderr);
    funlockfile(stderr);
}

void log_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog_error(0, fmt, ap);
    va_end(ap);
}

void log_errno(const char *fmt, ...)
{
    int err = errno;
    va_list ap;
    va_start(ap, fmt);
    vlog_error(err, fmt, ap);
    va_end(ap);
}

bool parse_long(const char *text, long min, long max, long *out)
{
    if (text == NULL || *text == '\0')
        return false;

    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno != 0 || *end != '\0' || value < min || value > max)
        return false;
    *out = value;
    return true;
}

void sleep_ms(unsigned ms)
{
    struct timespec ts = {
        .tv_sec = (time_t)(ms / 1000),
        .tv_nsec = (long)(ms % 1000) * 1000000L,
    };
    /* EINTR: a handler ran; return so the caller can check its flags. */
    (void)nanosleep(&ts, NULL);
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s [-d delay_ms]\n"
            "  -d delay_ms  pause before each printed line\n"
            "               (default %ld; use 0 for tests)\n",
            prog, DEFAULT_DELAY_MS);
}

unsigned parse_server_args(int argc, char *argv[])
{
    long delay = DEFAULT_DELAY_MS;
    int opt;

    while ((opt = getopt(argc, argv, "d:h")) != -1) {
        switch (opt) {
        case 'd':
            if (!parse_long(optarg, 0, MAX_DELAY_MS, &delay)) {
                log_error("invalid delay '%s' (0..%ld ms)", optarg,
                          MAX_DELAY_MS);
                exit(EXIT_FAILURE);
            }
            break;
        case 'h':
            usage(argv[0]);
            exit(EXIT_SUCCESS);
        default:
            usage(argv[0]);
            exit(EXIT_FAILURE);
        }
    }
    if (optind != argc) {
        usage(argv[0]);
        exit(EXIT_FAILURE);
    }
    return (unsigned)delay;
}
