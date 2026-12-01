/*
 * spooler.h - Shared state of the multi-printer server (versions 2 and 3).
 *
 * One mutex protects the job table, the FIFO of waiting jobs, every job
 * state and the shutdown flag. Idle printers sleep on a condition variable
 * (no polling): adding a job signals it, shutting down broadcasts it.
 *
 * Every state change is logged while the mutex is held, so the server log
 * is an exact history. Only that one log line is written under the lock:
 * file copies and per-line delays always happen with the mutex released.
 */
#ifndef SPOOL_SPOOLER_H
#define SPOOL_SPOOLER_H

#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>

#include "jobs.h"
#include "protocol.h"

typedef struct {
    pthread_mutex_t lock;      /* protects everything below            */
    pthread_cond_t work_ready; /* "the waiting list is not empty"      */
    JobTable jobs;             /* every accepted job, until shutdown   */
    JobFifo waiting;           /* jobs no printer has claimed yet      */
    bool shutting_down;

    int qid;                   /* set once before threads start        */
    unsigned delay_ms;
} Spooler;

typedef struct {
    Spooler *spooler;
    char label[2];             /* "A", "B", ...                        */
    pthread_t thread;
} Printer;

int spooler_init(Spooler *sp, int qid, unsigned delay_ms);
void spooler_destroy(Spooler *sp);

/*
 * Start `count` printer threads labelled A, B, ... Returns 0, or an error
 * number (any printer already started is stopped again).
 */
int spooler_start_printers(Spooler *sp, Printer printers[], size_t count);

/*
 * Set the shutdown flag, wake every idle printer and join them all. A copy
 * in progress stops at the next line and its partial output is removed.
 */
void spooler_stop_printers(Spooler *sp, Printer printers[], size_t count);

/* Handle one SUBMIT / STATUS / PING request and reply to its client. */
void spooler_handle_request(Spooler *sp, const SpoolRequest *req);

/*
 * Receive and handle MSG_REQUEST messages until the queue is removed or,
 * when `stop` is not NULL, until *stop becomes non-zero (a signal handler
 * sets it and the interrupted msgrcv() returns EINTR).
 * Returns 0 on a normal stop, -1 on an unexpected queue error.
 */
int spooler_serve(Spooler *sp, volatile sig_atomic_t *stop);

#endif /* SPOOL_SPOOLER_H */
