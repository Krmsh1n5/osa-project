/*
 * client_ops.c - Client-side commands: submit, status, cancel.
 */
#include "client_ops.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "jobs.h"
#include "msgq.h"
#include "protocol.h"
#include "util.h"

int client_connect(void)
{
    int qid = msgq_open();
    if (qid == -1) {
        if (errno == ENOENT)
            log_error("no server is running in this directory "
                      "(start ./server here first)");
        else
            log_errno("cannot open the message queue");
    }
    return qid;
}

/* A number that identifies this request among the replies for our pid. */
static unsigned next_seq(void)
{
    static unsigned counter;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned)now.tv_nsec ^ ((unsigned)now.tv_sec << 20) ^ ++counter;
}

static void request_init(SpoolRequest *req, long type, SpoolOp op)
{
    memset(req, 0, sizeof *req); /* path is always '\0'-terminated */
    req->mtype = type;
    req->op = (int)op;
    req->client_pid = getpid();
    req->seq = next_seq();
}

/* Wait for the reply that matches `req`. */
static int await_reply(int qid, const SpoolRequest *req, SpoolReply *rep)
{
    if (msgq_recv_reply(qid, rep, req->seq) == -1) {
        if (errno == EIDRM || errno == EINVAL)
            log_error("the server shut down before replying");
        else
            log_errno("msgrcv");
        return -1;
    }
    return 0;
}

/* Send a normal-type request and wait for its reply. */
static int transact(int qid, const SpoolRequest *req, SpoolReply *rep)
{
    if (msgq_send_request(qid, req) == -1) {
        log_errno("msgsnd");
        return -1;
    }
    return await_reply(qid, req, rep);
}

static int unexpected(const SpoolReply *rep)
{
    log_error("unexpected reply from the server (code %d)", rep->code);
    return CLIENT_ERROR;
}

int client_submit(int qid, const char *path)
{
    if (strlen(path) >= SPOOL_PATH_MAX) {
        log_error("path too long (at most %d bytes)", SPOOL_PATH_MAX - 1);
        return CLIENT_ERROR;
    }

    SpoolRequest req;
    SpoolReply rep;
    request_init(&req, MSG_REQUEST, OP_SUBMIT);
    memcpy(req.path, path, strlen(path) + 1);
    if (transact(qid, &req, &rep) == -1)
        return CLIENT_ERROR;

    switch (rep.code) {
    case REPLY_ACCEPTED:
        printf("ACCEPTED %d\n", rep.job_id);
        return CLIENT_OK;
    case REPLY_REJECTED:
        printf("REJECTED\n");
        return CLIENT_NO;
    default:
        return unexpected(&rep);
    }
}

int client_status(int qid, int job_id)
{
    SpoolRequest req;
    SpoolReply rep;
    request_init(&req, MSG_REQUEST, OP_STATUS);
    req.job_id = job_id;
    if (transact(qid, &req, &rep) == -1)
        return CLIENT_ERROR;

    switch (rep.code) {
    case REPLY_STATE:
        printf("%s\n", job_state_name((JobState)rep.state));
        return CLIENT_OK;
    case REPLY_NOT_FOUND:
        printf("NOT_FOUND\n");
        return CLIENT_NO;
    default:
        return unexpected(&rep);
    }
}

/* Ask the server for its pid (normal request type). */
static pid_t server_pid_of(int qid)
{
    SpoolRequest req;
    SpoolReply rep;
    request_init(&req, MSG_REQUEST, OP_PING);
    if (transact(qid, &req, &rep) == -1)
        return -1;
    if (rep.code != REPLY_PONG) {
        unexpected(&rep);
        return -1;
    }
    return rep.server_pid;
}

int client_cancel(int qid, pid_t server_pid, int job_id)
{
    pid_t actual = server_pid_of(qid);
    if (actual == -1)
        return CLIENT_ERROR;
    if (actual != server_pid) {
        log_error("process %ld is not the server of this directory "
                  "(its pid is %ld); no signal sent",
                  (long)server_pid, (long)actual);
        return CLIENT_ERROR;
    }

    /* 1. The message identifies the job and the client... */
    SpoolRequest req;
    SpoolReply rep;
    request_init(&req, MSG_CANCEL, OP_CANCEL);
    req.job_id = job_id;
    if (msgq_send_request(qid, &req) == -1) {
        log_errno("msgsnd");
        return CLIENT_ERROR;
    }

    /* 2. ...the signal only says "look at the queue" (it carries no data). */
    if (kill(server_pid, SIGUSR1) == -1) {
        log_errno("kill(%ld, SIGUSR1)", (long)server_pid);
        return CLIENT_ERROR;
    }

    /* 3. Both succeeded: wait for the reply addressed to this client. */
    if (await_reply(qid, &req, &rep) == -1)
        return CLIENT_ERROR;

    switch (rep.code) {
    case REPLY_CANCELLED:
    case REPLY_TOO_LATE:
    case REPLY_ALREADY_CANCELLED:
    case REPLY_NOT_FOUND:
        printf("%s\n", reply_code_name(rep.code));
        return rep.code == REPLY_CANCELLED ? CLIENT_OK : CLIENT_NO;
    default:
        return unexpected(&rep);
    }
}
