/* client_ops.h - the client commands: submit, status and cancel. */
#ifndef SPOOL_CLIENT_OPS_H
#define SPOOL_CLIENT_OPS_H

#include <sys/types.h>

/* Exit status: 0 positive answer, 1 negative answer, 2 error. */
enum { CLIENT_OK = 0, CLIENT_NO = 1, CLIENT_ERROR = 2 };

/* Open the queue of the server in this directory. Returns -1 on error. */
int client_connect(void);

/* Send a file to the server and print ACCEPTED <id> or REJECTED. */
int client_submit(int qid, const char *path);

/* Print the state of a job. */
int client_status(int qid, int job_id);

/*
 * Cancel a waiting job: send a CANCEL record, then SIGUSR1 to the server.
 * The pid is checked first, so no other process is ever signalled.
 */
int client_cancel(int qid, pid_t server_pid, int job_id);

#endif
