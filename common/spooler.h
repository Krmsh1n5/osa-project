/* spooler.h - shared state of the multi-printer server (v2 and v3). */
#ifndef SPOOL_SPOOLER_H
#define SPOOL_SPOOLER_H

#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>

#include "jobs.h"
#include "protocol.h"

/* One mutex protects everything below it. */
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t work_ready;
    JobTable jobs;
    JobFifo waiting;
    bool shutting_down;

    int qid;
    unsigned delay_ms;
} Spooler;

typedef struct {
    Spooler *spooler;
    char label[2];
    pthread_t thread;
} Printer;

int spooler_init(Spooler *sp, int qid, unsigned delay_ms);
void spooler_destroy(Spooler *sp);

/* Start count printer threads named A, B, ... Returns 0 or an error number. */
int spooler_start_printers(Spooler *sp, Printer printers[], size_t count);

/* Wake the printers, wait for them to stop and join them. */
void spooler_stop_printers(Spooler *sp, Printer printers[], size_t count);

/* Handle one SUBMIT, STATUS or PING request and answer the client. */
void spooler_handle_request(Spooler *sp, const SpoolRequest *req);

/*
 * Receive and handle requests until the queue is removed or *stop is set.
 * Returns 0 on a normal stop, -1 on a queue error.
 */
int spooler_serve(Spooler *sp, volatile sig_atomic_t *stop);

#endif
