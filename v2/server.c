/* v2 server: two printer threads. Usage: ./server [-d delay_ms] */
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "instance.h"
#include "msgq.h"
#include "printer.h"
#include "spooler.h"
#include "shutdown.h"
#include "util.h"

#define PRINTER_COUNT 2

int main(int argc, char *argv[])
{
    log_set_program("server");
    log_init();
    unsigned delay_ms = parse_server_args(argc, argv);

    Shutdown stop;
    int err = shutdown_prepare(&stop);
    if (err != 0) {
        errno = err;
        log_errno("cannot block stop signals");
        return EXIT_FAILURE;
    }
    if (instance_lock() == -1)
        return EXIT_FAILURE;
    if (output_dir_fresh() == -1) {
        if (errno == EEXIST)
            log_error("archive or remove old job files in '%s' before starting", SPOOL_OUTPUT_DIR);
        else
            log_errno("cannot prepare '%s'", SPOOL_OUTPUT_DIR);
        instance_unlock();
        return EXIT_FAILURE;
    }

    bool stale;
    int qid = msgq_create(&stale);
    if (qid == -1) {
        log_errno("cannot create the message queue");
        instance_unlock();
        return EXIT_FAILURE;
    }
    if (stale)
        log_error("removed a message queue left by a previous server");

    Spooler sp;
    Printer printers[PRINTER_COUNT];
    err = spooler_init(&sp, qid, delay_ms);
    if (err == 0) {
        err = spooler_start_printers(&sp, printers, PRINTER_COUNT);
        if (err != 0)
            spooler_destroy(&sp);
    }
    if (err != 0) {
        errno = err;
        log_errno("cannot start the printers");
        msgq_remove(qid);
        instance_unlock();
        return EXIT_FAILURE;
    }

    err = shutdown_start(&stop, qid);
    if (err != 0) {
        errno = err;
        log_errno("cannot start signal waiter");
        spooler_stop_printers(&sp, printers, PRINTER_COUNT);
        msgq_remove(qid);
        spooler_destroy(&sp);
        instance_unlock();
        return EXIT_FAILURE;
    }
    log_line("READY pid=%ld", (long)getpid());

    int rc = spooler_serve(&sp);

    log_line("Shutting down");
    spooler_stop_printers(&sp, printers, PRINTER_COUNT);
    shutdown_join(&stop);
    spooler_destroy(&sp);
    instance_unlock();
    return rc == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
