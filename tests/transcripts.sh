#!/usr/bin/env bash
# Replays the demo traces of the project description and saves the transcripts.
# Usage: tests/transcripts.sh <out-dir>     (build first with make; takes about 1 minute)
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
OUT=${1:?usage: transcripts.sh <out-dir>}
DELAY=${DELAY:-1000}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

W=
SERVER_PID=
CLIENT_LOG=
SERVER_DELAY=

new_run() {
    W=$(mktemp -d "${TMPDIR:-/tmp}/spooler-demo.XXXXXX")
    cd "$W" || exit 2
    ln -s "$ROOT/v$1/server" server
    ln -s "$ROOT/v$1/client" client
    CLIENT_LOG=$W/client.txt
    : > "$CLIENT_LOG"
    trap 'if [ -n "$SERVER_PID" ]; then kill -TERM "$SERVER_PID" 2>/dev/null || true; wait "$SERVER_PID" 2>/dev/null || true; fi; cd /; rm -rf "$W"' EXIT
}

start_server() {
    SERVER_DELAY=$1
    ./server -d "$1" > server.log 2>&1 &
    SERVER_PID=$!
    wait_log '^READY pid=' 5
}

stop_server() {
    kill -INT "$SERVER_PID"
    wait "$SERVER_PID" 2>/dev/null
    SERVER_PID=
}

wait_log() {
    local i
    for ((i = 0; i < ${2:-120} * 10; i++)); do
        grep -Eq -- "$1" server.log && return 0
        sleep 0.1
    done
    echo "timeout waiting for: $1" >&2
    return 1
}

# run COMMAND : show it after a prompt, run it, keep its output
run() {
    printf '$ %s\n' "$1" >> "$CLIENT_LOG"
    local status=0 expected=${2:-0}
    bash -o pipefail -c "$1" >> "$CLIENT_LOG" 2>&1 || status=$?
    if [ "$status" -ne "$expected" ]; then
        echo "unexpected status $status (expected $expected): $1" >&2
        return 1
    fi
}

note() { printf '%s\n' "$1" >> "$CLIENT_LOG"; }

save() {
    {
        echo "Terminal 1 (server)"
        echo "-------------------"
        echo "\$ ./server -d $SERVER_DELAY"
        cat server.log
        echo
        echo "Terminal 2 (client and shell)"
        echo "-----------------------------"
        cat "$CLIENT_LOG"
    } > "$OUT/$1.txt"
    cd / && rm -rf "$W"
}

trace_v1() {
    new_run 1
    start_server "$DELAY"
    run "printf 'Line 1\\nLine 2\\nLine 3\\n' > notes.txt"
    run "./client submit notes.txt"
    wait_log '^DONE 1$'
    run "cmp notes.txt output/job_1.txt && echo MATCH"
    run "./client submit missing.txt" 1
    stop_server
    save v1
}

trace_v2() {
    new_run 2
    start_server "$DELAY"
    run "seq 1 30 > long.txt"
    run "printf 'Note\\n' > short.txt"
    sleep 1
    note "(both printers idle: CPU time of the server before and after 2 seconds)"
    run "ps -o time= -p $SERVER_PID"
    sleep 2
    run "ps -o time= -p $SERVER_PID"
    run "./client submit long.txt"
    run "./client submit short.txt"
    wait_log ': DONE 2$'
    note "(after DONE 2)"
    run "cmp short.txt output/job_2.txt && echo MATCH"
    wait_log ': DONE 1$'
    note "(after DONE 1)"
    run "cmp long.txt output/job_1.txt && echo MATCH"
    note ""
    note "Ten more jobs"
    run 'for i in $(seq 1 10); do ./client submit short.txt; done'
    for id in $(seq 3 12); do wait_log ": DONE $id\$"; done
    run 'for id in $(seq 3 12); do cmp short.txt "output/job_$id.txt" || exit 1; echo "MATCH $id"; done'
    run 'for id in $(seq 3 12); do echo "job $id: PRINTING=$(grep -c ": PRINTING $id\$" server.log) DONE=$(grep -c ": DONE $id\$" server.log)"; done'
    stop_server
    save v2
}

trace_v3() {
    new_run 3
    start_server "$DELAY"
    run "seq 1 30 > long.txt"
    run "printf 'Draft\\n' > draft.txt"
    run "./client submit long.txt"
    run "./client submit long.txt"
    wait_log ': PRINTING 2$'
    run "./client submit draft.txt"
    run "./client status 3"
    note "(successful cancellation: job 3 is still waiting)"
    run "./client cancel $SERVER_PID 3"
    note "(late cancellation: job 1 is already claimed by a printer)"
    run "./client cancel $SERVER_PID 1" 1
    run "./client status 3"
    wait_log ': DONE 1$'
    wait_log ': DONE 2$'
    note "(after both DONE events)"
    run "cmp long.txt output/job_1.txt && echo MATCH"
    run "cmp long.txt output/job_2.txt && echo MATCH"
    run 'test ! -e output/job_3.txt && echo "No printed copy"'
    note ""
    note "More replies"
    note "(late cancellation after the copy is finished)"
    run "./client cancel $SERVER_PID 1" 1
    run "./client status 1"
    run "./client cancel $SERVER_PID 3" 1
    run "./client cancel $SERVER_PID 99" 1
    stop_server
    save v3
}

trace_v3_burst() {
    new_run 3
    ${CC:-cc} -std=c11 -D_XOPEN_SOURCE=700 -DSPOOL_VERSION=3 -I"$ROOT/common" \
        -o cancel_burst "$ROOT/tests/cancel_burst.c" "$ROOT/common/msgq.c" "$ROOT/common/util.c" || exit 2
    start_server 200
    run "seq 1 30 > long.txt"
    run "printf 'w\\n' > w.txt"
    run "./client submit long.txt"
    run "./client submit long.txt"
    wait_log ': PRINTING 2$'
    run 'for i in 3 4 5 6; do ./client submit w.txt; done'
    note "(one process puts six CANCEL records in the queue, then sends SIGUSR1 once)"
    run "./cancel_burst $SERVER_PID 3 4 1 5 99 4 | sort"
    note "(job 6 was not cancelled)"
    run "./client status 6"
    stop_server
    save v3_burst
}

pids=()
for trace in trace_v1 trace_v2 trace_v3 trace_v3_burst; do
    "$trace" &
    pids+=($!)
done
status=0
for pid in "${pids[@]}"; do wait "$pid" || status=1; done
ls "$OUT"
exit "$status"
