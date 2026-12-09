/* v1 server: one printer. Usage: ./server [-d delay_ms] */
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <unistd.h>

#include "jobs.h"
#include "instance.h"
#include "msgq.h"
#include "printer.h"
#include "protocol.h"
#include "shutdown.h"
#include "util.h"

typedef struct {
    int qid;
    unsigned delay_ms;
    JobTable jobs;
    JobFifo waiting;
    Shutdown stop;
} Server;

static void handle_submit(Server *s, const SpoolRequest *req)
{
    int err = input_check(req->path);
    PrintJob *job = NULL;

    if (err == 0) {
        job = jobs_add(&s->jobs, req->path);
        if (job == NULL) {
            err = errno;
        } else if (fifo_push(&s->waiting, job) == -1) {
            err = ENOMEM;
            jobs_drop_last(&s->jobs);
            job = NULL;
        }
    }

    if (job == NULL) {
        log_line("REJECTED %s: %s", req->path, strerror(err));
        msgq_reply(s->qid, req, REPLY_REJECTED, 0, 0);
        return;
    }
    log_line("ACCEPTED %d %s", job->id, req->path);
    msgq_reply(s->qid, req, REPLY_ACCEPTED, job->id, 0);
}

static void handle_request(Server *s, const SpoolRequest *req)
{
    if (!msgq_request_valid(req)) {
        log_error("ignoring a malformed request");
        return;
    }
    if (req->op == OP_SUBMIT)
        handle_submit(s, req);
    else
        msgq_reply(s->qid, req, REPLY_ERROR, 0, 0);
}

static bool between_lines(void *ctx)
{
    Server *s = ctx;
    SpoolRequest req;

    while (!shutdown_requested(&s->stop) && msgq_recv_request(s->qid, &req, MSG_REQUEST,
                                        IPC_NOWAIT) == 0)
        handle_request(s, &req);
    return !shutdown_requested(&s->stop);
}

static void print_next(Server *s, PrintJob *job)
{
    job->state = PRINTING;
    log_line("PRINTING %d", job->id);

    switch (print_job(job, "", s->delay_ms, between_lines, s)) {
    case PRINT_OK:
        job->state = DONE;
        log_line("DONE %d", job->id);
        break;
    case PRINT_FAILED:
        job->state = FAILED;
        log_line("FAILED %d", job->id);
        break;
    case PRINT_ABORTED:
        log_line("ABORTED %d (server shutting down)", job->id);
        break;
    }
}

static int run(Server *s)
{
    while (!shutdown_requested(&s->stop)) {
        PrintJob *job = fifo_pop(&s->waiting);
        if (job != NULL) {
            print_next(s, job);
            continue;
        }

        SpoolRequest req;
        if (msgq_recv_request(s->qid, &req, MSG_REQUEST, 0) == -1) {
            if (errno == EINTR)
                continue;
            if (errno == EIDRM || errno == EINVAL) {
                if (!shutdown_requested(&s->stop))
                    log_error("message queue removed");
                return 0;
            }
            log_errno("msgrcv");
            return -1;
        }
        handle_request(s, &req);
    }
    return 0;
}

int main(int argc, char *argv[])
{
    log_set_program("server");
    log_init();

    Server s;
    s.delay_ms = parse_server_args(argc, argv);
    jobs_init(&s.jobs);
    fifo_init(&s.waiting);

    int err = shutdown_prepare(&s.stop);
    if (err != 0) {
        errno = err;
        log_errno("cannot block stop signals");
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
    s.qid = msgq_create(&stale);
    if (s.qid == -1) {
        log_errno("cannot create the message queue");
        instance_unlock();
        return EXIT_FAILURE;
    }
    if (stale)
        log_error("removed a message queue left by a previous server");

    err = shutdown_start(&s.stop, s.qid);
    if (err != 0) {
        errno = err;
        log_errno("cannot start signal waiter");
        msgq_remove(s.qid);
        instance_unlock();
        return EXIT_FAILURE;
    }
    log_line("READY pid=%ld", (long)getpid());
    int rc = run(&s);

    log_line("Shutting down");
    if (!fifo_empty(&s.waiting))
        log_line("Discarding %zu waiting job(s)", s.waiting.length);
    shutdown_join(&s.stop);
    fifo_destroy(&s.waiting);
    jobs_destroy(&s.jobs);
    instance_unlock();
    return rc == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
