/*
 * Client for version 3.
 *
 * Usage:
 *   ./client submit <path>                  -> ACCEPTED <id> | REJECTED
 *   ./client status <job-id>                -> QUEUED | PRINTING | DONE |
 *                                              CANCELLED | FAILED | NOT_FOUND
 *   ./client cancel <server-pid> <job-id>   -> CANCELLED | TOO_LATE |
 *                                              ALREADY_CANCELLED | NOT_FOUND
 *
 * cancel puts a CANCEL record in the queue, then sends SIGUSR1 to the
 * server, then waits for the reply addressed to this client.
 */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "client_ops.h"
#include "util.h"

static int usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s submit <path>\n"
            "       %s status <job-id>\n"
            "       %s cancel <server-pid> <job-id>\n",
            prog, prog, prog);
    return CLIENT_ERROR;
}

int main(int argc, char *argv[])
{
    log_set_program("client");

    if (argc < 2)
        return usage(argv[0]);
    const char *cmd = argv[1];

    if (strcmp(cmd, "submit") == 0 && argc == 3) {
        int qid = client_connect();
        return qid == -1 ? CLIENT_ERROR : client_submit(qid, argv[2]);
    }

    long job_id, server_pid;

    if (strcmp(cmd, "status") == 0 && argc == 3) {
        /* Any integer is a valid question; unknown ids get NOT_FOUND. */
        if (!parse_long(argv[2], INT_MIN, INT_MAX, &job_id)) {
            log_error("invalid job id '%s'", argv[2]);
            return CLIENT_ERROR;
        }
        int qid = client_connect();
        return qid == -1 ? CLIENT_ERROR : client_status(qid, (int)job_id);
    }

    if (strcmp(cmd, "cancel") == 0 && argc == 4) {
        if (!parse_long(argv[2], 2, INT_MAX, &server_pid)) {
            log_error("invalid server pid '%s'", argv[2]);
            return CLIENT_ERROR;
        }
        if (!parse_long(argv[3], INT_MIN, INT_MAX, &job_id)) {
            log_error("invalid job id '%s'", argv[3]);
            return CLIENT_ERROR;
        }
        int qid = client_connect();
        return qid == -1 ? CLIENT_ERROR
                         : client_cancel(qid, (pid_t)server_pid, (int)job_id);
    }

    return usage(argv[0]);
}
