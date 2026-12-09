#!/usr/bin/env bash
# test_v1.sh - Version 1: a client and one simulated printer.
# shellcheck disable=SC2016  # single quotes are intentional: eval expands later
# shellcheck source=lib.sh
source "$(dirname "$0")/lib.sh"
use_version 1

# ------------------------------------------------------------------------
section "V1 trace 1: submit and check a three-line file"
fresh_dir
start_server -d 0
check "the queue exists while the server runs" queue_exists 1
printf 'Line 1\nLine 2\nLine 3\n' > notes.txt
expect_output "submit notes.txt -> ACCEPTED 1" "ACCEPTED 1" client submit notes.txt
check "server logs DONE 1" wait_log '^DONE 1$'
check "printed copy matches (cmp)" cmp -s notes.txt output/job_1.txt
expect_output "submit missing.txt -> REJECTED" "REJECTED" client submit missing.txt
expect_status "REJECTED exits with status 1" 1 client submit missing.txt
check "server stays running" kill -0 "$SERVER_PID"
expected=$'PRINTING 1\n Copied line 1\n Copied line 2\n Copied line 3\nDONE 1'
actual=$(grep -E '^(PRINTING|DONE| Copied)' server.log)
check "log: PRINTING, one line per copied line, then DONE" [ "$actual" = "$expected" ]

# ------------------------------------------------------------------------
section "V1 rejections assign no job id"
expect_output "a directory is rejected" "REJECTED" client submit .
mkfifo pipe
expect_output "a FIFO is rejected (and does not hang the server)" "REJECTED" client submit pipe
expect_output "an empty path is rejected" "REJECTED" client submit ""
if [ "$(id -u)" -ne 0 ]; then
    printf 'secret\n' > locked.txt
    chmod 000 locked.txt
    expect_output "an unreadable file is rejected" "REJECTED" client submit locked.txt
else
    pass "unreadable-file check skipped (running as root)"
fi
long_name=$(printf 'x%.0s' $(seq 1 200))
expect_status "a path longer than 127 bytes is refused by the client" 2 client submit "$long_name"
expect_output "next valid job gets id 2" "ACCEPTED 2" client submit notes.txt
check "job 2 printed" wait_log '^DONE 2$'
check "no output for rejected requests" [ "$(ls output)" = "$(printf 'job_1.txt\njob_2.txt')" ]

# ------------------------------------------------------------------------
section "V1 byte-exact copies"
: > empty.txt
printf 'no newline at the end' > nonl.txt
printf 'dos\r\nline\r\n' > crlf.txt
printf '\n\n\nblank lines above\n\n' > blank.txt
printf 'Salam, dünya! Ölkə — ğ ş ç ı ə\n' > utf8.txt
printf 'nul\0inside\nline two\0\n' > nul.txt
head -c 200000 /dev/zero | tr '\0' 'a' > longline.txt
seq 1 5000 > many.txt
id=3
for f in empty.txt nonl.txt crlf.txt blank.txt utf8.txt nul.txt longline.txt many.txt; do
    sum_before=$(file_sha256 "$f")
    mtime_before=$(file_mtime "$f")
    expect_output "submit $f -> ACCEPTED $id" "ACCEPTED $id" client submit "$f"
    wait_log "^DONE $id\$" 20
    check "$f copied byte for byte" cmp -s "$f" "output/job_$id.txt"
    check "$f left unchanged (content)" [ "$(file_sha256 "$f")" = "$sum_before" ]
    check "$f left unchanged (mtime)" [ "$(file_mtime "$f")" = "$mtime_before" ]
    id=$((id + 1))
done
check "empty file printed zero lines" [ ! -s output/job_3.txt ]
mkdir -p docs && printf 'nested\n' > docs/report.txt
expect_output "submit docs/report.txt" "ACCEPTED $id" client submit docs/report.txt
wait_log "^DONE $id\$"
check "nested file copied" cmp -s docs/report.txt "output/job_$id.txt"

# ------------------------------------------------------------------------
section "V1 output/ is created when missing"
rm -rf output
id=$((id + 1))
expect_output "submit after output/ was deleted" "ACCEPTED $id" client submit notes.txt
check "output/ recreated and job printed" wait_log "^DONE $id\$"
check "copy matches" cmp -s notes.txt "output/job_$id.txt"
check "server exits with status 0 on Ctrl-C" stop_server INT
check "the queue was removed" eval '! queue_exists 1'
check "log ends with Shutting down" [ "$(tail -n 1 server.log)" = "Shutting down" ]

# ------------------------------------------------------------------------
section "V1 receipts are immediate, printing follows submission order"
fresh_dir
start_server -d 200
seq 1 5 > long.txt
printf 'Note\n' > short.txt
t0=$(now_ms)
expect_output "long job -> ACCEPTED 1" "ACCEPTED 1" client submit long.txt
expect_output "short job -> ACCEPTED 2" "ACCEPTED 2" client submit short.txt
expect_output "third job -> ACCEPTED 3" "ACCEPTED 3" client submit short.txt
t1=$(now_ms)
check "three receipts in < 800 ms while job 1 prints ($((t1 - t0)) ms)" [ $((t1 - t0)) -lt 800 ]
check "job 1 still printing when the receipts arrived" eval '! grep -q "^DONE 1$" server.log'
wait_log '^DONE 3$' 10
order=$(grep -E '^(PRINTING|DONE) ' server.log | tr '\n' ' ')
check "one printer, FIFO order: $order" \
    [ "$order" = "PRINTING 1 DONE 1 PRINTING 2 DONE 2 PRINTING 3 DONE 3 " ]
for i in 1 2 3; do f=long.txt; [ $i -gt 1 ] && f=short.txt
    check "job $i copy matches" cmp -s "$f" "output/job_$i.txt"
done
stop_server

# ------------------------------------------------------------------------
section "V1 Ctrl-C while printing"
fresh_dir
start_server -d 300
seq 1 20 > long.txt
client submit long.txt >/dev/null
client submit long.txt >/dev/null
wait_log '^ Copied line 2$'
t0=$(now_ms)
check "server exits with status 0" stop_server INT
t1=$(now_ms)
check "stops within 1 s ($((t1 - t0)) ms)" [ $((t1 - t0)) -lt 1000 ]
check "job reported ABORTED" grep -q '^ABORTED 1' server.log
check "waiting job reported discarded" grep -q '^Discarding 1 waiting job' server.log
check "no half-printed copy left" [ ! -e output/job_1.txt ]
check "the queue was removed" eval '! queue_exists 1'

# ------------------------------------------------------------------------
section "V1 robustness"
fresh_dir
expect_status "client without a server exits with status 2" 2 client submit notes.txt
expect_status "bad usage exits with status 2" 2 client print notes.txt
expect_status "bad server option is refused" 1 "$SERVER_BIN" -d abc
start_server -d 0
kill -KILL "$SERVER_PID"; wait "$SERVER_PID" 2>/dev/null; SERVER_PID=
check "a killed server leaves its queue behind" queue_exists 1
start_server -d 0
check "a new server removes the stale queue" grep -q 'removed a message queue' server.log
printf 'x\n' > x.txt
expect_output "and starts again from job 1" "ACCEPTED 1" client submit x.txt
"$SERVER_BIN" -d 0 > second.log 2>&1
check "a second server in the same directory is refused" \
    grep -q "already running in this directory (pid $SERVER_PID)" second.log
expect_output "the first server keeps working" "ACCEPTED 2" client submit x.txt
check "the lock file holds the server pid" [ "$(cat .spooler.lock)" = "$SERVER_PID" ]
check "server exits cleanly on SIGTERM" stop_server TERM
check "the lock file is removed on shutdown" [ ! -e .spooler.lock ]

summary
