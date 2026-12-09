/* msgq.h - helpers for the System V message queue. */
#ifndef SPOOL_MSGQ_H
#define SPOOL_MSGQ_H

#include <stdbool.h>
#include <sys/types.h>

#include "protocol.h"

/*
 * Create the queue for this run. A queue left by a dead server is removed
 * first and *stale is set. Returns the queue id, or -1 on error.
 */
int msgq_create(bool *stale);

/* Open the queue of the running server. Returns -1 if there is none. */
int msgq_open(void);

/* Remove the queue. Threads blocked in msgrcv() fail with EIDRM. */
int msgq_remove(int qid);

/* Send a request, waiting at most five seconds for queue space. */
int msgq_send_request(int qid, const SpoolRequest *req);

/* Send a reply. If the queue is full, retry for up to 2 seconds. Returns -1 on error. */
int msgq_send_reply(int qid, const SpoolReply *rep);

/* Answer the client that sent req. A failure is logged and ignored. */
void msgq_reply(int qid, const SpoolRequest *req, ReplyCode code, int job_id,
                int state);

/* Text of a reply code, for example "TOO_LATE". */
const char *reply_code_name(int code);

/* True if the request has a valid pid and a terminated path. */
bool msgq_request_valid(const SpoolRequest *req);

/*
 * Receive one request of the given type. Not retried on EINTR.
 * Returns 0, or -1 with errno set (ENOMSG with IPC_NOWAIT and no message).
 */
int msgq_recv_request(int qid, SpoolRequest *req, long type, int flags);

/* Wait up to five seconds for the matching reply (ETIMEDOUT on expiry). */
int msgq_recv_reply(int qid, SpoolReply *rep, unsigned seq);

#endif
