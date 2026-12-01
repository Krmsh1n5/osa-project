/*
 * spooler.c - Printer threads and request handling shared by versions 2 and 3.
 */
#include "spooler.h"

#include <errno.h>
#include <string.h>

#include "msgq.h"
#include "printer.h"
#include "util.h"

int spooler_init(Spooler *sp, int qid, unsigned delay_ms)
{
    int err = pthread_mutex_init(&sp->lock, NULL);
    if (err != 0)
        return err;
    err = pthread_cond_init(&sp->work_ready, NULL);
    if (err != 0) {
        pthread_mutex_destroy(&sp->lock);
        return err;
    }
    jobs_init(&sp->jobs);
    fifo_init(&sp->waiting);
    sp->shutting_down = false;
    sp->qid = qid;
    sp->delay_ms = delay_ms;
    return 0;
}

void spooler_destroy(Spooler *sp)
{
    fifo_destroy(&sp->waiting);
    jobs_destroy(&sp->jobs);
    pthread_cond_destroy(&sp->work_ready);
    pthread_mutex_destroy(&sp->lock);
}

/* ------------------------------------------------------------ printers -- */

/* PrintHook: checked before every line; stop early when shutting down. */
static bool keep_printing(void *ctx)
{
    Spooler *sp = ctx;
    pthread_mutex_lock(&sp->lock);
    bool keep = !sp->shutting_down;
    pthread_mutex_unlock(&sp->lock);
    return keep;
}

static void *printer_main(void *arg)
{
    Printer *self = arg;
    Spooler *sp = self->spooler;

    for (;;) {
        pthread_mutex_lock(&sp->lock);

        /* Idle: block (no polling) until a job is queued or we shut down.
         * `while`, not `if`: after any wake-up the list is tested again,
         * because the other printer may have claimed the job first. */
        while (fifo_empty(&sp->waiting) && !sp->shutting_down)
            pthread_cond_wait(&sp->work_ready, &sp->lock);

        if (sp->shutting_down) {
            pthread_mutex_unlock(&sp->lock);
            break;
        }

        /* Claim the oldest waiting job under the lock: exactly one printer
         * can move it from QUEUED to PRINTING. */
        PrintJob *job = fifo_pop(&sp->waiting);
        if (job->state != QUEUED) {
            /* Version 3: a job cancelled while waiting stays in the FIFO
             * until a printer reaches it; skip it, create no file. */
            log_line("%s: SKIPPED %d (%s)", self->label, job->id,
                     job_state_name(job->state));
            pthread_mutex_unlock(&sp->lock);
            continue;
        }
        job->state = PRINTING;
        log_line("%s: PRINTING %d", self->label, job->id);
        pthread_mutex_unlock(&sp->lock);

        /* Print outside the lock: file I/O and delays never block the
         * other printer, the request handler or a cancellation. The job's
         * id and path never change after creation, so reading them here
         * without the lock is safe. */
        PrintResult result = print_job(job, self->label, sp->delay_ms,
                                       keep_printing, sp);

        pthread_mutex_lock(&sp->lock);
        switch (result) {
        case PRINT_OK:
            job->state = DONE; /* only after a successful copy and close */
            log_line("%s: DONE %d", self->label, job->id);
            break;
        case PRINT_FAILED:
            job->state = FAILED;
            log_line("%s: FAILED %d", self->label, job->id);
            break;
        case PRINT_ABORTED:
            log_line("%s: ABORTED %d (server shutting down)", self->label,
                     job->id);
            break;
        }
        pthread_mutex_unlock(&sp->lock);
    }
    return NULL;
}

int spooler_start_printers(Spooler *sp, Printer printers[], size_t count)
{
    for (size_t i = 0; i < count; i++) {
        printers[i].spooler = sp;
        printers[i].label[0] = (char)('A' + i);
        printers[i].label[1] = '\0';

        int err = pthread_create(&printers[i].thread, NULL, printer_main,
                                 &printers[i]);
        if (err != 0) {
            spooler_stop_printers(sp, printers, i);
            return err;
        }
    }
    return 0;
}

void spooler_stop_printers(Spooler *sp, Printer printers[], size_t count)
{
    pthread_mutex_lock(&sp->lock);
    sp->shutting_down = true;
    size_t discarded = 0;
    while (!fifo_empty(&sp->waiting)) {
        PrintJob *job = fifo_pop(&sp->waiting);
        if (job->state == QUEUED)
            discarded++;
    }
    if (discarded > 0)
        log_line("Discarding %zu waiting job(s)", discarded);
    /* Broadcast, not signal: every idle printer must see the flag. */
    pthread_cond_broadcast(&sp->work_ready);
    pthread_mutex_unlock(&sp->lock);

    for (size_t i = 0; i < count; i++)
        pthread_join(printers[i].thread, NULL);
}

/* ------------------------------------------------------------ requests -- */

static void handle_submit(Spooler *sp, const SpoolRequest *req)
{
    /* Open the file read-only to validate it; it is never modified. */
    int err = input_check(req->path);

    if (err == 0) {
        pthread_mutex_lock(&sp->lock);
        PrintJob *job = jobs_add(&sp->jobs, req->path);
        if (job == NULL) {
            err = errno;
        } else if (fifo_push(&sp->waiting, job) == -1) {
            err = ENOMEM;
            jobs_drop_last(&sp->jobs); /* no id is handed out */
            job = NULL;
        }
        if (job != NULL) {
            int id = job->id;
            log_line("ACCEPTED %d %s", id, req->path);
            /* One new entry: wake one idle printer, if any is waiting. */
            pthread_cond_signal(&sp->work_ready);
            pthread_mutex_unlock(&sp->lock);
            msgq_reply(sp->qid, req, REPLY_ACCEPTED, id, 0);
            return;
        }
        pthread_mutex_unlock(&sp->lock);
    }

    log_line("REJECTED %s: %s", req->path, strerror(err));
    msgq_reply(sp->qid, req, REPLY_REJECTED, 0, 0);
}

static void handle_status(Spooler *sp, const SpoolRequest *req)
{
    pthread_mutex_lock(&sp->lock);
    const PrintJob *job = jobs_find(&sp->jobs, req->job_id);
    int state = job != NULL ? (int)job->state : -1;
    pthread_mutex_unlock(&sp->lock);

    if (state < 0)
        msgq_reply(sp->qid, req, REPLY_NOT_FOUND, req->job_id, 0);
    else
        msgq_reply(sp->qid, req, REPLY_STATE, req->job_id, state);
}

void spooler_handle_request(Spooler *sp, const SpoolRequest *req)
{
    if (!msgq_request_valid(req)) {
        log_error("ignoring a malformed request");
        return;
    }

    switch (req->op) {
    case OP_SUBMIT:
        handle_submit(sp, req);
        break;
    case OP_STATUS:
        handle_status(sp, req);
        break;
    case OP_PING:
        msgq_reply(sp->qid, req, REPLY_PONG, 0, 0);
        break;
    default:
        /* CANCEL must use the dedicated MSG_CANCEL type (version 3). */
        msgq_reply(sp->qid, req, REPLY_ERROR, 0, 0);
        break;
    }
}

int spooler_serve(Spooler *sp, volatile sig_atomic_t *stop)
{
    SpoolRequest req;

    while (stop == NULL || !*stop) {
        if (msgq_recv_request(sp->qid, &req, MSG_REQUEST, 0) == -1) {
            if (errno == EINTR)
                continue; /* a signal arrived: re-check *stop */
            if (errno == EIDRM || errno == EINVAL)
                return 0; /* queue removed: the server is shutting down */
            log_errno("msgrcv");
            return -1;
        }
        spooler_handle_request(sp, &req);
    }
    return 0;
}
