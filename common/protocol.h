/* protocol.h - messages sent between clients and the server. */
#ifndef SPOOL_PROTOCOL_H
#define SPOOL_PROTOCOL_H

#include <sys/types.h>

#ifndef SPOOL_VERSION
#error "SPOOL_VERSION must be defined by the build (1, 2 or 3)"
#endif

/* Longest accepted file path, including the final '\0'. */
#define SPOOL_PATH_MAX 128

/* Directory that receives the printed copies. */
#define SPOOL_OUTPUT_DIR "output"

/* Project id for ftok(): '1', '2' or '3'. */
#define SPOOL_PROJ_ID ('0' + SPOOL_VERSION)

/* Message types for requests sent to the server. */
enum {
    MSG_REQUEST = 1,
    MSG_CANCEL = 2,
};

/* Replies to a client use the type MSG_REPLY_BASE + client pid. */
#define MSG_REPLY_BASE 16L

typedef enum {
    OP_SUBMIT = 1,
    OP_STATUS,
    OP_CANCEL,
    OP_PING,
} SpoolOp;

typedef struct {
    long mtype;
    int op;
    pid_t client_pid;
    unsigned seq;
    int job_id;
    char path[SPOOL_PATH_MAX];
} SpoolRequest;

typedef enum {
    REPLY_ACCEPTED = 1,
    REPLY_REJECTED,
    REPLY_STATE,
    REPLY_CANCELLED,
    REPLY_TOO_LATE,
    REPLY_ALREADY_CANCELLED,
    REPLY_NOT_FOUND,
    REPLY_PONG,
    REPLY_ERROR,
} ReplyCode;

typedef struct {
    long mtype;
    int code;
    unsigned seq;
    int job_id;
    int state;
    pid_t server_pid;
} SpoolReply;

/* Message sizes for msgsnd() and msgrcv() do not include mtype. */
#define SPOOL_REQUEST_SIZE (sizeof(SpoolRequest) - sizeof(long))
#define SPOOL_REPLY_SIZE (sizeof(SpoolReply) - sizeof(long))

/* Message type of the replies for the client with this pid. */
static inline long spool_reply_type(pid_t pid)
{
    return MSG_REPLY_BASE + (long)pid;
}

#endif
