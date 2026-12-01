/*
 * msgq.h - Thin helpers around the System V message queue of the spooler.
 */
#ifndef SPOOL_MSGQ_H
#define SPOOL_MSGQ_H

#include <stdbool.h>
#include <sys/types.h>

#include "protocol.h"

/*
 * Server side: create a fresh queue for this run. A queue left behind by a
 * server that was killed (same key) is removed first, and *stale is set.
 * Returns the queue id, or -1 with errno set.
 */
int msgq_create(bool *stale);

/* Client side: open the queue of a running server (-1/ENOENT if none). */
int msgq_open(void);

/* Destroy the queue. Any thread blocked in msgrcv() wakes up with EIDRM. */
int msgq_remove(int qid);

/* Blocking send of a request (retried on EINTR). */
int msgq_send_request(int qid, const SpoolRequest *req);

/*
 * Non-blocking send of a reply: a server must never stall because a client
 * vanished without reading. Returns -1 with errno set (e.g. EAGAIN) on error.
 */
int msgq_send_reply(int qid, const SpoolReply *rep);

/*
 * Server side: answer `req` (addressed to its client, with its sequence
 * number). Sent without blocking; a failure (client gone, queue full or
 * removed) is logged and otherwise ignored.
 */
void msgq_reply(int qid, const SpoolRequest *req, ReplyCode code, int job_id,
               int state);

/* Text of a reply code as printed by the client, e.g. "TOO_LATE". */
const char *reply_code_name(int code);

/* True if a received request is well formed (valid pid, terminated path). */
bool msgq_request_valid(const SpoolRequest *req);

/*
 * Receive one request of the given type; messages of the wrong size are
 * dropped. Not retried on EINTR, so a caller can notice a signal.
 * Returns 0, or -1 with errno set (ENOMSG with IPC_NOWAIT and no message).
 */
int msgq_recv_request(int qid, SpoolRequest *req, long type, int flags);

/*
 * Client side: wait for the reply to request `seq`. Replies with another
 * sequence number (left over from a dead process that had the same pid)
 * are discarded. Returns 0, or -1 with errno set.
 */
int msgq_recv_reply(int qid, SpoolReply *rep, unsigned seq);

#endif /* SPOOL_MSGQ_H */
