# Campus Print Spooler — Project report

UFAZ L3 — Operating Systems Architecture, 2026–2027  
Dmitriy Kuramshin, Kamal Yalchin, Luis Markus Torres

## 1. Purpose and versions

Linux is the target platform; the implementation also supports macOS. The print spooler separates the lifetime of a client from the lifetime of its job. A client sends a path, receives a job number and can exit. The server copies the file a line at a time to a numbered output file. Version 1 uses System V IPC with one printer. Version 2 adds two synchronized printer threads. Version 3 adds cancellation of waiting work using SIGUSR1 and a separate message type.

## 2. Interprocess communication (v1)

The server creates a System V queue with `msgget()`. The client sends a `SpoolRequest` containing the operation, path, client PID and sequence number. Requests and replies have distinct message types; a reply is addressed to `MSG_REPLY_BASE + client_pid`. The client discards replies with a different sequence. The server accepts a readable regular file, assigns the next positive ID, puts the job in the FIFO and sends `ACCEPTED`. A rejected request does not consume an ID.

The main server thread is both request handler and printer. It blocks in `msgrcv()` when idle and checks for new requests with `IPC_NOWAIT` while a job is being copied. The small `sigwait()` control thread only handles shutdown, so it does not change the one-printer FIFO behavior. The client uses bounded nonblocking retries to avoid hanging forever on a stale queue.

The printer opens the input read-only, reads with `getline()` and writes the exact number of bytes read. It copies into a private temporary file in `output/`, closes it, then uses `link()` to publish the final name without overwriting an existing file. `DONE` is recorded only after successful close and publication. If opening, reading, writing or publication fails, the job is `FAILED`. An interrupted copy removes its temporary file. The default delay is one second per line; `-d 0` is used for fast tests.

## 3. Shared memory and synchronization (v2)

The interprocess message queue is not the waiting list. The latter is an in-process linked-list FIFO, with a separate job table keeping each accepted job until shutdown. The two POSIX workers share a mutex protecting the FIFO, job states and shutdown flag. While there is no work, a worker calls `pthread_cond_wait()` inside a `while` loop, atomically releasing the mutex and reacquiring it on wake-up. The submit handler enqueues work and signals the condition under the same mutex.

A worker pops the oldest entry and changes `QUEUED` to `PRINTING` while holding the lock. This makes it impossible for both workers to claim the same entry. It releases the lock before file I/O and delay, allowing simultaneous copies and continued request processing. It takes the lock again to record `DONE` or `FAILED`. FIFO determines claim order, not completion order. When shutdown begins, the request loop is unblocked by removing the message queue, the workers are woken by `pthread_cond_broadcast()`, and `pthread_join()` waits for them to exit. The job table is freed only after both joins.

## 4. Signals and cancellation (v3)

The client first verifies the server PID using PING, then enqueues a CANCEL record with the job ID and client PID, calls `kill(server_pid, SIGUSR1)`, and waits for its reply. The signal is only a notification; the request data stays in the queue. SUBMIT, STATUS and PING use the ordinary message type.

Before creating threads, main blocks SIGUSR1, SIGINT and SIGTERM with `sigprocmask()` and installs `sigaction()` handlers. The request thread and the two workers inherit the blocked mask. The SIGUSR1 handler only sets a `volatile sig_atomic_t` flag. Main waits in `sigsuspend()` with those signals temporarily unblocked. On wake-up the blocked mask is restored; main clears the flag and drains every CANCEL record using `IPC_NOWAIT` until `ENOMSG`. Standard signals may coalesce, but the queue retains each record, so one wake can result in several distinct replies.

The decision is made under the same mutex as the worker claim:

| State | Reply | Effect |
| --- | --- | --- |
| QUEUED | CANCELLED | Mark the job; a worker skips it later. |
| PRINTING or DONE | TOO_LATE | Leave it alone. |
| CANCELLED | ALREADY_CANCELLED | Leave it cancelled. |
| Unknown ID | NOT_FOUND | No state change. |
| FAILED | TOO_LATE | Already reached a terminal state. |

A STATUS response reflects the state at the time it was read, not a reservation of the job. If a worker claims it before main processes cancellation, the correct reply is TOO_LATE. Neither printer is stopped by cancellation. On shutdown, main removes the queue, joins the request thread, wakes and joins the printers, and releases the remaining job records.

## 5. Verification and limits

The GCC build with warnings as errors passed 306 checks: 83 for v1, 29 for v2, 49 for v3 and 145 regression checks. A Clang AddressSanitizer/UndefinedBehaviorSanitizer build passed the same suite. The targeted Linux ThreadSanitizer runs passed 75 checks; three assertions about thread counts or masks were skipped because the sanitizer creates runtime threads. The Linux logs and run transcripts are in `transcripts/`. The tests cover matching copies, FIFO order, idle threads, ten-job and 200-job batches, cancellation replies, signal coalescing and shutdown. The regression cases also cover file aliasing, stale destinations, malformed records, lock integrity and stale-queue timeouts.

On macOS the same source builds with warnings as errors and passes the v1, v2, v3 and regression suites (83, 29, 47 and 145 checks). Two Linux-specific signal-mask assertions are omitted there and reported as one skipped test group. The `ps`-based thread checks use `ps -M`.

The service keeps job records only in memory and stores file paths rather than snapshots. It assumes a private working directory and inputs that remain available until printing finishes. A new run requires numbered outputs from the old run to be archived or removed. A client timeout leaves the outcome uncertain. The client waits up to five seconds for queue space and five seconds for a reply. A forced kill can leave a stale queue or temporary file.

## 6. Team contributions

| Member | Main responsibility | Source and tests | Topics covered |
| --- | --- | --- | --- |
| Kamal Yalchin | System V IPC and the single-printer server | `common/protocol.h`, `common/msgq.*`, normal client operations in `common/client_ops.c`, `v1/client.c`, `v1/server.c`, `tests/test_v1.sh` | Message types, PID-based replies, blocking and nonblocking receive, job receipts, FIFO printing. |
| Dmitriy Kuramshin | Thread synchronization and shared job data | `common/jobs.*`, `common/spooler.*`, `v2/server.c`, `tests/test_v2.sh` | Job table, FIFO, mutex, condition variable, atomic claim, thread shutdown. |
| Luis Markus Torres | Signal-based cancellation and file-system operations | `v3/server.c`, `v3/client.c`, `client_cancel` and `server_pid_of` in `common/client_ops.c`, `common/printer.*`, `common/instance.*`, `tests/test_v3.sh`, `tests/cancel_burst.c` | Signal masks, `sigsuspend()`, signal coalescing, cancellation races, `fcntl()` open-file-description locks on Linux, `flock()` on macOS, safe file publication. |

The interfaces between the parts are `protocol.h` (messages), `jobs.h` and `spooler.h` (job records and shared state), and `printer.h` (file-copy operation). The spooler and cancellation code coordinate through the same job mutex. The printer takes a job and reports a result; it does not receive IPC requests or decide job states. The job table and FIFO do not send messages or handle signals. The client uses the protocol without accessing the server's job memory.

The shutdown helper (`common/shutdown.*`), common build rules, `common/util.*`, regression tests, test helpers, sample files, transcripts and README are shared integration work.

## 7. Build, run and test

### Build

Use Linux or macOS (the instance lock uses open-file-description locks on Linux and `flock()` on macOS) with GCC or Clang, GNU Make, Bash, Perl and the usual command-line tools (`ipcs`, `ipcrm`, `ps`, `cmp`). The platform-specific installation commands are in `README.md` (including GNU `timeout` for the macOS tests). From the project root:

```bash
make clean
make WERROR=1
make test
```

`make -C v1`, `make -C v2` and `make -C v3` build one version. `make distclean` also removes printed files. For sanitizers: `make clean`, then `make CC=clang WERROR=1 SAN=address,undefined` or `make WERROR=1 SAN=thread`.

### Running a version

Start both terminals in the project root. The server and client of a version must run from the same directory, because `ftok(".", ...)` derives the queue key from it and the server resolves relative paths there. Each new server numbers jobs from 1. Stop it with Ctrl-C before switching versions.

The default delay is one second per line. `./server -d 100` uses 100 ms and `./server -d 0` disables the delay. A server refuses to start if numbered job files already exist. Stop any previous server and archive the output first if it is needed. To start each version, run the following in Terminal 1 from the project root, changing `v1` to `v2` or `v3` as appropriate:

```bash
cd v1
rm -rf output
./server | tee server.log
```

Wait for `READY pid=...`, then run the corresponding commands below in Terminal 2 from the project root. Stop the server with Ctrl-C after each run.

### Version 1 — IPC

Terminal 2:

```bash
cd v1
./client submit ../samples/notes.txt
```

The receipt is `ACCEPTED 1`. After `DONE 1` appears in Terminal 1:

```bash
cmp ../samples/notes.txt output/job_1.txt && echo MATCH
./client submit ../samples/missing.txt
./client submit ../samples/short.txt
```

The missing file returns `REJECTED` (exit code 1) and the next valid job gets ID 2. After `DONE 2`:

```bash
cmp ../samples/short.txt output/job_2.txt && echo MATCH
ipcs -q
```

After the server is stopped, `ipcs -q` shows that its queue was removed.

### Version 2 — synchronization

Terminal 2:

```bash
cd v2
pid=$(cat .spooler.lock)
ps -M -p "$pid"         
sleep 2
ps -M -p "$pid"
./client submit ../samples/long.txt
./client submit ../samples/short.txt
```
macOS; on Linux use: ps -T -p "$pid" -o tid,stat,time,comm

There are four threads: main, the signal waiter and two printers. On macOS use `ps -M -p "$pid"` instead of `ps -T ...`. The idle threads block. The short job (ID 2) finishes while the 30-line job (ID 1) is still printing. After `DONE 2`:

```bash
cmp ../samples/short.txt output/job_2.txt && echo MATCH
```

After `DONE 1`:

```bash
cmp ../samples/long.txt output/job_1.txt && echo MATCH
for i in $(seq 1 10); do
    ./client submit ../samples/short.txt
done
```

When jobs 3 to 12 have finished, check each copy and count its events:

```bash
for id in $(seq 3 12); do
    if cmp -s ../samples/short.txt "output/job_$id.txt" &&
       [ "$(grep -Ec "^[AB]: PRINTING $id$" server.log)" -eq 1 ] &&
       [ "$(grep -Ec "^[AB]: DONE $id$" server.log)" -eq 1 ]; then
        echo "MATCH $id; PRINTING=1 DONE=1"
    else
        echo "FAIL $id"
    fi
done
```

### Version 3 — cancellation

Terminal 2 (paste the block at once, so the cancel requests arrive before either long job finishes):

```bash
cd v3
pid=$(cat .spooler.lock)
./client submit ../samples/long.txt
./client submit ../samples/long.txt
./client submit ../samples/draft.txt
./client status 3
./client cancel "$pid" 3
./client cancel "$pid" 1
./client status 3
```

Expected client output:

```text
ACCEPTED 1
ACCEPTED 2
ACCEPTED 3
QUEUED
CANCELLED
TOO_LATE
CANCELLED
```

After `DONE 1` and `DONE 2`:

```bash
cmp ../samples/long.txt output/job_1.txt && echo MATCH 1
cmp ../samples/long.txt output/job_2.txt && echo MATCH 2
test ! -e output/job_3.txt && echo 'No printed copy'
./client status 1
./client cancel "$pid" 1
./client cancel "$pid" 3
./client cancel "$pid" 99
```

The last four commands return `DONE`, `TOO_LATE`, `ALREADY_CANCELLED` and `NOT_FOUND`. Negative replies return exit status 1.

To inspect the signal masks on Linux while the server is idle:

```bash
for f in /proc/"$pid"/task/*/status; do
    grep -E '^(Pid|SigBlk):' "$f"
done
```

The masks show that the request thread and both printers inherit the blocked signals.

### Several CANCEL records, one signal

From the project root, with the interactive server stopped, run `./tests/test_v3.sh`. The section `V3 one SIGUSR1 for many CANCEL records` uses `tests/cancel_burst.c` to enqueue six cancellation records and send one notification; the two PASS lines confirm six replies and six records read in one wake-up. The transcript is in `transcripts/v3_burst.txt`.

### How to test

```bash
make test
./tests/test_v1.sh
./tests/test_v2.sh
./tests/test_v3.sh
./tests/test_regressions.sh
./tests/transcripts.sh transcripts
```

Run these commands from the project root with the interactive servers stopped. The tests use temporary directories. The last command regenerates the recorded runs in `transcripts/` with the default one-second delay (the burst case uses 200 ms). Client exit codes: `0` for acceptance, successful cancellation or a job state; `1` for a negative reply; `2` for usage or communication errors.
