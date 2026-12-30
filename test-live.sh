#!/bin/bash
# Checks live detection and keys: test-live.sh "live" "random 100" ...
cd "$(dirname "$0")" || exit 1
rm -f build/l_*.txt
for a in "$@"; do (timeout 100 build/live_test.exe $a > "build/l_${a// /_}.txt"; [ $? = 0 ] || echo "ABORTED $a") & done; wait
cat build/l_*.txt
