/* shutdown.h - wake a blocking System V receive on SIGINT or SIGTERM. */
#ifndef SPOOL_SHUTDOWN_H
#define SPOOL_SHUTDOWN_H

#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>

typedef struct {
    sigset_t signals;
    pthread_t thread;
    atomic_bool requested;
    int qid;
} Shutdown;

/* Block stop signals (and replace an inherited "ignore") before creating any threads. */
int shutdown_prepare(Shutdown *stop);
int shutdown_start(Shutdown *stop, int qid);
bool shutdown_requested(const Shutdown *stop);
/* Also handles the case where the queue was removed externally. */
void shutdown_join(Shutdown *stop);

#endif
