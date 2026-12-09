/* Send a short record and an oversized record with a valid SUBMIT prefix. */
#include <stdio.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <unistd.h>

#include "protocol.h"

int main(void)
{
    key_t key = ftok(".", SPOOL_PROJ_ID);
    if (key == (key_t)-1) {
        perror("ftok");
        return 1;
    }
    int qid = msgget(key, 0);
    if (qid == -1) {
        perror("msgget");
        return 1;
    }
    struct { long mtype; unsigned char body[SPOOL_REQUEST_SIZE + 1]; } raw;
    SpoolRequest req = {0};
    req.mtype = MSG_REQUEST;
    req.op = OP_SUBMIT;
    req.client_pid = getpid();
    strcpy(req.path, "input.txt");
    raw.mtype = req.mtype;
    memcpy(raw.body, (char *)&req + sizeof(long), SPOOL_REQUEST_SIZE);
    raw.body[SPOOL_REQUEST_SIZE] = 0xff;
    if (msgsnd(qid, &raw, 1, IPC_NOWAIT) == -1 ||
        msgsnd(qid, &raw, sizeof raw.body, IPC_NOWAIT) == -1) {
        perror("msgsnd");
        return 1;
    }
    return 0;
}
