/*
 * Client for versions 1 and 2 (version 2 keeps the same client).
 *
 * Usage: ./client submit <path>
 *
 * Sends the path and this client's pid to the server, then prints the
 * receipt: "ACCEPTED <id>" or "REJECTED". The client exits as soon as it
 * has the receipt; the document keeps printing in the server.
 */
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
