/*
 * msgq.c - System V message queue helpers (msgget / msgsnd / msgrcv / msgctl).
 */
#include "msgq.h"

#include <errno.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <unistd.h>

#include "util.h"

static key_t spool_key(void)
{
    /* Same directory + same version => same key for server and clients. */
    return ftok(".", SPOOL_PROJ_ID);
}

int msgq_create(bool *stale)
{
    key_t key = spool_key();
    if (key == -1)
        return -1;

    *stale = false;
    int qid = msgget(key, IPC_CREAT | IPC_EXCL | 0600);
    if (qid == -1 && errno == EEXIST) {
        /* Left over from a server that did not shut down cleanly. */
        int old = msgget(key, 0);
        if (old == -1 || msgctl(old, IPC_RMID, NULL) == -1)
            return -1;
        *stale = true;
        qid = msgget(key, IPC_CREAT | IPC_EXCL | 0600);
    }
    return qid;
}

int msgq_open(void)
{
    key_t key = spool_key();
    if (key == -1)
        return -1;
    return msgget(key, 0);
}

int msgq_remove(int qid)
{
    return msgctl(qid, IPC_RMID, NULL);
}

int msgq_send_request(int qid, const SpoolRequest *req)
{
    int rc;
    do {
        rc = msgsnd(qid, req, SPOOL_REQUEST_SIZE, 0);
    } while (rc == -1 && errno == EINTR);
    return rc;
}

int msgq_send_reply(int qid, const SpoolReply *rep)
{
    int rc;
    do {
        rc = msgsnd(qid, rep, SPOOL_REPLY_SIZE, IPC_NOWAIT);
    } while (rc == -1 && errno == EINTR);
    return rc;
}

void msgq_reply(int qid, const SpoolRequest *req, ReplyCode code, int job_id,
                int state)
{
    SpoolReply rep;
    memset(&rep, 0, sizeof rep); /* no uninitialised padding on the wire */
    rep.mtype = spool_reply_type(req->client_pid);
    rep.code = (int)code;
    rep.seq = req->seq;
    rep.job_id = job_id;
    rep.state = state;
    rep.server_pid = getpid();
    if (msgq_send_reply(qid, &rep) == -1)
        log_errno("cannot reply to client %ld", (long)req->client_pid);
}

const char *reply_code_name(int code)
{
    switch (code) {
    case REPLY_ACCEPTED:          return "ACCEPTED";
    case REPLY_REJECTED:          return "REJECTED";
    case REPLY_STATE:             return "STATE";
    case REPLY_CANCELLED:         return "CANCELLED";
    case REPLY_TOO_LATE:          return "TOO_LATE";
    case REPLY_ALREADY_CANCELLED: return "ALREADY_CANCELLED";
    case REPLY_NOT_FOUND:         return "NOT_FOUND";
    case REPLY_PONG:              return "PONG";
    case REPLY_ERROR:             return "ERROR";
    }
    return "UNKNOWN";
}

bool msgq_request_valid(const SpoolRequest *req)
{
    return req->client_pid > 0 &&
           memchr(req->path, '\0', sizeof req->path) != NULL;
}

int msgq_recv_request(int qid, SpoolRequest *req, long type, int flags)
{
    for (;;) {
        /* MSG_NOERROR: an oversized foreign message is truncated (and then
         * dropped below) instead of failing with E2BIG forever. */
        ssize_t n = msgrcv(qid, req, SPOOL_REQUEST_SIZE, type,
                           flags | MSG_NOERROR);
        if (n == -1)
            return -1;
        if ((size_t)n == SPOOL_REQUEST_SIZE)
            return 0;
        /* Wrong size: not one of our requests, drop it. */
    }
}

int msgq_recv_reply(int qid, SpoolReply *rep, unsigned seq)
{
    long type = spool_reply_type(getpid());

    for (;;) {
        ssize_t n = msgrcv(qid, rep, SPOOL_REPLY_SIZE, type, MSG_NOERROR);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if ((size_t)n == SPOOL_REPLY_SIZE && rep->seq == seq)
            return 0;
        /* Stale or malformed reply: drop it and keep waiting. */
    }
}
