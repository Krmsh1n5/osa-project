/* instance.h - allows only one server per directory. */
#ifndef SPOOL_INSTANCE_H
#define SPOOL_INSTANCE_H

#define SPOOL_LOCK_FILE ".spooler.lock"

/* Lock the lock file. Returns 0, or -1 if another server holds the lock. */
int instance_lock(void);

/* Remove the lock file. */
void instance_unlock(void);

#endif
