/*
 * instance.h - At most one server per project directory.
 *
 * Two servers in the same directory would share output/ (and, for the same
 * version, the message queue). The server therefore holds an fcntl() write
 * lock on SPOOL_LOCK_FILE for as long as it runs. The kernel releases the
 * lock when the process ends, even after a crash or SIGKILL, so a leftover
 * lock file never blocks a new server.
 */
#ifndef SPOOL_INSTANCE_H
#define SPOOL_INSTANCE_H

#define SPOOL_LOCK_FILE ".spooler.lock"

/*
 * Take the lock and write our pid into the lock file. Returns 0. If another
 * server holds it, prints an error naming that server and returns -1.
 */
int instance_lock(void);

/* Remove the lock file (the lock itself goes away when the process ends). */
void instance_unlock(void);

#endif /* SPOOL_INSTANCE_H */
