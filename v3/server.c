/*
 * Version 3 - Cancel a waiting job with SIGUSR1.
 *
 * Threads:
 *   main      waits for signals with sigsuspend(); on SIGUSR1 it reads every
 *             pending CANCEL record from the queue and answers each client;
 *   request   receives SUBMIT / STATUS requests (normal request type);
 *   A, B      the two printers of version 2.
 *
 * A standard signal carries no data and pending instances of it merge, so
 * the client first puts its CANCEL record (job id + client pid) in the
 * queue and only then sends SIGUSR1 to say "look at the queue". However
 * many signals merged, the main thread drains the queue until ENOMSG, so
 * every client gets a reply. Neither printer is ever interrupted.
 *
 * Usage: ./server [-d delay_ms]       (Ctrl-C or SIGTERM to stop)
 */
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <unistd.h>

#include "instance.h"
#include "msgq.h"
#include "printer.h"
#include "spooler.h"
#include "util.h"

#define PRINTER_COUNT 2

/* Set by the handlers; read by the main thread only. */
static volatile sig_atomic_t g_cancel_pending = 0;
static volatile sig_atomic_t g_stop = 0;

static void on_sigusr1(int sig)
{
    (void)sig;
    g_cancel_pending = 1; /* the handler's only action */
}

static void on_stop(int sig)
{
    (void)sig;
    g_stop = 1;
}

/* ---------------------------------------------------------- cancellation -- */

/* Decide under the same mutex the printers use (never in the handler). */
static ReplyCode decide_cancel(Spooler *sp, int job_id)
{
    ReplyCode code;

    pthread_mutex_lock(&sp->lock);
    PrintJob *job = jobs_find(&sp->jobs, job_id);
    if (job == NULL) {
        code = REPLY_NOT_FOUND;         /* no state changes        */
    } else {
        switch (job->state) {
        case QUEUED:
            job->state = CANCELLED;     /* no printed copy         */
            code = REPLY_CANCELLED;
            break;
        case CANCELLED:
            code = REPLY_ALREADY_CANCELLED; /* keep it cancelled   */
            break;
        case PRINTING:
        case DONE:
        case FAILED:
        default:
            code = REPLY_TOO_LATE;      /* leave the job unchanged */
            break;
        }
    }
    log_line("CANCEL %d -> %s", job_id, reply_code_name(code));
    pthread_mutex_unlock(&sp->lock);
    return code;
}

/*
 * Read every pending CANCEL record (IPC_NOWAIT until ENOMSG). One wake-up
 * may stand for several merged SIGUSR1 signals, so never read just one.
 * An empty queue (a stray SIGUSR1) needs no action.
 */
static void drain_cancel_requests(Spooler *sp)
{
    SpoolRequest req;
    unsigned handled = 0;

    for (;;) {
        if (msgq_recv_request(sp->qid, &req, MSG_CANCEL, IPC_NOWAIT) == -1) {
            if (errno == EINTR)
                continue;
            if (errno != ENOMSG) /* ENOMSG: the queue is drained */
                log_errno("msgrcv(CANCEL)");
            break;
        }
        if (!msgq_request_valid(&req) || req.op != OP_CANCEL) {
            log_error("ignoring a malformed CANCEL record");
            continue;
        }
        ReplyCode code = decide_cancel(sp, req.job_id);
        msgq_reply(sp->qid, &req, code, req.job_id, 0); /* after unlock */
        handled++;
    }
    log_line("SIGUSR1: %u CANCEL record(s) read", handled);
}

/* ------------------------------------------------------------- threads -- */

static void *request_main(void *arg)
{
    /* SUBMIT and STATUS; returns once main removes the queue (EIDRM). */
    spooler_serve(arg, NULL);

    /* If the queue vanished for another reason (e.g. `ipcrm`), ask main to
     * shut down too. Only main has SIGTERM unblocked (in sigsuspend), so
     * this process-directed signal reaches it; during a normal shutdown
     * main keeps it blocked and it is simply never delivered. */
    kill(getpid(), SIGTERM);
    return NULL;
}

static int install_handler(int sig, void (*handler)(int))
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    return sigaction(sig, &sa, NULL);
}

int main(int argc, char *argv[])
{
    log_set_program("server");
    log_init();
    unsigned delay_ms = parse_server_args(argc, argv);

    /* 1. Before any thread exists, block SIGUSR1 (and the stop signals) and
     *    keep the old mask. Every thread created below inherits the block,
     *    so the signals can only be taken by main, inside sigsuspend(). */
    sigset_t blocked, old_mask;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGUSR1);
    sigaddset(&blocked, SIGINT);
    sigaddset(&blocked, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &blocked, &old_mask) == -1) {
        log_errno("sigprocmask");
        return EXIT_FAILURE;
    }

    /* 2. The handlers only set a volatile sig_atomic_t flag. */
    if (install_handler(SIGUSR1, on_sigusr1) == -1 ||
        install_handler(SIGINT, on_stop) == -1 ||
        install_handler(SIGTERM, on_stop) == -1) {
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
    pthread_t request_thread;
    int err = spooler_init(&sp, qid, delay_ms);
    if (err != 0) {
        errno = err;
        log_errno("cannot initialise the spooler");
        msgq_remove(qid);
        return EXIT_FAILURE;
    }
    err = spooler_start_printers(&sp, printers, PRINTER_COUNT);
    if (err == 0) {
        err = pthread_create(&request_thread, NULL, request_main, &sp);
        if (err != 0)
            spooler_stop_printers(&sp, printers, PRINTER_COUNT);
    }
    if (err != 0) {
        errno = err;
        log_errno("cannot start the server threads");
        msgq_remove(qid);
        spooler_destroy(&sp);
        return EXIT_FAILURE;
    }

    /* 3. Setup is complete. */
    log_line("READY pid=%ld", (long)getpid());

    /* 4. Wait with the old mask minus our signals. Testing the flags and
     *    calling sigsuspend() cannot race: outside sigsuspend() the signals
     *    are blocked, and on return the blocked mask is restored. */
    sigset_t wait_mask = old_mask;
    sigdelset(&wait_mask, SIGUSR1);
    sigdelset(&wait_mask, SIGINT);
    sigdelset(&wait_mask, SIGTERM);

    while (!g_stop) {
        while (!g_cancel_pending && !g_stop)
            sigsuspend(&wait_mask); /* always returns -1/EINTR */

        if (g_cancel_pending) {
            g_cancel_pending = 0;   /* clear first, then read everything */
            drain_cancel_requests(&sp);
        }
    }

    /* Shutdown: removing the queue wakes the request thread (EIDRM). */
    log_line("Shutting down");
    msgq_remove(qid);
    pthread_join(request_thread, NULL);
    spooler_stop_printers(&sp, printers, PRINTER_COUNT); /* joins both */
    spooler_destroy(&sp);
    instance_unlock();
    return EXIT_SUCCESS;
}
