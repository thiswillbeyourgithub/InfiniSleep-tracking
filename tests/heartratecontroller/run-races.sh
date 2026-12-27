#!/bin/sh
# Builds the real HeartRateController.cpp with ThreadSanitizer and a real host mutex stub.

set -e

here="$(cd "$(dirname "$0")" && pwd)"
root="$here/../.."
out="${TMPDIR:-/tmp}/test_heart_rate_controller_races"

${CXX:-c++} -std=c++17 -Wall -Wextra -g -O1 -fsanitize=thread -pthread -no-pie \
  -I "$here/stubs" \
  -I "$root/tests/stubs" \
  -I "$root/src" \
  "$here/test_heart_rate_controller_races.cpp" "$root/src/components/heartrate/HeartRateController.cpp" \
  -o "$out"

run_tsan() {
  TSAN_OPTIONS="halt_on_error=1:exitcode=66" "$out" "$1"
}

# Some Linux ASLR layouts do not leave TSan a usable shadow mapping. A non-PIE binary plus disabled
# ASLR is reliable here; keep the direct fallback for hosts where setarch is absent or not permitted.
if setarch "$(uname -m)" -R true 2>/dev/null; then
  run_tsan() {
    TSAN_OPTIONS="halt_on_error=1:exitcode=66" setarch "$(uname -m)" -R "$out" "$1"
  }
fi

status=0
run_tsan epoch || status=$?
run_tsan stop || status=$?
exit "$status"
