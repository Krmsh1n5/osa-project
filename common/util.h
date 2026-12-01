/*
 * util.h - Logging, argument parsing and timing helpers.
 */
#ifndef SPOOL_UTIL_H
#define SPOOL_UTIL_H

#include <stdbool.h>

#if defined(__GNUC__)
#define SPOOL_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define SPOOL_PRINTF(fmt, args)
#endif

/* Make stdout line-buffered, so logs appear at once even when redirected. */
void log_init(void);

/* Print one complete line on stdout; safe to call from several threads. */
void log_line(const char *fmt, ...) SPOOL_PRINTF(1, 2);

/* Print "<prog>: <message>" (plus ": <strerror(errno)>" for log_errno). */
void log_error(const char *fmt, ...) SPOOL_PRINTF(1, 2);
void log_errno(const char *fmt, ...) SPOOL_PRINTF(1, 2);

/* Set the program name used by log_error()/log_errno(). */
void log_set_program(const char *name);

/* Parse a whole decimal string into [min, max]. */
bool parse_long(const char *text, long min, long max, long *out);

/*
 * Sleep for `ms` milliseconds. Returns early if a signal handler runs, so a
 * single-threaded caller can react to a stop request.
 */
void sleep_ms(unsigned ms);

/*
 * Parse the server command line: [-d delay_ms]. The default delay is one
 * second per line (demo); use -d 0 for tests. Exits on invalid usage.
 */
unsigned parse_server_args(int argc, char *argv[]);

#endif /* SPOOL_UTIL_H */
