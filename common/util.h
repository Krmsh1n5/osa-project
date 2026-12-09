/* util.h - logging, number parsing and the server command line. */
#ifndef SPOOL_UTIL_H
#define SPOOL_UTIL_H

#include <stdbool.h>

#if defined(__GNUC__)
#define SPOOL_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define SPOOL_PRINTF(fmt, args)
#endif

/* Make stdout line-buffered. */
void log_init(void);

/* Print one line on stdout. Safe to call from several threads. */
void log_line(const char *fmt, ...) SPOOL_PRINTF(1, 2);

/* Print an error message on stderr, with the errno text for log_errno(). */
void log_error(const char *fmt, ...) SPOOL_PRINTF(1, 2);
void log_errno(const char *fmt, ...) SPOOL_PRINTF(1, 2);

/* Set the program name shown in error messages. */
void log_set_program(const char *name);

/* Parse a whole decimal string that must be between min and max. */
bool parse_long(const char *text, long min, long max, long *out);

/* Sleep for ms milliseconds. Returns early if a signal arrives. */
void sleep_ms(unsigned ms);

/* Read the server option [-d delay_ms]. Exits on wrong usage. */
unsigned parse_server_args(int argc, char *argv[]);

#endif
