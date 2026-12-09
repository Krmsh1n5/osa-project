/* v3 server: two printers and cancel with SIGUSR1. Usage: ./server [-d delay_ms] */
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

static volatile sig_atomic_t g_cancel_pending = 0;
static volatile sig_atomic_t g_stop = 0;

static void on_sigusr1(int sig)
{
    (void)sig;
    g_cancel_pending = 1;
}

static void on_stop(int sig)
{
    (void)sig;
    g_stop = 1;
}

static ReplyCode decide_cancel(Spooler *sp, int job_id)
{
    ReplyCode code;

    pthread_mutex_lock(&sp->lock);
    PrintJob *job = jobs_find(&sp->jobs, job_id);
    if (job == NULL) {
        code = REPLY_NOT_FOUND;
    } else {
        switch (job->state) {
        case QUEUED:
            job->state = CANCELLED;
            code = REPLY_CANCELLED;
            break;
        case CANCELLED:
            code = REPLY_ALREADY_CANCELLED;
            break;
        case PRINTING:
        case DONE:
        case FAILED:
        default:
            code = REPLY_TOO_LATE;
            break;
        }
    }
    log_line("CANCEL %d -> %s", job_id, reply_code_name(code));
    pthread_mutex_unlock(&sp->lock);
    return code;
}

static void drain_cancel_requests(Spooler *sp)
{
    SpoolRequest req;
    unsigned handled = 0;

    for (;;) {
        if (msgq_recv_request(sp->qid, &req, MSG_CANCEL, IPC_NOWAIT) == -1) {
            if (errno == EINTR)
                continue;
            if (errno != ENOMSG)
                log_errno("msgrcv(CANCEL)");
            break;
        }
        if (!msgq_request_valid(&req) || req.op != OP_CANCEL) {
            log_error("ignoring a malformed CANCEL record");
            continue;
        }
        ReplyCode code = decide_cancel(sp, req.job_id);
        msgq_reply(sp->qid, &req, code, req.job_id, 0);
        handled++;
    }
    log_line("SIGUSR1: %u CANCEL record(s) read", handled);
}

static void *request_main(void *arg)
{
    int rc = spooler_serve(arg);

    kill(getpid(), SIGTERM);
    return rc == 0 ? NULL : arg;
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

    sigset_t blocked, old_mask;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGUSR1);
    sigaddset(&blocked, SIGINT);
    sigaddset(&blocked, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &blocked, &old_mask) == -1) {
        log_errno("sigprocmask");
        return EXIT_FAILURE;
    }

    if (install_handler(SIGUSR1, on_sigusr1) == -1 ||
        install_handler(SIGINT, on_stop) == -1 ||
        install_handler(SIGTERM, on_stop) == -1) {
        log_errno("sigaction");
        return EXIT_FAILURE;
    }

    if (instance_lock() == -1)
        return EXIT_FAILURE;
    if (output_dir_fresh() == -1) {
        if (errno == EEXIST)
            log_error("archive or remove old job files in '%s' before starting", SPOOL_OUTPUT_DIR);
        else
            log_errno("cannot prepare '%s'", SPOOL_OUTPUT_DIR);
        instance_unlock();
        return EXIT_FAILURE;
    }
    bool stale;
    int qid = msgq_create(&stale);
    if (qid == -1) {
        log_errno("cannot create the message queue");
        instance_unlock();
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
        instance_unlock();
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
        instance_unlock();
        return EXIT_FAILURE;
    }

    log_line("READY pid=%ld", (long)getpid());

    sigset_t wait_mask = old_mask;
    sigdelset(&wait_mask, SIGUSR1);
    sigdelset(&wait_mask, SIGINT);
    sigdelset(&wait_mask, SIGTERM);

    while (!g_stop) {
        while (!g_cancel_pending && !g_stop)
            sigsuspend(&wait_mask);

        if (g_cancel_pending) {
            g_cancel_pending = 0;
            drain_cancel_requests(&sp);
        }
    }

    log_line("Shutting down");
    msgq_remove(qid);
    void *request_result;
    pthread_join(request_thread, &request_result);
    spooler_stop_printers(&sp, printers, PRINTER_COUNT);
    spooler_destroy(&sp);
    instance_unlock();
    return request_result == NULL ? EXIT_SUCCESS : EXIT_FAILURE;
}
