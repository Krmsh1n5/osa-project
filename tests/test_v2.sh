#!/usr/bin/env bash
# test_v2.sh - Version 2: two printers share the waiting jobs.
# shellcheck disable=SC2016  # single quotes are intentional: eval expands later
# shellcheck source=lib.sh
source "$(dirname "$0")/lib.sh"
use_version 2

# ------------------------------------------------------------------------
section "V2 idle printers sleep without polling"
fresh_dir
start_server -d 0
check_threads "server runs 3 threads: main (requests) + printers A and B" \
    [ "$(find "/proc/$SERVER_PID/task" -mindepth 1 -maxdepth 1 | wc -l)" -eq 3 ]
before=$(cpu_ticks "$SERVER_PID")
sleep 2
after=$(cpu_ticks "$SERVER_PID")
check "idle for 2 s: CPU time used $((after - before)) tick(s) (expect 0)" [ $((after - before)) -le 1 ]
check "both printers blocked in the kernel (state S)" \
    [ "$(awk '{ print $3 }' /proc/"$SERVER_PID"/task/*/stat | sort -u)" = "S" ]
stop_server

# ------------------------------------------------------------------------
section "V2 trace: a short job overtakes a long one"
fresh_dir
start_server -d 100
seq 1 30 > long.txt
printf 'Note\n' > short.txt
expect_output "submit long.txt -> ACCEPTED 1" "ACCEPTED 1" client submit long.txt
expect_output "submit short.txt -> ACCEPTED 2" "ACCEPTED 2" client submit short.txt
check "job 2 printed" wait_log '^[AB]: DONE 2$'
check "job 1 still printing when job 2 is done" eval '! grep -q ": DONE 1$" server.log'
check "copy of short.txt matches" cmp -s short.txt output/job_2.txt
check "job 1 printed" wait_log '^[AB]: DONE 1$' 10
check "copy of long.txt matches" cmp -s long.txt output/job_1.txt
p1=$(sed -n 's/^\([AB]\): PRINTING 1$/\1/p' server.log)
p2=$(sed -n 's/^\([AB]\): PRINTING 2$/\1/p' server.log)
check "the two jobs went to different printers ($p1, $p2)" eval '[ -n "$p1" ] && [ -n "$p2" ] && [ "$p1" != "$p2" ]'
check "the copies overlapped in time" \
    awk '/PRINTING 2$/ { seen = 1 } seen && /Copied line .* \(job 1\)$/ { ok = 1 } END { exit !ok }' server.log

# ------------------------------------------------------------------------
section "V2 trace: ten more jobs, each claimed exactly once"
for i in $(seq 1 10); do client submit short.txt; done > receipts.txt
check "ten receipts: ACCEPTED 3 .. ACCEPTED 12" \
    [ "$(cat receipts.txt)" = "$(for i in $(seq 3 12); do echo "ACCEPTED $i"; done)" ]
check "all ten DONE" wait_count '^[AB]: DONE ([3-9]|1[0-2])$' 10 10
ok=1
for id in $(seq 3 12); do
    [ "$(log_count "^[AB]: PRINTING $id\$")" -eq 1 ] || ok=0
    [ "$(log_count "^[AB]: DONE $id\$")" -eq 1 ] || ok=0
    cmp -s short.txt "output/job_$id.txt" || ok=0
done
check "jobs 3..12: one PRINTING, one DONE and a matching copy each" [ $ok -eq 1 ]
check "both printers did some of the work" \
    eval 'grep -q "^A: DONE" server.log && grep -q "^B: DONE" server.log'
check "server exits with status 0 on Ctrl-C" stop_server INT
check "the queue was removed" eval '! queue_exists 2'

# ------------------------------------------------------------------------
section "V2 stress: 4 clients submit 50 jobs each at the same time"
fresh_dir
start_server -d 0
for f in a b c d; do seq 1 $((RANDOM % 50 + 1)) | sed "s/^/$f /" > "$f.txt"; done
pids=()
for f in a b c d; do
    ( for i in $(seq 1 50); do client submit "$f.txt" | sed "s/\$/ $f/"; done ) > "receipts_$f.txt" &
    pids+=($!)
done
wait "${pids[@]}"
total=$(cat receipts_*.txt | grep -c '^ACCEPTED ')
check "200 receipts" [ "$total" -eq 200 ]
check "200 distinct ids, exactly 1..200" \
    [ "$(cat receipts_*.txt | awk '{ print $2 }' | sort -n | uniq | tr '\n' ' ')" = "$(seq 1 200 | tr '\n' ' ')" ]
check "200 DONE" wait_count ': DONE [0-9]+$' 200 20
ok=1
while read -r _ id f; do
    [ "$(log_count ": PRINTING $id\$")" -eq 1 ] || ok=0
    [ "$(log_count ": DONE $id\$")" -eq 1 ] || ok=0
    cmp -s "$f.txt" "output/job_$id.txt" || ok=0
done < <(cat receipts_*.txt)
check "every job printed exactly once, from the right file" [ $ok -eq 1 ]
stop_server

# ------------------------------------------------------------------------
section "V2 shutdown while both printers are busy"
fresh_dir
start_server -d 200
seq 1 30 > long.txt
for i in 1 2 3 4 5; do client submit long.txt >/dev/null; done
wait_log 'Copied line 2 \(job 1\)'
wait_log 'Copied line 2 \(job 2\)'
t0=$(now_ms)
check "server exits with status 0" stop_server INT
t1=$(now_ms)
check "both printer threads joined within 1 s ($((t1 - t0)) ms)" [ $((t1 - t0)) -lt 1000 ]
check "both jobs in progress ABORTED" [ "$(log_count ': ABORTED [12] ')" -eq 2 ]
check "3 waiting jobs discarded" grep -q '^Discarding 3 waiting job' server.log
check "no half-printed copies" [ -z "$(ls output)" ]
check "the queue was removed" eval '! queue_exists 2'

# ------------------------------------------------------------------------
section "V2 client is the version 1 client"
check "v2/client is built from v1/client.c" eval '[ -f "$ROOT/v2/build/client.o" ] && [ ! -f "$ROOT/v2/client.c" ]'

summary
