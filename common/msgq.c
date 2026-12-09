/* msgq.c - helpers for the System V message queue. */
#include "msgq.h"

#include <errno.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <time.h>
#include <unistd.h>

#include "util.h"

static key_t spool_key(void)
{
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

#define CLIENT_TIMEOUT_MS 5000
#define CLIENT_RETRY_MS 5

static long long monotonic_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == -1)
        return -1;
    return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int before_deadline(long long deadline)
{
    long long now = monotonic_ms();
    if (now == -1)
        return -1;
    if (now >= deadline) {
        errno = ETIMEDOUT;
        return -1;
    }
    return 0;
}

int msgq_send_request(int qid, const SpoolRequest *req)
{
    long long start = monotonic_ms();
    if (start == -1)
        return -1;
    long long deadline = start + CLIENT_TIMEOUT_MS;
    do {
        if (msgsnd(qid, req, SPOOL_REQUEST_SIZE, IPC_NOWAIT) == 0)
            return 0;
        if (errno != EAGAIN && errno != EINTR)
            return -1;
        sleep_ms(CLIENT_RETRY_MS);
    } while (before_deadline(deadline) == 0);
    return -1;
}

#define REPLY_RETRY_MS 5
#define REPLY_RETRY_MAX 400

int msgq_send_reply(int qid, const SpoolReply *rep)
{
    int retries = 0;

    for (;;) {
        if (msgsnd(qid, rep, SPOOL_REPLY_SIZE, IPC_NOWAIT) == 0)
            return 0;
        if (errno == EINTR)
            continue;
        if (errno != EAGAIN || ++retries > REPLY_RETRY_MAX)
            return -1;
        sleep_ms(REPLY_RETRY_MS);
    }
}

void msgq_reply(int qid, const SpoolRequest *req, ReplyCode code, int job_id,
                int state)
{
    SpoolReply rep;
    memset(&rep, 0, sizeof rep);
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
    struct { long mtype; unsigned char body[SPOOL_REQUEST_SIZE + 1]; } raw;
    for (;;) {
        ssize_t n = msgrcv(qid, &raw, sizeof raw.body, type,
                           flags | MSG_NOERROR);
        if (n == -1)
            return -1;
        if ((size_t)n == SPOOL_REQUEST_SIZE) {
            req->mtype = raw.mtype;
            memcpy((char *)req + sizeof(long), raw.body, SPOOL_REQUEST_SIZE);
            return 0;
        }
    }
}

int msgq_recv_reply(int qid, SpoolReply *rep, unsigned seq)
{
    long type = spool_reply_type(getpid());
    long long start = monotonic_ms();
    if (start == -1)
        return -1;
    long long deadline = start + CLIENT_TIMEOUT_MS;
    struct { long mtype; unsigned char body[SPOOL_REPLY_SIZE + 1]; } raw;

    do {
        ssize_t n = msgrcv(qid, &raw, sizeof raw.body, type,
                           IPC_NOWAIT | MSG_NOERROR);
        if (n == -1) {
            if (errno != ENOMSG && errno != EINTR)
                return -1;
            sleep_ms(CLIENT_RETRY_MS);
        } else if ((size_t)n == SPOOL_REPLY_SIZE) {
            rep->mtype = raw.mtype;
            memcpy((char *)rep + sizeof(long), raw.body, SPOOL_REPLY_SIZE);
            if (rep->seq == seq)
                return 0;
        }
    } while (before_deadline(deadline) == 0);
    return -1;
}
