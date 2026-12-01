#!/usr/bin/env bash
# run_all.sh - Run the test suite of every version (build first with make).
cd "$(dirname "$0")" || exit 2
status=0
for v in 1 2 3; do
    ./"test_v$v.sh" || status=1
done
if [ $status -eq 0 ]; then echo "All versions passed."; else echo "Some tests FAILED."; fi
exit $status
