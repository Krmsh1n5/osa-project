# Campus Print Spooler

An OS course project in C (POSIX / System V IPC). A **server** simulates printers
and **clients** send it print jobs through a System V message queue. "Printing" a
job means copying the file, line by line, to `output/job_<id>.txt`, with a delay
before each line.

The project has three versions. Each one builds on the previous.

| Version | What it does |
|---|---|
| **v1** | One single-threaded printer. Jobs print in submission order. New requests are accepted between two lines. |
| **v2** | Two printer threads (A and B) share a waiting list. Mutex plus condition variable, no polling. |
| **v3** | v2 plus `status` and `cancel`. A client cancels a waiting job by putting a CANCEL record in the queue and sending `SIGUSR1` to the server. |

## Requirements

`cc` (clang or gcc), `make`, `bash`, `perl`. It runs on macOS and Linux.

## Build

Run these from the project root. The code blocks below contain only commands, so
you can paste them into the terminal as they are.

```bash
make
```

Other targets:

| Command | What it does |
|---|---|
| `make test` | builds, then runs the tests of all three versions |
| `make clean` | removes binaries and objects |
| `make distclean` | also removes the printed copies (`output/`) |
| `make SAN=address,undefined` | sanitizer build (`SAN=thread` for v2 and v3) |

## Running a version

**The server and its clients must be started from the same directory.** The
queue key comes from `ftok(".")`, and the printed copies go to `./output/`. Use
**two terminals**, both inside the version's directory (`v1`, `v2` or `v3`).
Each `cd v1` (or `v2`, `v3`) below starts from the project root, so open a new
terminal there each time or use `cd ../v3` when you are already inside another
version. Stop the server of one version before you try the next.
`-d` is the delay per copied line in milliseconds (default 1000; use 20 to 100
for a quick look). Stop the server with Ctrl-C. It removes its queue and any
half-printed copy.

### Version 1: one printer

Terminal 1:

```bash
cd v1
./server -d 100
```

Terminal 2:

```bash
cd v1
./client submit ../samples/long.txt
./client submit ../samples/short.txt
./client submit ../samples/missing.txt
```

The client prints `ACCEPTED 1`, `ACCEPTED 2` and `REJECTED` (the last file does
not exist). Jobs print strictly one after the other: job 2 starts after job 1 is
`DONE`. The server log shows `PRINTING 1`, `Copied line N`, `DONE 1`,
`PRINTING 2`, ...

### Version 2: two printers

Terminal 1:

```bash
cd v2
./server -d 100
```

Terminal 2:

```bash
cd v2
./client submit ../samples/long.txt
./client submit ../samples/notes.txt
./client submit ../samples/short.txt
```

The client is the same as in v1 and prints `ACCEPTED 1`, `ACCEPTED 2` and
`ACCEPTED 3`. The server log lines are prefixed `A:` and `B:`. Job 1 prints on A
while jobs 2 and 3 print on B, so a short job overtakes a long one.

### Version 3: two printers plus status and cancel

Terminal 1:

```bash
cd v3
./server -d 100
```

Terminal 2. The server keeps its pid in `.spooler.lock`, and `cancel` needs that
pid:

```bash
cd v3
./client submit ../samples/long.txt
./client submit ../samples/long.txt
./client submit ../samples/draft.txt
./client status 3
./client cancel $(cat .spooler.lock) 3
./client cancel $(cat .spooler.lock) 1
./client cancel $(cat .spooler.lock) 3
./client cancel $(cat .spooler.lock) 99
./client status 1
```

The answers, in order:

| Command | Answer | Why |
|---|---|---|
| `submit long.txt` (twice) | `ACCEPTED 1`, `ACCEPTED 2` | printers A and B start them |
| `submit draft.txt` | `ACCEPTED 3` | both printers are busy, so it waits |
| `status 3` | `QUEUED` | |
| `cancel ... 3` | `CANCELLED` | it was still waiting |
| `cancel ... 1` | `TOO_LATE` | already printing |
| `cancel ... 3` | `ALREADY_CANCELLED` | |
| `cancel ... 99` | `NOT_FOUND` | no such job |
| `status 1` | `PRINTING` (later `DONE`) | |

Job 3 never prints and gets no `output/job_3.txt`. The server log shows
`CANCEL 3 -> CANCELLED` and `SIGUSR1: 1 CANCEL record(s) read`. Neither printer
is interrupted. The server also prints its pid on start (`READY pid=...`), so you
can type it instead of `$(cat .spooler.lock)`.

### Client exit codes

`0` positive answer (`ACCEPTED`, `CANCELLED`, a job state). `1` negative answer
(`REJECTED`, `TOO_LATE`, `ALREADY_CANCELLED`, `NOT_FOUND`). `2` usage or
communication error.

### Running the tests of one version

```bash
make
./tests/test_v1.sh
./tests/test_v2.sh
./tests/test_v3.sh
```

On macOS one v3 check is skipped: reading per-thread signal masks needs Linux's
`/proc`. The signal behavior is still tested through the cancel and
`SIGUSR1`-storm tests.

### Troubleshooting

* `a server is already running in this directory` means another server holds
  the lock here. Stop it first.
* A server killed with `kill -9` can leave a queue behind. The next server in the
  same directory removes it by itself. To remove one by hand, run `ipcs -q`, then
  `ipcrm -q <id>`.

## Test transcripts

These are real runs with the one-second delay per line, made with
`tests/transcripts.sh`. The shell step prints the full files into `transcripts/`.
The process ids and job ids change from run to run. To make them again, run
`make` and then `tests/transcripts.sh transcripts` (it takes about one minute).
In the version 2 and 3 transcripts below, the per-line `A:  Copied line N (job K)`
messages are left out to keep them short; the files in `transcripts/` have them all.

### Version 1: accepted and rejected request, and the copy comparison

```
Terminal 1 (server)
-------------------
$ ./server
READY pid=63294
ACCEPTED 1 notes.txt
PRINTING 1
 Copied line 1
 Copied line 2
 Copied line 3
DONE 1
REJECTED missing.txt: No such file or directory
Shutting down

Terminal 2 (client and shell)
-----------------------------
$ printf 'Line 1\nLine 2\nLine 3\n' > notes.txt
$ ./client submit notes.txt
ACCEPTED 1
$ cmp notes.txt output/job_1.txt && echo MATCH
MATCH
$ ./client submit missing.txt
REJECTED
```

`ACCEPTED 1` is the receipt, `DONE 1` comes after the file is closed, `cmp` shows
`MATCH`, and the missing file gets `REJECTED` with no job id.

### Version 2: idle printers, a short job overtakes a long one, ten jobs

```
Terminal 1 (server)
-------------------
$ ./server
READY pid=63297
ACCEPTED 1 long.txt
A: PRINTING 1
ACCEPTED 2 short.txt
B: PRINTING 2
B: DONE 2
A: DONE 1
ACCEPTED 3 short.txt
B: PRINTING 3
ACCEPTED 4 short.txt
A: PRINTING 4
ACCEPTED 5 short.txt
ACCEPTED 6 short.txt
ACCEPTED 7 short.txt
ACCEPTED 8 short.txt
ACCEPTED 9 short.txt
ACCEPTED 10 short.txt
ACCEPTED 11 short.txt
ACCEPTED 12 short.txt
B: DONE 3
B: PRINTING 5
A: DONE 4
A: PRINTING 6
A: DONE 6
A: PRINTING 7
B: DONE 5
B: PRINTING 8
A: DONE 7
A: PRINTING 9
B: DONE 8
B: PRINTING 10
A: DONE 9
A: PRINTING 11
B: DONE 10
B: PRINTING 12
A: DONE 11
B: DONE 12
Shutting down

Terminal 2 (client and shell)
-----------------------------
$ seq 1 30 > long.txt
$ printf 'Note\n' > short.txt
(both printers idle: CPU time of the server before and after 2 seconds)
$ ps -o time= -p 63297
  0:00.00
$ ps -o time= -p 63297
  0:00.00
$ ./client submit long.txt
ACCEPTED 1
$ ./client submit short.txt
ACCEPTED 2
(after DONE 2)
$ cmp short.txt output/job_2.txt && echo MATCH
MATCH
(after DONE 1)
$ cmp long.txt output/job_1.txt && echo MATCH
MATCH

Ten more jobs
$ for i in $(seq 1 10); do ./client submit short.txt; done
ACCEPTED 3
ACCEPTED 4
ACCEPTED 5
ACCEPTED 6
ACCEPTED 7
ACCEPTED 8
ACCEPTED 9
ACCEPTED 10
ACCEPTED 11
ACCEPTED 12
$ for id in $(seq 3 12); do cmp short.txt "output/job_$id.txt" || break; echo "MATCH $id"; done
MATCH 3
MATCH 4
MATCH 5
MATCH 6
MATCH 7
MATCH 8
MATCH 9
MATCH 10
MATCH 11
MATCH 12
$ for id in $(seq 3 12); do echo "job $id: PRINTING=$(grep -c ": PRINTING $id\$" server.log) DONE=$(grep -c ": DONE $id\$" server.log)"; done
job 3: PRINTING=1 DONE=1
job 4: PRINTING=1 DONE=1
job 5: PRINTING=1 DONE=1
job 6: PRINTING=1 DONE=1
job 7: PRINTING=1 DONE=1
job 8: PRINTING=1 DONE=1
job 9: PRINTING=1 DONE=1
job 10: PRINTING=1 DONE=1
job 11: PRINTING=1 DONE=1
job 12: PRINTING=1 DONE=1
```

The CPU time of the idle server does not change in 2 seconds, so the sleeping
printers do not poll. Job 1 was taken first (printer A) but job 2 finished first
(printer B). Each of the jobs 3 to 12 has one `PRINTING`, one `DONE` and a
matching copy.

### Version 3: successful and late cancellation

```
Terminal 1 (server)
-------------------
$ ./server
READY pid=63295
ACCEPTED 1 long.txt
A: PRINTING 1
ACCEPTED 2 long.txt
B: PRINTING 2
ACCEPTED 3 draft.txt
CANCEL 3 -> CANCELLED
SIGUSR1: 1 CANCEL record(s) read
CANCEL 1 -> TOO_LATE
SIGUSR1: 1 CANCEL record(s) read
B: DONE 2
B: SKIPPED 3 (CANCELLED)
A: DONE 1
CANCEL 1 -> TOO_LATE
SIGUSR1: 1 CANCEL record(s) read
CANCEL 3 -> ALREADY_CANCELLED
SIGUSR1: 1 CANCEL record(s) read
CANCEL 99 -> NOT_FOUND
SIGUSR1: 1 CANCEL record(s) read
Shutting down

Terminal 2 (client and shell)
-----------------------------
$ seq 1 30 > long.txt
$ printf 'Draft\n' > draft.txt
$ ./client submit long.txt
ACCEPTED 1
$ ./client submit long.txt
ACCEPTED 2
$ ./client submit draft.txt
ACCEPTED 3
$ ./client status 3
QUEUED
(successful cancellation: job 3 is still waiting)
$ ./client cancel 63295 3
CANCELLED
(late cancellation: job 1 is already claimed by a printer)
$ ./client cancel 63295 1
TOO_LATE
$ ./client status 3
CANCELLED
(after both DONE events)
$ cmp long.txt output/job_1.txt && echo MATCH
MATCH
$ cmp long.txt output/job_2.txt && echo MATCH
MATCH
$ test ! -e output/job_3.txt && echo "No printed copy"
No printed copy

More replies
(late cancellation after the copy is finished)
$ ./client cancel 63295 1
TOO_LATE
$ ./client status 1
DONE
$ ./client cancel 63295 3
ALREADY_CANCELLED
$ ./client cancel 63295 99
NOT_FOUND
```

The cancel of job 3 succeeded (`CANCELLED`) because it was still waiting. The
cancel of job 1 was late (`TOO_LATE`) because a printer had already taken it, and
it stayed late after the copy was finished. Job 3 was skipped by a printer
(`SKIPPED 3 (CANCELLED)`) and created no output file. The two long jobs were not
interrupted.

### Version 3: one wake-up, six replies

```
Terminal 1 (server)
-------------------
$ ./server
READY pid=63329
ACCEPTED 1 long.txt
A: PRINTING 1
ACCEPTED 2 long.txt
B: PRINTING 2
ACCEPTED 3 w.txt
ACCEPTED 4 w.txt
ACCEPTED 5 w.txt
ACCEPTED 6 w.txt
CANCEL 3 -> CANCELLED
CANCEL 4 -> CANCELLED
CANCEL 1 -> TOO_LATE
CANCEL 5 -> CANCELLED
CANCEL 99 -> NOT_FOUND
CANCEL 4 -> ALREADY_CANCELLED
SIGUSR1: 6 CANCEL record(s) read
Shutting down
Discarding 1 waiting job(s)
A: ABORTED 1 (server shutting down)
B: ABORTED 2 (server shutting down)

Terminal 2 (client and shell)
-----------------------------
$ seq 1 30 > long.txt
$ printf 'w\n' > w.txt
$ ./client submit long.txt
ACCEPTED 1
$ ./client submit long.txt
ACCEPTED 2
$ for i in 3 4 5 6; do ./client submit w.txt; done
ACCEPTED 3
ACCEPTED 4
ACCEPTED 5
ACCEPTED 6
(one process puts six CANCEL records in the queue, then sends SIGUSR1 once)
$ ./cancel_burst 63329 3 4 1 5 99 4 | sort
1 TOO_LATE
3 CANCELLED
4 ALREADY_CANCELLED
4 CANCELLED
5 CANCELLED
99 NOT_FOUND
(job 6 was not cancelled)
$ ./client status 6
QUEUED
```

Six CANCEL records and one `SIGUSR1`: the server woke once
(`SIGUSR1: 6 CANCEL record(s) read`) and every request got its reply. The
messages at the end only show the server stopping while the two long jobs were
still printing.

## Short report

### What the program does

A client sends the path of a text file to a server. The server answers with a
job number (`ACCEPTED <id>`), which is only a receipt. The server then "prints"
the job by copying the file line by line into `output/job_<id>.txt`. The client can
exit while the copy is still running. The three versions add one idea each:
messages (v1), threads (v2) and signals (v3).

### Version 1: communicate

Two separate programs talk only through one System V message queue. The queue
key comes from `ftok(".")`, so both must run in the same directory. A request
carries the path, the client pid and a sequence number. The reply is addressed to
the client with the message type `MSG_REPLY_BASE + client pid`, so every client
reads only its own answers. The server is one thread. It copies one line, then
checks the queue without blocking (`IPC_NOWAIT`), so it can send a receipt while
a job is printing. A job becomes `DONE` only after the copy is written and closed.

### Version 2: coordinate

**What wakes a printer.** A printer with nothing to do waits on a condition
variable, inside a `while` loop that tests the waiting list. When the request
handler adds a job to the list, it calls `pthread_cond_signal`. One sleeping
printer wakes up and tests the list again under the mutex. On shutdown the server
sets a flag and calls `pthread_cond_broadcast`, so both printers wake up and stop.
The delay between lines is only the simulated work. It is never used to wait for
jobs, so idle printers use no CPU (the transcript shows 0:00.00 CPU time).

**What the mutex protects.** One mutex protects the job table, the FIFO of waiting
jobs, every job state, and the shutdown flag. A printer takes the oldest job and
changes it from `QUEUED` to `PRINTING` while holding the mutex, so two printers can
never take the same job. It then unlocks before it copies the file or sleeps, and
locks again only to write `DONE`. Because the lock is not held while printing,
the two copies run at the same time. A short job can finish before a long job
that was taken first.

### Version 3: cancel a waiting job

A standard signal carries no data and cannot say which job to cancel. So the
client first puts a CANCEL record (job id and client pid) in the queue, with its
own message type, and only then sends `SIGUSR1` to the server. The server does
four things:

1. Before it creates any thread, main blocks `SIGUSR1` (and the stop signals) with
   `sigprocmask()` and installs a handler that only sets a `volatile sig_atomic_t`
   flag. The printers and the request thread inherit the block, so the signal can
   reach only main, and the printers are never interrupted.
2. Main waits in `sigsuspend()` with the old mask. Because the signal is blocked
   everywhere else, testing the flag and then suspending cannot lose a signal.
3. When the flag is set, main clears it and reads CANCEL records with `IPC_NOWAIT`
   until `ENOMSG`.
4. For each record, main checks the job under the printers' mutex and replies to
   the client after unlocking, using this table:

| State when checked | Reply |
|---|---|
| `QUEUED` | `CANCELLED` (job marked cancelled, no printed copy) |
| `PRINTING` or `DONE` | `TOO_LATE` (job unchanged) |
| `CANCELLED` | `ALREADY_CANCELLED` |
| unknown id | `NOT_FOUND` |

**Why two clients both get a reply even if the server wakes once.** Pending
standard signals do not queue: if `SIGUSR1` arrives twice before main runs, the
handler runs once. But the requests do not travel in the signal. They are in the
message queue, each in its own message. The signal only means "look at the queue".
After one wake-up main reads until the queue is empty, so it answers every
client. The last transcript shows this: six records, one wake-up, six replies.

**Which action wins.** `QUEUED` describes the moment of the check. If a printer
takes the job before the server handles the cancel, the reply is `TOO_LATE`.
Both the status check and the cancel decision happen under the same mutex as the
claim, so a job is either cancelled or printed, never both.

### Tests

`make test` runs 159 checks: byte-exact copies (empty files, no final newline,
CRLF, UTF-8, NUL bytes, very long lines), the traces above, 200 jobs submitted
by four clients at once, a storm of 300 `SIGUSR1` signals while printing, and
clean shutdown with Ctrl-C and `SIGTERM`.

## Layout

```
common/      code shared by the versions (build rules, protocol, queue, jobs, printer, spooler)
v1/          single-printer server + the client (v2 reuses this client)
v2/          two-printer server
v3/          three-thread server with SIGUSR1 cancel + its own client
samples/     files to print
tests/       one test script per version + helpers (lib.sh), transcripts.sh
transcripts/ saved terminal transcripts of the demo traces
```

## Work split: Dmitriy, Kamal, Markus

The work is split **by component, not by version**. Every student writes parts
that are used by all three versions. The headers in `common/*.h` are the
contracts between the parts, so one part can be rewritten without touching the
others.

Dmitriy gets the hardest and most interesting parts (threads and signals) and
the least code. Kamal and Markus write more lines, but their parts are simpler.

| Student | Parts | Code |
|---|---|---|
| **Dmitriy** | threads, synchronization, signals | about 510 lines |
| **Kamal** | messages, clients, the v1 server | about 790 lines |
| **Markus** | jobs, printing, utilities, build, test framework | about 860 lines |

### Dmitriy: threads and signals

| Part | Where | What |
|---|---|---|
| Printer threads | `common/spooler.c`: `printer_main`, `keep_printing`, `spooler_start_printers`, `spooler_stop_printers` | Idle printers sleep on a condition variable. A printer takes a job (`QUEUED -> PRINTING`) under the mutex, exactly once, and prints with the mutex released. Cancelled jobs are skipped. Shutdown wakes and joins both printers. |
| v2 server | `v2/server.c` | Starts the printers with the stop signals blocked, so only the main thread receives Ctrl-C. |
| **v3 cancel** | `v3/server.c` | Signals are blocked before any thread exists and taken only in `sigsuspend()`. Handlers only set a flag. Merged `SIGUSR1` signals are handled by reading the queue until `ENOMSG`. Shutdown order: remove the queue, join the request thread, join the printers. |
| Safe cancel | `common/client_ops.c`: `client_cancel`, `server_pid_of` | Checks the server pid before sending `SIGUSR1`, so no other process is ever signalled. |
| Tests | `tests/test_v2.sh`, `tests/cancel_burst.c` | Idle printers use no CPU, two printers overlap, every job is taken exactly once, many cancels with one `SIGUSR1`. |

### Kamal: messages, clients and the v1 server

| Part | Where | What |
|---|---|---|
| Protocol | `common/protocol.h` | Request and reply structs, reply codes, the reply type per client (`MSG_REPLY_BASE + pid`). |
| Queue helpers | `common/msgq.c` | `ftok` key, create (removing a stale queue), open, remove, send, receive, request validation, dropping replies with the wrong `seq`. |
| Client commands | `common/client_ops.c`: `client_connect`, `client_submit`, `client_status` | Send a request, wait for the reply, print the answer, return the exit code. |
| Client programs | `v1/client.c` (used by v1 and v2), `v3/client.c` | Argument parsing, usage message, input checks. |
| v1 server | `v1/server.c` | Single thread: print jobs in FIFO order, accept new requests between lines with `IPC_NOWAIT`, block in `msgrcv()` when idle, stop on Ctrl-C. |
| Tests | `tests/test_v1.sh`, `tests/test_v3.sh` | Receipts, rejections, byte-exact copies, cancel answers, shutdown. |

### Markus: jobs, printing, utilities, build and test framework

| Part | Where | What |
|---|---|---|
| Job table and FIFO | `common/jobs.c` | Job ids 1, 2, 3, ...; `jobs_add`, `jobs_find`, `jobs_drop_last`; linked-list FIFO. |
| Printer | `common/printer.c` | Checks the input file, creates `output/`, copies one line at a time (NUL bytes, no final newline, long lines), removes partial output on failure. |
| Request handling | `common/spooler.c`: `spooler_init`, `spooler_destroy`, `handle_submit`, `handle_status`, `spooler_handle_request`, `spooler_serve` | Handles SUBMIT, STATUS and PING for v2 and v3 under the mutex. |
| One server per directory | `common/instance.c` | `fcntl` lock on `.spooler.lock`. |
| Utilities | `common/util.c` | Thread-safe logging, `parse_long`, `sleep_ms`, the `-d` option. |
| Build | `Makefile`, `common/common.mk`, `v*/Makefile` | Sanitizer and `WERROR` options. |
| Test framework | `tests/lib.sh`, `tests/run_all.sh`, `tests/transcripts.sh` | Fresh directory per test, macOS and Linux helpers, the demo transcripts. |
| README and samples | `README.md`, `samples/` | |

### How the parts fit together

```
 Kamal                              Dmitriy                        Markus
 client.c -> client_ops.c           spooler.c (printer threads)    jobs.c (table, FIFO)
          -> msgq.c  ==queue==>     v2/v3 server.c         ---->   printer.c (copy)
 protocol.h (shared contract)       v3 signal cancel               spooler.c (requests)
```

Suggested order: (1) Kamal and Markus start in parallel on `protocol.h` and
`msgq.c`, and on `jobs.c`, `printer.c` and `util.c`; (2) v1 works as soon as both
are done; (3) Dmitriy writes the printer threads and the v2 server on top of
Markus's job table; (4) v3 adds the signal cancel and `client_cancel`; (5) each
student tests their own parts and runs `make test` before every merge.

Each student should be able to explain every file listed under their name.
