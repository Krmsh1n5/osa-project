#!/usr/bin/env bash
# Regression checks for issues found during the final review.
source "$(dirname "$0")/lib.sh"

for v in 1 2 3; do
    use_version "$v"
    section "V$v: protect existing destinations and input aliases"
    fresh_dir
    start_server -d 0 || exit 1
    printf 'original bytes\n' > original.txt
    cp original.txt expected.txt
    cp original.txt output/job_1.txt
    expect_output "direct destination input accepted" "ACCEPTED 1" client submit output/job_1.txt
    check "direct collision reports FAILED, not DONE" wait_log '(^|: )FAILED 1$'
    check "direct input remains unchanged" cmp -s expected.txt output/job_1.txt
    ln original.txt output/job_2.txt
    expect_output "hard-linked input accepted" "ACCEPTED 2" client submit original.txt
    check "hard-link collision reports FAILED" wait_log '(^|: )FAILED 2$'
    check "hard-linked source preserved" cmp -s expected.txt original.txt
    check "hard-linked destination preserved" cmp -s expected.txt output/job_2.txt
    ln -s ../original.txt output/job_3.txt
    expect_output "symlinked destination accepted as input" "ACCEPTED 3" client submit output/job_3.txt
    check "symlink collision reports FAILED" wait_log '(^|: )FAILED 3$'
    check "symlink still points to original" test -L output/job_3.txt
    check "symlink target preserved" cmp -s expected.txt original.txt
    mkfifo output/job_4.txt
    expect_output "ordinary file with FIFO destination accepted" "ACCEPTED 4" client submit original.txt
    check "FIFO destination fails without hanging" wait_log '(^|: )FAILED 4$'
    check "FIFO destination left intact" test -p output/job_4.txt
    expect_output "server accepts another ordinary file" "ACCEPTED 5" client submit original.txt
    check "ordinary file completes" wait_log '(^|: )DONE 5$'
    check "ordinary output matches" cmp -s original.txt output/job_5.txt
    check "no failed job logged DONE" eval '! grep -Eq "(^|: )DONE [1-4]$" server.log'
    check "no temporary files left" eval '! compgen -G "output/.job_*" >/dev/null'
    if [ "$v" -eq 3 ]; then
        expect_output "failed copy remains queryable" "FAILED" client status 1
    fi
    check "server stops" stop_server TERM
    expect_status "restart refuses old numbered outputs" 1 "$SERVER_BIN" -d 0
    check "refused startup did not alter old output" cmp -s expected.txt output/job_1.txt
    check "refused startup leaves no queue" eval "! queue_exists $v"
    check "refused startup releases lock" test ! -e .spooler.lock

    section "V$v: prompt shutdown even with 60-second delay"
    fresh_dir
    start_server -d 60000 || exit 1
    printf 'line\n' > input.txt
    expect_output "job accepted" "ACCEPTED 1" client submit input.txt
    check "job claimed" wait_log '(^|: )PRINTING 1$'
    check "final name absent while copy incomplete" test ! -e output/job_1.txt
    t0=$(now_ms)
    check "SIGTERM clean shutdown" stop_server TERM
    t1=$(now_ms)
    check "shutdown took less than 1 s ($((t1 - t0)) ms)" [ $((t1 - t0)) -lt 1000 ]
    check "no partial or temporary output" [ -z "$(ls -A output)" ]
    check "queue removed" eval "! queue_exists $v"

    section "V$v: malformed messages are discarded, not accepted"
    fresh_dir
    start_server -d 0 || exit 1
    printf 'test\n' > input.txt
    check "build malformed-message helper" "${CC:-cc}" -std=c11 -D_XOPEN_SOURCE=700 \
        -DSPOOL_VERSION="$v" -I"$ROOT/common" "$ROOT/tests/malformed_request.c" -o malformed
    check "send short and oversized SUBMIT records" ./malformed
    expect_output "first real submit still gets id 1" "ACCEPTED 1" client submit input.txt
    check "valid request prints" wait_log '(^|: )DONE 1$'
    check "only one submission accepted" [ "$(log_count '^ACCEPTED ')" -eq 1 ]
    check "server stops" stop_server TERM

    section "V$v: lock-file aliases do not release the server lock"
    fresh_dir
    printf 'untouched\n' > original.txt
    cp original.txt expected.txt
    ln -s original.txt .spooler.lock
    expect_status "symbolic-link lock refused" 1 "$SERVER_BIN" -d 0
    check "symlink target unchanged" cmp -s original.txt expected.txt
    rm .spooler.lock
    ln original.txt .spooler.lock
    expect_status "hard-linked lock refused" 1 "$SERVER_BIN" -d 0
    check "hard-link target unchanged" cmp -s original.txt expected.txt
    rm .spooler.lock
    start_server -d 0 || exit 1
    expect_output "submit the lock file" "ACCEPTED 1" client submit .spooler.lock
    check "lock file copied" wait_log '(^|: )DONE 1$'
    expect_status "second server still refused after opening and closing lock inode" 1 "$SERVER_BIN" -d 0
    check "first server stays alive" kill -0 "$SERVER_PID"
    check "server stops" stop_server TERM
done

section "V1: a stale queue cannot leave a client blocked forever"
use_version 1
fresh_dir
start_server -d 0 || exit 1
printf 'x\n' > input.txt
kill -KILL "$SERVER_PID"
wait "$SERVER_PID" 2>/dev/null
SERVER_PID=
check "stale queue exists" queue_exists 1
t0=$(now_ms)
expect_status "client returns communication error rather than hanging" 2 timeout 8 "$CLIENT_BIN" submit input.txt
t1=$(now_ms)
check "client deadline observed ($((t1 - t0)) ms)" [ $((t1 - t0)) -ge 4500 ]
start_server -d 0 || exit 1
expect_output "new run accepts a job" "ACCEPTED 1" client submit input.txt
check "job completes" wait_log '^DONE 1$'
check "server stops" stop_server TERM

summary
