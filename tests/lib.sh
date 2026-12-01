#!/usr/bin/env bash
# lib.sh - Helpers shared by the test scripts (sourced, not executed).
#
# Every test runs the server and its clients inside a fresh temporary
# directory, so the repository is never touched and each run starts with
# an empty output/ and a fresh message queue (the ftok() key depends on the
# directory).

set -u

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
PASSED=0
FAILED=0
SERVER_PID=
WORK=

# Sanitizer reports (make SAN=...) go to files that summary() inspects.
SANLOG=$(mktemp -d "${TMPDIR:-/tmp}/spooler-san.XXXXXX")
export ASAN_OPTIONS=${ASAN_OPTIONS:-log_path=$SANLOG/asan}
export UBSAN_OPTIONS=${UBSAN_OPTIONS:-print_stacktrace=1:log_path=$SANLOG/ubsan}
export TSAN_OPTIONS=${TSAN_OPTIONS:-log_path=$SANLOG/tsan}

# ---------------------------------------------------------------- output --

if [ -t 1 ]; then
    GREEN=$'\e[32m' RED=$'\e[31m' BOLD=$'\e[1m' RESET=$'\e[0m'
else
    GREEN='' RED='' BOLD='' RESET=''
fi

section() { printf '\n%s== %s ==%s\n' "$BOLD" "$*" "$RESET"; }
pass()    { PASSED=$((PASSED + 1)); printf '  %sPASS%s %s\n' "$GREEN" "$RESET" "$*"; }
fail()    { FAILED=$((FAILED + 1)); printf '  %sFAIL%s %s\n' "$RED" "$RESET" "$*"; }

# check "description" command [args...]   -> PASS if the command succeeds
check() {
    local desc=$1
    shift
    if "$@"; then pass "$desc"; else fail "$desc"; fi
}

# expect_output "description" "expected stdout" command [args...]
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

# expect_status "description" expected_exit_status command [args...]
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

summary() {
    if compgen -G "$SANLOG/*" >/dev/null; then
        fail "sanitizer reports:"
        cat "$SANLOG"/*
    fi
    printf '\n%s%d passed, %d failed%s\n' "$BOLD" "$PASSED" "$FAILED" "$RESET"
    [ "$FAILED" -eq 0 ]
}

# ------------------------------------------------------------- lifecycle --

# use_version N : select ../vN binaries (built beforehand by make)
use_version() {
    SERVER_BIN="$ROOT/v$1/server"
    CLIENT_BIN="$ROOT/v$1/client"
    if [ ! -x "$SERVER_BIN" ] || [ ! -x "$CLIENT_BIN" ]; then
        echo "missing v$1 binaries: run 'make' first" >&2
        exit 2
    fi
}

client() { "$CLIENT_BIN" "$@"; }

# ThreadSanitizer adds a thread of its own: thread-count checks are skipped.
tsan_build() { ldd "$SERVER_BIN" 2>/dev/null | grep -q libtsan; }

# check_threads "description" command... : check, unless built with TSan
check_threads() {
    if tsan_build; then pass "$1 (skipped: TSan build)"; else check "$@"; fi
}

# fresh_dir : a new empty working directory, made the current directory
fresh_dir() {
    stop_server
    [ -n "$WORK" ] && rm -rf "$WORK"
    WORK=$(mktemp -d "${TMPDIR:-/tmp}/spooler-test.XXXXXX")
    cd "$WORK" || exit 2
}

# start_server [server args...] : start in the background, wait for READY
start_server() {
    "$SERVER_BIN" "$@" >server.log 2>&1 &
    SERVER_PID=$!
    if ! wait_log '^READY pid=' 5; then
        fail "server did not print READY"
        cat server.log
        return 1
    fi
    local shown
    shown=$(sed -n 's/^READY pid=//p' server.log)
    [ "$shown" = "$SERVER_PID" ] || fail "READY shows pid $shown, real pid $SERVER_PID"
}

# stop_server [signal] : stop the server and wait for it; returns its status
stop_server() {
    local sig=${1:-INT} status=0
    if [ -n "$SERVER_PID" ]; then
        kill "-$sig" "$SERVER_PID" 2>/dev/null
        wait "$SERVER_PID" 2>/dev/null
        status=$?
        SERVER_PID=
    fi
    return $status
}

cleanup() {
    if [ -n "$SERVER_PID" ]; then kill -KILL "$SERVER_PID" 2>/dev/null; wait "$SERVER_PID" 2>/dev/null; fi
    cd / && [ -n "$WORK" ] && rm -rf "$WORK"
    rm -rf "$SANLOG"
}
trap cleanup EXIT

# --------------------------------------------------------------- waiting --

# wait_log REGEX [timeout_s] : wait until a line of server.log matches
wait_log() {
    local regex=$1 timeout=${2:-10} i
    for ((i = 0; i < timeout * 50; i++)); do
        grep -Eq -- "$regex" server.log 2>/dev/null && return 0
        sleep 0.02
    done
    return 1
}

# wait_count REGEX N [timeout_s] : wait until N lines of server.log match
wait_count() {
    local regex=$1 n=$2 timeout=${3:-10} i
    for ((i = 0; i < timeout * 50; i++)); do
        [ "$(grep -Ec -- "$regex" server.log 2>/dev/null)" -ge "$n" ] && return 0
        sleep 0.02
    done
    return 1
}

# log_count REGEX : number of matching lines in server.log
log_count() { grep -Ec -- "$1" server.log; }

# queue_key VERSION : the ftok(".", '0' + VERSION) key of the current directory
queue_key() {
    local dev ino
    read -r dev ino < <(stat -c '%d %i' .)
    printf '0x%08x' $(( ((48 + $1) << 24) | ((dev & 0xff) << 16) | (ino & 0xffff) ))
}

# queue_exists VERSION : a message queue with this directory's key exists
queue_exists() { ipcs -q 2>/dev/null | awk '{ print $1 }' | grep -qx "$(queue_key "$1")"; }

# cpu_ticks PID : user + system CPU time consumed by a process, in ticks
cpu_ticks() { awk '{ print $14 + $15 }' "/proc/$1/stat"; }

now_ms() { date +%s%3N; }
