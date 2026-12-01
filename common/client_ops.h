/*
 * client_ops.h - Client-side commands: submit, status, cancel.
 *
 * Each command prints the server's answer on stdout exactly as shown in the
 * project traces (e.g. "ACCEPTED 3", "REJECTED", "TOO_LATE") and returns the
 * process exit status:
 *   0  positive answer (ACCEPTED, CANCELLED, a job state)
 *   1  negative answer (REJECTED, TOO_LATE, ALREADY_CANCELLED, NOT_FOUND)
 *   2  usage or communication error (message on stderr)
 */
#ifndef SPOOL_CLIENT_OPS_H
#define SPOOL_CLIENT_OPS_H

#include <sys/types.h>

enum { CLIENT_OK = 0, CLIENT_NO = 1, CLIENT_ERROR = 2 };

/* Open the queue of the server running in this directory, or -1. */
int client_connect(void);

int client_submit(int qid, const char *path);
int client_status(int qid, int job_id);

/*
 * Version 3: put a CANCEL record in the queue, then send SIGUSR1 to the
 * server so it reads it, then wait for the answer. `server_pid` is first
 * checked against the pid the server reports, so a mistyped pid never
 * sends SIGUSR1 to an unrelated process.
 */
int client_cancel(int qid, pid_t server_pid, int job_id);

#endif /* SPOOL_CLIENT_OPS_H */
