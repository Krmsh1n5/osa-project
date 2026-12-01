/*
 * Version 2 - Two printers share the waiting jobs.
 *
 * The main thread receives requests on the System V message queue (the same
 * client as version 1). Two POSIX threads act as printers. Inside the
 * server, a FIFO list holds the jobs no printer has claimed yet.
 *
 * Synchronisation (condition-variable option):
 *   - one mutex protects the FIFO, the job table and every job state;
 *   - an idle printer tests the FIFO in a while loop under the mutex and
 *     waits on the condition variable when it is empty (no polling);
 *   - after each enqueue the request handler signals the condition, and the
 *     woken printer re-checks the list under the same mutex;
 *   - a printer claims a job (QUEUED -> PRINTING) under the mutex, unlocks
 *     before any file I/O or delay, and locks again to mark it DONE.
 *
 * Usage: ./server [-d delay_ms]       (Ctrl-C or SIGTERM to stop)
 */
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "instance.h"
#include "msgq.h"
#include "printer.h"
#include "spooler.h"
#include "util.h"

#define PRINTER_COUNT 2

static volatile sig_atomic_t g_stop = 0;

static void on_stop(int sig)
{
    (void)sig;
    g_stop = 1;
}

static int install_stop_handlers(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* no SA_RESTART: msgrcv() must return EINTR */
    if (sigaction(SIGINT, &sa, NULL) == -1 ||
        sigaction(SIGTERM, &sa, NULL) == -1)
        return -1;
    return 0;
}

/*
 * Start the printers with SIGINT/SIGTERM blocked, so they inherit the block
 * and the signals are always delivered to the main thread, the one waiting
 * in msgrcv(). The main thread's own mask is then restored.
 */
static int start_printers(Spooler *sp, Printer printers[])
{
    sigset_t stop_signals, old;
    sigemptyset(&stop_signals);
    sigaddset(&stop_signals, SIGINT);
    sigaddset(&stop_signals, SIGTERM);

    int err = pthread_sigmask(SIG_BLOCK, &stop_signals, &old);
    if (err == 0) {
        err = spooler_start_printers(sp, printers, PRINTER_COUNT);
        pthread_sigmask(SIG_SETMASK, &old, NULL);
    }
    return err;
}

int main(int argc, char *argv[])
{
    log_set_program("server");
    log_init();
    unsigned delay_ms = parse_server_args(argc, argv);

    if (install_stop_handlers() == -1) {
        log_errno("sigaction");
        return EXIT_FAILURE;
    }
    if (instance_lock() == -1) /* one server per directory */
        return EXIT_FAILURE;
    if (output_dir_ready() == -1) {
        log_errno("cannot create '%s'", SPOOL_OUTPUT_DIR);
        return EXIT_FAILURE;
    }

    bool stale;
    int qid = msgq_create(&stale);
    if (qid == -1) {
        log_errno("cannot create the message queue");
        return EXIT_FAILURE;
    }
    if (stale)
        log_error("removed a message queue left by a previous server");

    Spooler sp;
    Printer printers[PRINTER_COUNT];
    int err = spooler_init(&sp, qid, delay_ms);
    if (err == 0) {
        err = start_printers(&sp, printers);
        if (err != 0)
            spooler_destroy(&sp);
    }
    if (err != 0) {
        errno = err;
        log_errno("cannot start the printers");
        msgq_remove(qid);
        return EXIT_FAILURE;
    }

    log_line("READY pid=%ld", (long)getpid());

    /* Collect requests until Ctrl-C (msgrcv() returns EINTR). If the signal
     * lands just before msgrcv() blocks, a second Ctrl-C ends the server. */
    int rc = spooler_serve(&sp, &g_stop);

    log_line("Shutting down");
    spooler_stop_printers(&sp, printers, PRINTER_COUNT); /* joins both */
    msgq_remove(qid);
    spooler_destroy(&sp);
    instance_unlock();
    return rc == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
