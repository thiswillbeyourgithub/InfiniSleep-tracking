#!/bin/sh
# Builds the real Hrs3300 driver against a fault-injecting TWI double.
set -e

here="$(cd "$(dirname "$0")" && pwd)"
root="$here/../.."
out="${TMPDIR:-/tmp}/test_hrs3300"

${CXX:-c++} -std=c++17 -Wall -Wextra -g -fno-omit-frame-pointer -fsanitize=address,undefined \
  -I "$here/stubs" \
  -I "$root/tests/stubs" \
  -I "$root/src" \
  "$here/test_hrs3300.cpp" "$root/src/drivers/Hrs3300.cpp" \
  -o "$out"

"$out"
