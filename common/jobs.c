/*
 * jobs.c - Job table and FIFO of waiting jobs.
 */
#include "jobs.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

const char *job_state_name(JobState state)
{
    switch (state) {
    case QUEUED:    return "QUEUED";
    case PRINTING:  return "PRINTING";
    case DONE:      return "DONE";
    case CANCELLED: return "CANCELLED";
    case FAILED:    return "FAILED";
    }
    return "UNKNOWN";
}

/* ---------------------------------------------------------------- table -- */

void jobs_init(JobTable *table)
{
    table->items = NULL;
    table->count = 0;
    table->capacity = 0;
}

void jobs_destroy(JobTable *table)
{
    for (size_t i = 0; i < table->count; i++)
        free(table->items[i]);
    free(table->items);
    jobs_init(table);
}

PrintJob *jobs_add(JobTable *table, const char *path)
{
    size_t len = strnlen(path, SPOOL_PATH_MAX);
    if (len == SPOOL_PATH_MAX) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    if (table->count >= (size_t)INT_MAX) {
        errno = EOVERFLOW; /* no positive id left for this run */
        return NULL;
    }

    if (table->count == table->capacity) {
        size_t capacity = table->capacity ? table->capacity * 2 : 16;
        PrintJob **items = realloc(table->items, capacity * sizeof *items);
        if (items == NULL)
            return NULL;
        table->items = items;
        table->capacity = capacity;
    }

    PrintJob *job = malloc(sizeof *job);
    if (job == NULL)
        return NULL;
    job->id = (int)table->count + 1; /* ids are 1, 2, 3, ... */
    memcpy(job->path, path, len + 1);
    job->state = QUEUED;

    table->items[table->count++] = job;
    return job;
}

void jobs_drop_last(JobTable *table)
{
    if (table->count > 0)
        free(table->items[--table->count]);
}

PrintJob *jobs_find(const JobTable *table, int id)
{
    /* Job n is stored at index n - 1. */
    if (id < 1 || (size_t)id > table->count)
        return NULL;
    return table->items[id - 1];
}

/* ----------------------------------------------------------------- fifo -- */

struct JobNode {
    PrintJob *job;
    JobNode *next;
};

void fifo_init(JobFifo *fifo)
{
    fifo->head = NULL;
    fifo->tail = NULL;
    fifo->length = 0;
}

void fifo_destroy(JobFifo *fifo)
{
    while (fifo_pop(fifo) != NULL)
        ;
}

bool fifo_empty(const JobFifo *fifo)
{
    return fifo->head == NULL;
}

int fifo_push(JobFifo *fifo, PrintJob *job)
{
    JobNode *node = malloc(sizeof *node);
    if (node == NULL)
        return -1;
    node->job = job;
    node->next = NULL;

    if (fifo->tail != NULL)
        fifo->tail->next = node;
    else
        fifo->head = node;
    fifo->tail = node;
    fifo->length++;
    return 0;
}

PrintJob *fifo_pop(JobFifo *fifo)
{
    JobNode *node = fifo->head;
    if (node == NULL)
        return NULL;

    fifo->head = node->next;
    if (fifo->head == NULL)
        fifo->tail = NULL;
    fifo->length--;

    PrintJob *job = node->job;
    free(node);
    return job;
}
