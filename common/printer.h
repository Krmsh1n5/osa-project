/*
 * printer.h - The simulated printer: copy a text file line by line.
 */
#ifndef SPOOL_PRINTER_H
#define SPOOL_PRINTER_H

#include <stdbool.h>

#include "jobs.h"

/*
 * Check that `path` names a regular file the server can open for reading.
 * The file is opened read-only and closed again; it is never modified.
 * Returns 0, or an errno value describing why the request must be rejected.
 */
int input_check(const char *path);

/* Create SPOOL_OUTPUT_DIR if needed. Returns 0, or -1 with errno set. */
int output_dir_ready(void);

/* Called once per line, before the line is written. Return false to abort. */
typedef bool (*PrintHook)(void *ctx);

typedef enum {
    PRINT_OK,      /* every line copied, output closed successfully */
    PRINT_FAILED,  /* I/O error; the partial copy has been removed  */
    PRINT_ABORTED, /* hook asked to stop; partial copy removed      */
} PrintResult;

/*
 * Copy job->path to output/job_<id>.txt, byte for byte, one line at a time,
 * pausing `delay_ms` before each line. Progress lines are logged with the
 * printer `label` ("" for a single printer, "A", "B", ... otherwise).
 *
 * Must be called WITHOUT holding any lock: it performs file I/O and sleeps.
 */
PrintResult print_job(const PrintJob *job, const char *label,
                      unsigned delay_ms, PrintHook hook, void *ctx);

#endif /* SPOOL_PRINTER_H */
