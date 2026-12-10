#!/usr/bin/env bash
# Helpers shared by the test scripts.

set -u

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
PASSED=0
FAILED=0
SKIPPED=0
SERVER_PID=
WORK=

SANLOG=$(mktemp -d "${TMPDIR:-/tmp}/spooler-san.XXXXXX")
export ASAN_OPTIONS=${ASAN_OPTIONS:-log_path=$SANLOG/asan}
export UBSAN_OPTIONS=${UBSAN_OPTIONS:-print_stacktrace=1:log_path=$SANLOG/ubsan}
export TSAN_OPTIONS=${TSAN_OPTIONS:-log_path=$SANLOG/tsan}

if [ -t 1 ]; then
    GREEN=$'\e[32m' RED=$'\e[31m' BOLD=$'\e[1m' RESET=$'\e[0m'
else
    GREEN='' RED='' BOLD='' RESET=''
fi

# Print a section title.
section() { printf '\n%s== %s ==%s\n' "$BOLD" "$*" "$RESET"; }
pass()    { PASSED=$((PASSED + 1)); printf '  %sPASS%s %s\n' "$GREEN" "$RESET" "$*"; }
fail()    { FAILED=$((FAILED + 1)); printf '  %sFAIL%s %s\n' "$RED" "$RESET" "$*"; }

# check "description" command... : PASS if the command succeeds.
check() {
    local desc=$1
    shift
    if "$@"; then pass "$desc"; else fail "$desc"; fi
}

# expect_output "description" "expected output" command... : compare stdout.
expect_output() {
    local desc=$1 expected=$2 actual
    shift 2
    actual=$("$@" 2>/dev/null)
    if [ "$actual" = "$expected" ]; then
        pass "$desc"
    else
        fail "$desc (expected '$expected', got '$actual')"
    fi
}

# expect_status "description" exit_status command... : compare the exit status.
expect_status() {
    local desc=$1 expected=$2 status
    shift 2
    "$@" >/dev/null 2>&1
    status=$?
    if [ "$status" -eq "$expected" ]; then
        pass "$desc"
    else
        fail "$desc (exit status $status, expected $expected)"
    fi
}

# Print the totals. Fails if any check failed.
summary() {
    if compgen -G "$SANLOG/*" >/dev/null; then
        fail "sanitizer reports:"
        cat "$SANLOG"/*
    fi
    printf '\n%s%d passed, %d failed, %d skipped%s\n' "$BOLD" "$PASSED" "$FAILED" "$SKIPPED" "$RESET"
    [ "$FAILED" -eq 0 ]
}

# use_version N : use the binaries of version N.
use_version() {
    SERVER_BIN="$ROOT/v$1/server"
    CLIENT_BIN="$ROOT/v$1/client"
    if [ ! -x "$SERVER_BIN" ] || [ ! -x "$CLIENT_BIN" ]; then
        echo "missing v$1 binaries: run 'make' first" >&2
        exit 2
    fi
}

# Run the client of the selected version.
client() { timeout 20 "$CLIENT_BIN" "$@"; }

# True if the server is built with ThreadSanitizer.
tsan_build() {
    if [ "$OS" = Darwin ]; then
        otool -L "$SERVER_BIN" 2>/dev/null | grep -q tsan
    else
        ldd "$SERVER_BIN" 2>/dev/null | grep -q libtsan
    fi
}

# Like check, but skipped for ThreadSanitizer builds.
check_threads() {
    if tsan_build; then skip "$1 (TSan adds runtime threads)"; else check "$@"; fi
}

# Switch to a new empty working directory.
fresh_dir() {
    stop_server
    [ -n "$WORK" ] && rm -rf "$WORK"
    WORK=$(mktemp -d "${TMPDIR:-/tmp}/spooler-test.XXXXXX")
    cd "$WORK" || exit 2
}

# start_server [options] : start the server and wait for READY.
start_server() {
    "$SERVER_BIN" "$@" >server.log 2>&1 &
    SERVER_PID=$!
    if ! wait_log '^READY pid=' 5; then
        fail "server did not print READY"
        cat server.log
        exit 1
    fi
    local shown
    shown=$(sed -n 's/^READY pid=//p' server.log)
    [ "$shown" = "$SERVER_PID" ] || fail "READY shows pid $shown, real pid $SERVER_PID"
}

# stop_server [signal] : stop the server and return its exit status.
stop_server() {
    local sig=${1:-INT} status=0
    if [ -n "$SERVER_PID" ]; then
        kill "-$sig" "$SERVER_PID" 2>/dev/null
        local i
        for ((i = 0; i < 100; i++)); do
            kill -0 "$SERVER_PID" 2>/dev/null || break
            sleep 0.05
        done
        if kill -0 "$SERVER_PID" 2>/dev/null; then
            kill -KILL "$SERVER_PID" 2>/dev/null
        fi
        wait "$SERVER_PID" 2>/dev/null
        status=$?
        SERVER_PID=
    fi
    return $status
}

# Stop the server and remove the temporary files.
cleanup() {
    if [ -n "$SERVER_PID" ]; then kill -KILL "$SERVER_PID" 2>/dev/null; wait "$SERVER_PID" 2>/dev/null; fi
    cd / && [ -n "$WORK" ] && rm -rf "$WORK"
    rm -rf "$SANLOG"
}
trap cleanup EXIT

# wait_log REGEX [seconds] : wait for a line in server.log.
wait_log() {
    local regex=$1 timeout=${2:-10} i
    for ((i = 0; i < timeout * 50; i++)); do
        grep -Eq -- "$regex" server.log 2>/dev/null && return 0
        sleep 0.02
    done
    return 1
}

# wait_count REGEX N [seconds] : wait for N matching lines in server.log.
wait_count() {
    local regex=$1 n=$2 timeout=${3:-10} i
    for ((i = 0; i < timeout * 50; i++)); do
        [ "$(grep -Ec -- "$regex" server.log 2>/dev/null)" -ge "$n" ] && return 0
        sleep 0.02
    done
    return 1
}

# log_count REGEX : count the matching lines in server.log.
log_count() { grep -Ec -- "$1" server.log; }

OS=$(uname -s)

# file_mtime FILE : modification time in seconds.
file_mtime() { if [ "$OS" = Darwin ]; then /usr/bin/stat -f %m "$1"; else stat -c %Y "$1"; fi; }

# file_sha256 FILE : SHA-256 checksum.
file_sha256() { if [ "$OS" = Darwin ]; then shasum -a 256 "$1"; else sha256sum "$1"; fi; }

# Current time in milliseconds.
now_ms() { perl -MTime::HiRes=time -e 'printf "%d\n", time() * 1000'; }

# queue_key VERSION : the message queue key of this directory.
queue_key() {
    local dev ino
    if [ "$OS" = Darwin ]; then
        read -r dev ino < <(/usr/bin/stat -f '%d %i' .)
    else
        read -r dev ino < <(stat -c '%d %i' .)
    fi
    printf '0x%08x' $(( ((48 + $1) << 24) | ((dev & 0xff) << 16) | (ino & 0xffff) ))
}

# queue_exists VERSION : true if this directory has a queue.
queue_exists() { queue_id "$1" >/dev/null; }

# queue_id VERSION : the queue id of this directory.
queue_id() {
    local id
    id=$(ipcs -q 2>/dev/null | awk -v k="$(queue_key "$1")" \
        '$1 == k { print $2; exit } $3 == k { print $2; exit }')
    [ -n "$id" ] && printf '%s\n' "$id"
}

# thread_count PID : number of threads of a process.
thread_count() {
    if [ "$OS" = Darwin ]; then
        ps -M -p "$1" | tail -n +2 | wc -l | tr -d ' '
    else
        find "/proc/$1/task" -mindepth 1 -maxdepth 1 | wc -l | tr -d ' '
    fi
}

# threads_sleeping PID : true if every thread is blocked.
threads_sleeping() {
    local states
    if [ "$OS" = Darwin ]; then
        states=$(ps -M -p "$1" -o state= | tail -n +2 | awk '{ print $NF }' | sort -u)
    else
        states=$(awk '{ print $3 }' /proc/"$1"/task/*/stat | sort -u)
    fi
    [ "$states" = "S" ]
}

# cpu_ticks PID : CPU time used by a process, in 1/100 s.
cpu_ticks() {
    if [ "$OS" = Darwin ]; then
        ps -o time= -p "$1" | awk -F: '{
            n = split($0, a, ":"); t = 0
            for (i = 1; i <= n; i++) t = t * 60 + a[i]
            printf "%d\n", t * 100 + 0.5 }'
    else
        awk '{ print $14 + $15 }' "/proc/$1/stat"
    fi
}

# skip "description" : record a check that cannot run here.
skip() { SKIPPED=$((SKIPPED + 1)); printf '  SKIP %s\n' "$*"; }
