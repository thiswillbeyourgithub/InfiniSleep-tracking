#!/bin/sh
# Builds the real HeartRateService.cpp against scripted controller and NimBLE doubles.
set -e

here="$(cd "$(dirname "$0")" && pwd)"
root="$here/../.."
out="${TMPDIR:-/tmp}/test_heart_rate_service"

${CXX:-c++} -std=c++17 -Wall -Wextra -g -fno-omit-frame-pointer -fsanitize=address,undefined \
  -I "$here/stubs" \
  -I "$root/src" \
  "$here/test_heart_rate_service.cpp" "$root/src/components/ble/HeartRateService.cpp" \
  -o "$out"

"$out"
