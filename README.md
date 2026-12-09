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

## Layout

```
common/      code shared by the versions (build rules, protocol, queue, jobs, printer, spooler)
v1/          single-printer server + the client (v2 reuses this client)
v2/          two-printer server
v3/          three-thread server with SIGUSR1 cancel + its own client
samples/     files to print
tests/       one test script per version + helpers (lib.sh)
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
| Test framework | `tests/lib.sh`, `tests/run_all.sh` | Fresh directory per test, macOS and Linux helpers. |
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
