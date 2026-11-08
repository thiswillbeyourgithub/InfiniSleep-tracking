#!/bin/sh
#
# Builds and runs the heart rate octave filter tests on the host. No hardware, no docker, no
# toolchain beyond a C++17 compiler.
#
#   tests/heartratefilter/run.sh
#
# The filter is pure arithmetic, so it is compiled from src/ unchanged with no stubs at all.

set -e

here="$(cd "$(dirname "$0")" && pwd)"
root="$here/../.."
out="${TMPDIR:-/tmp}/test_heart_rate_filter"

${CXX:-c++} -std=c++17 -Wall -Wextra -g -fsanitize=address,undefined \
  -I "$root/src" \
  "$here/test_heart_rate_filter.cpp" "$root/src/components/heartrate/HeartRateFilter.cpp" \
  -o "$out"

"$out"
