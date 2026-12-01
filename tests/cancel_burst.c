/*
 * cancel_burst.c - Test helper for version 3 (not part of the project).
 *
 * Usage: cancel_burst <server-pid> <job-id>...
 *
 * Puts one CANCEL record per job id in the queue, then sends a SINGLE
 * SIGUSR1, then waits for one reply per record and prints "<job> <REPLY>".
 * It shows that the server answers every record even though all the
 * notifications collapse into one signal.
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/msg.h>
#include <unistd.h>

#include "msgq.h"
#include "protocol.h"

int main(int argc, char *argv[])
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s <server-pid> <job-id>...\n", argv[0]);
        return 2;
    }
    pid_t server = (pid_t)atoi(argv[1]);
    int qid = msgq_open();
    if (qid == -1) {
        perror("msgq_open");
        return 2;
    }

    for (int i = 2; i < argc; i++) {
        SpoolRequest req;
        memset(&req, 0, sizeof req);
        req.mtype = MSG_CANCEL;
        req.op = OP_CANCEL;
        req.client_pid = getpid();
        req.seq = (unsigned)i;
        req.job_id = atoi(argv[i]);
        if (msgq_send_request(qid, &req) == -1) {
            perror("msgsnd");
            return 2;
        }
    }
    if (kill(server, SIGUSR1) == -1) { /* one signal for all records */
        perror("kill");
        return 2;
    }
    for (int i = 2; i < argc; i++) {
        SpoolReply rep;
        if (msgrcv(qid, &rep, SPOOL_REPLY_SIZE, spool_reply_type(getpid()),
                   0) == -1) {
            perror("msgrcv");
            return 2;
        }
        printf("%d %s\n", rep.job_id, reply_code_name(rep.code));
    }
    return 0;
}
