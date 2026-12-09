#!/usr/bin/env bash
# Runs the tests of every version. Build first with make.
cd "$(dirname "$0")" || exit 2
status=0
for v in 1 2 3; do
    ./"test_v$v.sh" || status=1
done
./test_regressions.sh || status=1
if [ $status -eq 0 ]; then echo "All versions passed."; else echo "Some tests FAILED."; fi
exit $status
