/*
 * jobs.h - Job records kept by the server, and the FIFO of waiting jobs.
 *
 * Nothing here locks: in versions 2 and 3 every call must be made while
 * holding the spooler mutex.
 */
#ifndef SPOOL_JOBS_H
#define SPOOL_JOBS_H

#include <stdbool.h>
#include <stddef.h>

#include "protocol.h"

typedef enum {
    QUEUED,    /* accepted, waiting for a printer       */
    PRINTING,  /* claimed by exactly one printer        */
    DONE,      /* copy written and closed successfully  */
    CANCELLED, /* withdrawn while waiting (v3)          */
    FAILED,    /* claimed, but the copy could not finish */
} JobState;

typedef struct {
    int id;
    char path[SPOOL_PATH_MAX];
    JobState state;
} PrintJob;

const char *job_state_name(JobState state);

/*
 * Every job ever accepted, kept until shutdown so STATUS can report it.
 * Each record is allocated on its own, so a PrintJob pointer stays valid
 * while the table grows (a printer uses it outside the lock).
 */
typedef struct {
    PrintJob **items;
    size_t count;
    size_t capacity;
} JobTable;

void jobs_init(JobTable *table);
void jobs_destroy(JobTable *table);

/* Register a new QUEUED job with the next id (1, 2, 3, ...). NULL on error. */
PrintJob *jobs_add(JobTable *table, const char *path);

/* Undo the last jobs_add() (used when the job cannot be queued). */
void jobs_drop_last(JobTable *table);

/* Look a job up by id; NULL if unknown. */
PrintJob *jobs_find(const JobTable *table, int id);

/* First-in, first-out list of jobs that no printer has claimed yet. */
typedef struct JobNode JobNode;

typedef struct {
    JobNode *head;
    JobNode *tail;
    size_t length;
} JobFifo;

void fifo_init(JobFifo *fifo);
void fifo_destroy(JobFifo *fifo);
bool fifo_empty(const JobFifo *fifo);
int fifo_push(JobFifo *fifo, PrintJob *job); /* 0, or -1 if out of memory */
PrintJob *fifo_pop(JobFifo *fifo);           /* oldest job, NULL if empty  */

#endif /* SPOOL_JOBS_H */
