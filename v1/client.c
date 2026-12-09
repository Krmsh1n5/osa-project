/* Client for v1 and v2. Usage: ./client submit <path> */
#include <stdio.h>
#include <string.h>

#include "client_ops.h"
#include "util.h"

static int usage(const char *prog)
{
    fprintf(stderr, "usage: %s submit <path>\n", prog);
    return CLIENT_ERROR;
}

int main(int argc, char *argv[])
{
    log_set_program("client");

    if (argc != 3 || strcmp(argv[1], "submit") != 0)
        return usage(argv[0]);

    int qid = client_connect();
    if (qid == -1)
        return CLIENT_ERROR;
    return client_submit(qid, argv[2]);
}
