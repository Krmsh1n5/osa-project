# Campus Print Spooler

UFAZ L3 — Operating Systems Architecture, 2026–2027  
Dmitriy, Kamal, Markus

The project is a print service in C for Linux and macOS. A client sends a file path to a server through a System V message queue. The server returns a job ID and copies the file line by line into `output/job_<id>.txt`. The client can exit after receiving its receipt; the server continues printing.

| Version | Implementation |
| --- | --- |
| `v1` | One printer and a signal-waiting control thread. The main thread handles requests and prints in FIFO order. |
| `v2` | Two POSIX printer threads, a shared FIFO, a mutex, a condition variable and a shutdown signal waiter. |
| `v3` | Two printers and a separate request thread; main handles `SIGUSR1` notifications for cancellation. The client also supports `status`. |

## Build and test

Use Linux or macOS (the instance lock uses open-file-description locks on Linux and `flock()` on macOS) with GCC or Clang, GNU Make, Bash, Perl and the usual command-line tools (`ipcs`, `ipcrm`, `ps`, `cmp`, etc.). On Debian/Ubuntu, install the build tools if needed:

```bash
sudo apt install build-essential perl procps util-linux coreutils
```

From the project root:

```bash
make clean
make WERROR=1
make test
```

`make -C v1`, `make -C v2` and `make -C v3` build individual versions. `make clean` removes executables and objects; `make distclean` also removes printed files. To change compiler or sanitizer flags, clean before rebuilding:

```bash
make clean
make CC=clang WERROR=1 SAN=address,undefined
make test
```

For a ThreadSanitizer build use `make clean` followed by `make WERROR=1 SAN=thread`. Sanitizer availability depends on the host.

## Defense: two terminals

Start both terminals in the project root. The server and client of a version must run from the same directory: `ftok(".", ...)` derives the queue key from that directory, and the server resolves relative input paths there. Each new server starts numbering jobs at 1. Stop it with Ctrl-C before switching versions.

The default delay is one second per line. `./server -d 100` uses 100 ms; `./server -d 0` disables the delay. Use the default for the live traces below. The scripts in `tests/` use shorter delays where appropriate.

Before a fresh demonstration, archive or clear the old `output/` directory **after stopping any server**. A server refuses to start if numbered job files already exist, so a previous run cannot be mistaken for the current one. The commands below delete old demo output; move the directory elsewhere first if you need to keep it. Submit the samples from outside `output/`.

### v1 — IPC and a single printer

Terminal 1:

```bash
cd v1
rm -rf output
./server | tee server.log
```

Wait for `READY pid=...`.

Terminal 2 (from the project root):

```bash
cd v1
./client submit ../samples/notes.txt
```

Expected receipt: `ACCEPTED 1`. Wait for `DONE 1` in Terminal 1, then run:

```bash
cmp ../samples/notes.txt output/job_1.txt && echo MATCH
./client submit ../samples/missing.txt
./client submit ../samples/short.txt
```

The missing file returns `REJECTED` (exit code 1). The next valid job gets ID 2, proving the rejection did not consume an ID. After `DONE 2`, check it too:

```bash
cmp ../samples/short.txt output/job_2.txt && echo MATCH
ipcs -q
```

Point out the separate request and reply messages, the receipt arriving before the copy finishes, and the FIFO order of printing. Stop the server, then use `ipcs -q` again to see that its queue has been removed.

### v2 — two printers and synchronization

Terminal 1 (from the project root):

```bash
cd v2
rm -rf output
./server | tee server.log
```

Terminal 2:

```bash
cd v2
pid=$(cat .spooler.lock)
ps -T -p "$pid" -o tid,stat,time,comm
sleep 2
ps -T -p "$pid" -o tid,stat,time,comm
./client submit ../samples/long.txt
./client submit ../samples/short.txt
```

There should be four threads: main, the signal waiter and two printers. On macOS use `ps -M -p "$pid"` instead of `ps -T ...`. The printers sleep on a condition variable; the request loop and signal waiter also block when idle. The short job (ID 2) should finish while the 30-line job (ID 1) is still printing. A and B may swap roles.

After `DONE 2`:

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

Wait until all ten jobs (IDs 3–12) have finished. Check the copies and count events for each job:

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

The mutex covers taking a job and changing its state, not copying the file. FIFO determines claim order; with two printers it does not determine completion order. Stop the server after the checks.

### v3 — signals, cancellation and status

Terminal 1 (from the project root):

```bash
cd v3
rm -rf output
./server | tee server.log
```

Terminal 2: paste the following block so the cancel requests arrive before either long job finishes (about 30 seconds at the default delay).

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

The server logs the cancellation and the number of CANCEL records read. Neither printer is stopped. After `DONE 1` and `DONE 2`, run:

```bash
cmp ../samples/long.txt output/job_1.txt && echo MATCH 1
cmp ../samples/long.txt output/job_2.txt && echo MATCH 2
test ! -e output/job_3.txt && echo 'No printed copy'
./client status 1
./client cancel "$pid" 1
./client cancel "$pid" 3
./client cancel "$pid" 99
```

The last four commands return `DONE`, `TOO_LATE`, `ALREADY_CANCELLED` and `NOT_FOUND`. Negative replies intentionally return exit status 1. A cancellation can lose the race if a printer claims the job after a `QUEUED` status reply but before main processes the cancel request.

To show signal masks on Linux while the server is idle:

```bash
for f in /proc/"$pid"/task/*/status; do
    grep -E '^(Pid|SigBlk):' "$f"
done
```

There are four threads. The request thread and both printers block `SIGUSR1`, `SIGINT` and `SIGTERM`. Main temporarily unblocks these signals in `sigsuspend()`. Stop the server with Ctrl-C.

### Several CANCEL records, one signal

From the project root, with the interactive server stopped, run:

```bash
./tests/test_v3.sh
```

The section `V3 one SIGUSR1 for many CANCEL records` uses `tests/cancel_burst.c` to enqueue six cancellation records and send just one notification. Check for the two PASS lines confirming six replies and six records read in one wake-up. The next section tests six independent cancelling clients. The full transcript for the one-signal case is in `transcripts/v3_burst.txt`.

## Implementation notes

`REPORT.md` contains the short report on IPC, job states, thread synchronization and cancellation. Implementation details:

- A receipt acknowledges registration, not printing. The final output name appears only after the temporary copy has been closed and published with `link()`. An existing destination is never overwritten; a collision gives `FAILED`.
- The FIFO and job state share one mutex. Each worker claims one entry under the lock, then prints outside it. A cancelled entry is skipped.
- The v3 handler only sets a flag; main drains the cancellation messages after `sigsuspend()`. The job ID is in the message, not the signal.
- In v1/v2, a small control thread waits in `sigwait()` for SIGINT/SIGTERM and removes the queue to wake a blocked receive. It does not accept or print jobs. In v3, the main thread still uses the signal-handler and `sigsuspend()` design required by the assignment.

## Work split and defense responsibilities

The table assigns component ownership. Each member has a separate OS topic and a runnable demonstration. Shared build rules, logging and integration are team responsibilities.

| Member | Main responsibility | Source and tests | Defense |
| --- | --- | --- | --- |
| Kamal | System V IPC and the single-printer server | `common/protocol.h`, `common/msgq.*`, normal client operations in `common/client_ops.c`, `v1/client.c`, `v1/server.c`, `tests/test_v1.sh` | Explain message types, PID-based replies, blocking vs nonblocking receive, job receipts and FIFO printing. Run v1. |
| Dmitriy | Thread synchronization and shared job data | `common/jobs.*`, `common/spooler.*`, `v2/server.c`, `tests/test_v2.sh` | Explain the job table, FIFO, mutex, condition variable, atomic claim and thread shutdown. Run v2 and the ten-job check. |
| Markus | Signal-based cancellation and file-system operations | `v3/server.c`, `v3/client.c`, `client_cancel` and `server_pid_of` in `common/client_ops.c`, `common/printer.*`, `common/instance.*`, `tests/test_v3.sh`, `tests/cancel_burst.c` | Explain signal masks, `sigsuspend()`, signal coalescing, cancellation races, `fcntl()` open-file-description locks and safe file publication. Run v3 and the one-signal test. |

The interfaces between the parts are `protocol.h` (messages), `jobs.h` and `spooler.h` (job records and shared state), and `printer.h` (file-copy operation). The spooler and cancellation code coordinate through the same job mutex. The printer takes a job and reports a result; it does not receive IPC requests or decide job states. The job table and FIFO do not send messages or handle signals. The client uses the protocol without accessing the server's job memory.

The shutdown helper (`common/shutdown.*`), common build rules, `common/util.*`, regression tests, test helpers, sample files, transcripts and README are shared integration work. Each member should test their component, then run the integrated suite before merging. The work is not divided by line count: synchronization and signal handling have different risks from implementing the IPC protocol and file operations.

## Tests and transcripts

```bash
make test
./tests/test_v1.sh
./tests/test_v2.sh
./tests/test_v3.sh
./tests/test_regressions.sh
```

The tests use temporary directories, so they do not overwrite the samples or the live demonstration output. The recorded demonstration transcripts are in `transcripts/v1.txt`, `transcripts/v2.txt`, `transcripts/v3.txt` and `transcripts/v3_burst.txt`. To regenerate them with the default one-second delay (the burst case uses 200 ms):

```bash
./tests/transcripts.sh transcripts
```

### Linux and macOS verification

The final source was built on Debian GNU/Linux 13 (x86-64, kernel 6.18.64). The full suite ran as an unprivileged user, including the unreadable-file test.

| Suite | Passed | Failed | Skipped |
| --- | ---: | ---: | ---: |
| v1 | 83 | 0 | 0 |
| v2 | 29 | 0 | 0 |
| v3 | 49 | 0 | 0 |
| Final regression tests | 145 | 0 | 0 |
| **Total** | **306** | **0** | **0** |

Both the GCC 14.2 build (`WERROR=1`) and Clang 17 build (`WERROR=1 SAN=address,undefined`) passed all 306 checks. The logs are in `transcripts/linux-tests.txt`, `transcripts/linux-sanitizers.txt` and `transcripts/linux-tsan.txt`.

On macOS (Apple clang, `WERROR=1`) the same source builds without warnings, and the v1, v2, v3 and regression suites passed with 83, 29, 47 and 145 checks. One v3 check is skipped there because it reads per-thread signal masks from Linux's `/proc`. The ps-based thread checks use `ps -M` on macOS.

Among the checks: 200 jobs from four clients, zero CPU ticks during two seconds of idle time, six cancellation records handled by one notification, concurrent cancelling clients, a 300-signal storm, no overwritten inputs, malformed messages discarded, and prompt shutdown with a 60-second line delay. The four demo transcripts were regenerated from the final GCC build with the default delay (200 ms for the burst case).

### Limits and operating assumptions

- The server stores paths, not snapshots. Keep the submitted regular files available and unchanged until printing finishes. State is held in memory for this run only.
- Existing numbered output files must be archived or removed before restarting. Do not edit the runtime output directory or `.spooler.lock` while the server runs. A forced kill can leave a temporary `.job_*` file or a stale IPC queue.
- The client waits up to five seconds for queue space and up to five seconds for a reply. A reply timeout does not mean the job was rejected; the request might have been processed. Check the server log before retrying. Queue saturation or a peer that deliberately sends invalid traffic is outside the normal single-user demonstration.
- The queue key uses `ftok()` and the queue is accessible to the same Unix user. Use a private project directory; unrelated same-user queues with a colliding key are not supported.
- Tests and sanitizers cover the documented scenarios, not arbitrary external filesystem changes, disk failure or every possible scheduling interleaving.

## Files and cleanup

```text
common/       shared C modules and build rules
v1/           single-printer client and server
v2/           two-printer server (reuses v1 client source)
v3/           cancellation-capable client and server
samples/      notes, long, short and draft input files
tests/        version tests, helpers and transcript generator
transcripts/  recorded demos and Linux test/sanitizer logs
REPORT.md     short report for the assignment
```

Client exit codes: `0` for acceptance, successful cancellation or a job state; `1` for a negative reply; `2` for usage or communication errors. If a second server is refused, stop the existing server first. After an unclean shutdown, a new server normally removes the stale queue for that directory. Use `ipcs -q` and, only after verifying the queue belongs to this project and the server is stopped, `ipcrm -q QUEUE_ID` if manual cleanup is needed.

Before packaging, stop all servers and run `make distclean`. Keep source files, Makefiles, samples, tests and transcripts; leave out generated binaries, `build/`, `output/`, `.spooler.lock`, local `server.log` files and OS metadata. The short report is provided separately as `REPORT.md`.
