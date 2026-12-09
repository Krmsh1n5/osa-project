/* printer.h - the simulated printer. It copies a text file line by line. */
#ifndef SPOOL_PRINTER_H
#define SPOOL_PRINTER_H

#include <stdbool.h>

#include "jobs.h"

/*
 * Check that path is a regular file that can be read.
 * Returns 0, or an errno value that tells why it cannot be printed.
 */
int input_check(const char *path);

/* Create the output directory if needed. Returns 0, or -1 on error. */
int output_dir_ready(void);

/* Prepare a new run; refuse existing numbered output files (EEXIST). */
int output_dir_fresh(void);

/* Called during delays, before writes and before publishing. False aborts. */
typedef bool (*PrintHook)(void *ctx);

typedef enum {
    PRINT_OK,
    PRINT_FAILED,
    PRINT_ABORTED,
} PrintResult;

/*
 * Copy the job file to output/job_<id>.txt one line at a time, waiting
 * delay_ms before each line. The label names the printer in the log.
 * Publish only a complete, closed copy, without replacing an existing file.
 * Remove the temporary copy on failure or abort. Call it without a lock.
 */
PrintResult print_job(const PrintJob *job, const char *label,
                      unsigned delay_ms, PrintHook hook, void *ctx);

#endif
