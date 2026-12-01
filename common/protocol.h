/*
 * protocol.h - Messages exchanged between the client and the spooler server.
 *
 * Every message travels through one System V message queue. The queue key is
 * derived with ftok() from the current directory, so the server and its
 * clients must be started from the same project directory. Each version uses
 * its own ftok() project id, which keeps a v1 client away from a v3 server.
 *
 * Message types (mtype, always > 0):
 *   MSG_REQUEST           client -> server   SUBMIT, STATUS, PING
 *   MSG_CANCEL            client -> server   CANCEL (version 3)
 *   MSG_REPLY_BASE + pid  server -> client   the reply for one client
 *
 * The reply types are offset by MSG_REPLY_BASE so that no process id can
 * ever collide with the two server-bound types.
 */
#ifndef SPOOL_PROTOCOL_H
#define SPOOL_PROTOCOL_H

#include <sys/types.h>

#ifndef SPOOL_VERSION
#error "SPOOL_VERSION must be defined by the build (1, 2 or 3)"
#endif

/* Longest accepted path, including the terminating '\0'. */
#define SPOOL_PATH_MAX 128

/* Directory (relative to the server) that receives the printed copies. */
#define SPOOL_OUTPUT_DIR "output"

/* ftok() project id: '1', '2' or '3'. */
#define SPOOL_PROJ_ID ('0' + SPOOL_VERSION)

enum {
    MSG_REQUEST = 1,
    MSG_CANCEL = 2,
};

#define MSG_REPLY_BASE 16L

typedef enum {
    OP_SUBMIT = 1, /* print the file at `path`                    */
    OP_STATUS,     /* report the state of `job_id`      (v3)      */
    OP_CANCEL,     /* withdraw `job_id` if still waiting (v3)      */
    OP_PING,       /* ask the server for its pid         (v3)      */
} SpoolOp;

typedef struct {
    long mtype;               /* MSG_REQUEST or MSG_CANCEL              */
    int op;                   /* SpoolOp                                */
    pid_t client_pid;         /* where the reply must be addressed      */
    unsigned seq;             /* echoed in the reply (see msgq.h)       */
    int job_id;               /* STATUS / CANCEL                        */
    char path[SPOOL_PATH_MAX]; /* SUBMIT                                */
} SpoolRequest;

typedef enum {
    REPLY_ACCEPTED = 1,       /* job_id holds the new id                */
    REPLY_REJECTED,           /* input is not a readable regular file   */
    REPLY_STATE,              /* state holds a JobState (STATUS)        */
    REPLY_CANCELLED,          /* the waiting job was withdrawn          */
    REPLY_TOO_LATE,           /* a printer has already claimed the job  */
    REPLY_ALREADY_CANCELLED,  /* the job had been cancelled before      */
    REPLY_NOT_FOUND,          /* unknown job id                         */
    REPLY_PONG,               /* server_pid holds the server's pid      */
    REPLY_ERROR,              /* malformed or unsupported request       */
} ReplyCode;

typedef struct {
    long mtype;               /* MSG_REPLY_BASE + client pid            */
    int code;                 /* ReplyCode                              */
    unsigned seq;             /* copied from the request                */
    int job_id;
    int state;                /* JobState, for REPLY_STATE              */
    pid_t server_pid;
} SpoolReply;

/* msgsnd()/msgrcv() sizes exclude the leading `long mtype`. */
#define SPOOL_REQUEST_SIZE (sizeof(SpoolRequest) - sizeof(long))
#define SPOOL_REPLY_SIZE (sizeof(SpoolReply) - sizeof(long))

static inline long spool_reply_type(pid_t pid)
{
    return MSG_REPLY_BASE + (long)pid;
}

#endif /* SPOOL_PROTOCOL_H */
