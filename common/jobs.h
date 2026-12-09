/* jobs.h - the job table and the FIFO of waiting jobs. No locking inside. */
#ifndef SPOOL_JOBS_H
#define SPOOL_JOBS_H

#include <stdbool.h>
#include <stddef.h>

#include "protocol.h"

typedef enum {
    QUEUED,
    PRINTING,
    DONE,
    CANCELLED,
    FAILED,
} JobState;

typedef struct {
    int id;
    char path[SPOOL_PATH_MAX];
    JobState state;
} PrintJob;

/* Name of a state, for example "QUEUED". */
const char *job_state_name(JobState state);

/* Every accepted job, kept until the server stops. */
typedef struct {
    PrintJob **items;
    size_t count;
    size_t capacity;
} JobTable;

void jobs_init(JobTable *table);
void jobs_destroy(JobTable *table);

/* Add a QUEUED job with the next id (1, 2, 3, ...). Returns NULL on error. */
PrintJob *jobs_add(JobTable *table, const char *path);

/* Remove the job added last. */
void jobs_drop_last(JobTable *table);

/* Find a job by id. Returns NULL if there is none. */
PrintJob *jobs_find(const JobTable *table, int id);

/* First-in first-out list of the jobs no printer has taken yet. */
typedef struct JobNode JobNode;
typedef struct {
    JobNode *head;
    JobNode *tail;
    size_t length;
} JobFifo;

void fifo_init(JobFifo *fifo);
void fifo_destroy(JobFifo *fifo);
bool fifo_empty(const JobFifo *fifo);

/* Add a job at the end. Returns 0, or -1 if out of memory. */
int fifo_push(JobFifo *fifo, PrintJob *job);

/* Remove and return the oldest job. Returns NULL if the list is empty. */
PrintJob *fifo_pop(JobFifo *fifo);

#endif
