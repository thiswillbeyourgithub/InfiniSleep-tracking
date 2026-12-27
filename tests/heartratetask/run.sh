#!/bin/sh
# Builds the real HeartRateTask.cpp with scripted queue, sensor, PPG and controller doubles.
# xQueueReceive throws ExitLoop when a script ends, which lets the host run the real infinite
# Work() loop without changing its production structure.
set -e

here="$(cd "$(dirname "$0")" && pwd)"
root="$here/../.."
out="${TMPDIR:-/tmp}/test_heart_rate_task"

${CXX:-c++} -std=c++17 -Wall -Wextra -g -fno-omit-frame-pointer -fsanitize=address,undefined \
  -I "$here/stubs" \
  -I "$root/tests/stubs" \
  -I "$root/src" \
  "$here/test_heart_rate_task.cpp" "$root/src/heartratetask/HeartRateTask.cpp" \
  -o "$out"

"$out"
