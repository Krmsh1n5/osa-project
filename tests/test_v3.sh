#!/usr/bin/env bash
# test_v3.sh - Version 3: cancel a waiting job with SIGUSR1.
# shellcheck disable=SC2016  # single quotes are intentional: eval expands later
# shellcheck source=lib.sh
source "$(dirname "$0")/lib.sh"
use_version 3

# Helper that sends several CANCEL records with a single SIGUSR1.
BURST=$(mktemp -d "${TMPDIR:-/tmp}/spooler-burst.XXXXXX")/cancel_burst
${CC:-cc} -std=c11 -D_XOPEN_SOURCE=700 -DSPOOL_VERSION=3 -I"$ROOT/common" \
    -o "$BURST" "$ROOT/tests/cancel_burst.c" "$ROOT/common/msgq.c" "$ROOT/common/util.c" \
    || { echo "cannot build cancel_burst" >&2; exit 2; }

# SigBlk masks: SIGINT = bit 1, SIGUSR1 = bit 9, SIGTERM = bit 14.
STOP_AND_USR1=$(( (1 << 1) | (1 << 9) | (1 << 14) ))
sigblk() { awk '/^SigBlk/ { print $2 }' "$1"; }
workers_block_signals() {
    local f tid n=0
    for f in /proc/"$1"/task/*; do
        tid=${f##*/}
        [ "$tid" = "$1" ] && continue
        (( (16#$(sigblk "$f/status") & STOP_AND_USR1) == STOP_AND_USR1 )) || return 1
        n=$((n + 1))
    done
    [ $n -eq 3 ]
}
main_unblocks_sigusr1() {
    (( (16#$(sigblk "/proc/$1/task/$1/status") & (1 << 9)) == 0 ))
}

# ------------------------------------------------------------------------
section "V3 trace: cancel a waiting job, refuse a claimed one"
fresh_dir
start_server -d 100
check_threads "server runs 4 threads: main + request + printers A and B" \
    [ "$(thread_count "$SERVER_PID")" -eq 4 ]
# Per-thread signal masks are only readable through Linux's /proc.
if [ -r "/proc/$SERVER_PID/task/$SERVER_PID/status" ]; then
    check_threads "SIGUSR1/SIGINT/SIGTERM blocked in the request and printer threads" \
        workers_block_signals "$SERVER_PID"
    check "main waits in sigsuspend() with SIGUSR1 unblocked" \
        main_unblocks_sigusr1 "$SERVER_PID"
else
    skip "per-thread signal masks (no /proc on $OS; delivery is tested below)"
fi
seq 1 30 > long.txt
printf 'Draft\n' > draft.txt
expect_output "submit long.txt -> ACCEPTED 1" "ACCEPTED 1" client submit long.txt
expect_output "submit long.txt -> ACCEPTED 2" "ACCEPTED 2" client submit long.txt
wait_log ': PRINTING 1$'; wait_log ': PRINTING 2$'
expect_output "submit draft.txt -> ACCEPTED 3" "ACCEPTED 3" client submit draft.txt
expect_output "status 3 -> QUEUED" "QUEUED" client status 3
expect_output "cancel $SERVER_PID 3 -> CANCELLED" "CANCELLED" client cancel "$SERVER_PID" 3
expect_output "cancel $SERVER_PID 1 -> TOO_LATE" "TOO_LATE" client cancel "$SERVER_PID" 1
expect_output "status 3 -> CANCELLED" "CANCELLED" client status 3
expect_output "status 1 -> PRINTING" "PRINTING" client status 1
check "both printers kept printing (DONE 1 and DONE 2)" \
    eval 'wait_log ": DONE 1$" 10 && wait_log ": DONE 2$" 10'
check "cmp long.txt output/job_1.txt" cmp -s long.txt output/job_1.txt
check "cmp long.txt output/job_2.txt" cmp -s long.txt output/job_2.txt
check "job 3 created no output (No printed copy)" test ! -e output/job_3.txt
check "a printer skipped the cancelled entry" wait_log '^[AB]: SKIPPED 3 \(CANCELLED\)$' 5
check "job 3 never printed" [ "$(log_count 'PRINTING 3$')" -eq 0 ]

# ------------------------------------------------------------------------
section "V3 reply table"
expect_output "cancel 3 again -> ALREADY_CANCELLED" "ALREADY_CANCELLED" client cancel "$SERVER_PID" 3
expect_output "cancel a DONE job -> TOO_LATE" "TOO_LATE" client cancel "$SERVER_PID" 2
expect_output "cancel unknown job 99 -> NOT_FOUND" "NOT_FOUND" client cancel "$SERVER_PID" 99
expect_output "cancel job 0 -> NOT_FOUND" "NOT_FOUND" client cancel "$SERVER_PID" 0
expect_output "status 2 -> DONE" "DONE" client status 2
expect_output "status 99 -> NOT_FOUND" "NOT_FOUND" client status 99
check "state unchanged by TOO_LATE" [ "$(client status 1)" = "DONE" ]
expect_status "ACCEPTED exits with status 0" 0 client submit draft.txt
expect_status "TOO_LATE exits with status 1" 1 client cancel "$SERVER_PID" 1
expect_status "NOT_FOUND exits with status 1" 1 client status 1000

# ------------------------------------------------------------------------
section "V3 one SIGUSR1 for many CANCEL records"
fresh_dir
start_server -d 200
seq 1 30 > long.txt
printf 'w\n' > w.txt
client submit long.txt >/dev/null; client submit long.txt >/dev/null
wait_log ': PRINTING 1$'; wait_log ': PRINTING 2$'
for i in 3 4 5 6; do client submit w.txt >/dev/null; done
out=$("$BURST" "$SERVER_PID" 3 4 1 5 99 4 | sort)
expected=$(printf '%s\n' "1 TOO_LATE" "3 CANCELLED" "4 ALREADY_CANCELLED" "4 CANCELLED" "5 CANCELLED" "99 NOT_FOUND" | sort)
check "6 records + 1 signal -> 6 replies" [ "$out" = "$expected" ]
check "all 6 read after a single wake-up" grep -q '^SIGUSR1: 6 CANCEL record(s) read$' server.log
expect_output "job 6 (not cancelled) still queued" "QUEUED" client status 6

# ------------------------------------------------------------------------
section "V3 concurrent cancelling clients all get a reply"
pids=()
for i in 7 8 9 10 11 12; do client submit w.txt >/dev/null; done
for i in 7 8 9 10 11 12; do
    client cancel "$SERVER_PID" "$i" > "cancel_$i.out" &
    pids+=($!)
done
wait "${pids[@]}"
check "6 clients, 6 CANCELLED replies" [ "$(cat cancel_*.out | grep -c '^CANCELLED$')" -eq 6 ]
wakes=$(grep -c '^SIGUSR1: ' server.log)
pass "server woke $((wakes - 1)) time(s) for these 6 records (signals may merge)"
check "a stray SIGUSR1 with an empty queue needs no action" \
    eval 'kill -USR1 '"$SERVER_PID"' && wait_log "^SIGUSR1: 0 CANCEL" 3'
check "server still answers afterwards" [ "$(client status 6)" = "QUEUED" ]
wait_log ': DONE 6$' 20
check "job 6 printed, cancelled jobs did not" \
    eval '[ -e output/job_6.txt ] && ! ls output | grep -Eq "job_(3|4|5|7|8|9|10|11|12)\.txt"'

# ------------------------------------------------------------------------
section "V3 SIGUSR1 storm while printing"
fresh_dir
start_server -d 0
seq 1 3000 > big.txt
for i in 1 2 3 4; do client submit big.txt >/dev/null; done
for i in $(seq 1 300); do kill -USR1 "$SERVER_PID"; done
check "all 4 jobs finish despite 300 signals" wait_count ': DONE [1-4]$' 4 20
ok=1; for i in 1 2 3 4; do cmp -s big.txt "output/job_$i.txt" || ok=0; done
check "and every copy matches" [ $ok -eq 1 ]
check "no ABORTED / FAILED" [ "$(log_count 'ABORTED|FAILED')" -eq 0 ]

# ------------------------------------------------------------------------
section "V3 a wrong pid never receives SIGUSR1"
sleep 30 &
victim=$!
expect_status "cancel with another process's pid exits with status 2" 2 client cancel "$victim" 1
check "that process is still alive" kill -0 "$victim"
kill "$victim"; wait "$victim" 2>/dev/null
expect_status "bad usage exits with status 2" 2 client cancel "$SERVER_PID"
expect_status "non-numeric job id exits with status 2" 2 client status abc

# ------------------------------------------------------------------------
section "V3 shutdown"
fresh_dir
start_server -d 200
seq 1 30 > long.txt
for i in 1 2 3; do client submit long.txt >/dev/null; done
wait_log 'Copied line 1 \(job 2\)'
t0=$(now_ms)
check "Ctrl-C: server exits with status 0" stop_server INT
t1=$(now_ms)
check "request thread and both printers joined within 1 s ($((t1 - t0)) ms)" [ $((t1 - t0)) -lt 1000 ]
check "waiting job discarded" grep -q '^Discarding 1 waiting job' server.log
check "no half-printed copies" [ -z "$(ls output)" ]
check "the queue was removed" eval '! queue_exists 3'
start_server -d 0
check "SIGTERM: server exits with status 0" stop_server TERM
start_server -d 0
ipcrm -q "$(queue_id 3)"
check "queue removed by ipcrm: the server shuts itself down" \
    eval 'wait_log "^Shutting down$" 5 && stop_server INT'

rm -rf "$(dirname "$BURST")"
summary
