/* shutdown.c - a synchronous signal waiter for v1 and v2. */
#include "shutdown.h"

#include <errno.h>
#include <string.h>

#include "msgq.h"

static void unused_handler(int sig)
{
    (void)sig;
}

int shutdown_prepare(Shutdown *stop)
{
    atomic_init(&stop->requested, false);
    sigemptyset(&stop->signals);
    sigaddset(&stop->signals, SIGINT);
    sigaddset(&stop->signals, SIGTERM);

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = unused_handler;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) == -1 || sigaction(SIGTERM, &sa, NULL) == -1)
        return errno;
    return pthread_sigmask(SIG_BLOCK, &stop->signals, NULL);
}

static void *wait_for_stop(void *arg)
{
    Shutdown *stop = arg;
    int sig;
    (void)sigwait(&stop->signals, &sig);
    atomic_store(&stop->requested, true);
    msgq_remove(stop->qid);
    return NULL;
}

int shutdown_start(Shutdown *stop, int qid)
{
    stop->qid = qid;
    return pthread_create(&stop->thread, NULL, wait_for_stop, stop);
}

bool shutdown_requested(const Shutdown *stop)
{
    return atomic_load(&stop->requested);
}

void shutdown_join(Shutdown *stop)
{
    if (!shutdown_requested(stop))
        pthread_kill(stop->thread, SIGTERM);
    pthread_join(stop->thread, NULL);
}
