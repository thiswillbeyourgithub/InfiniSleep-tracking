#!/bin/sh
# Builds the real BondStorage.cpp on the host with an in-memory, fault-injecting filesystem.
set -e

here="$(cd "$(dirname "$0")" && pwd)"
root="$here/../.."
out="${TMPDIR:-/tmp}/test_bond_storage"
nimble="$root/src/libs/mynewt-nimble"

${CXX:-c++} -std=c++17 -Wall -Wextra -g -fshort-enums -fsanitize=address,undefined \
  -I "$here/stubs" \
  -I "$root/src" \
  -I "$nimble/nimble/host/include" \
  -I "$nimble/nimble/include" \
  -I "$nimble/porting/nimble/include" \
  -I "$nimble/porting/npl/dummy/include" \
  "$here/test_bond_storage.cpp" "$root/src/components/ble/BondStorage.cpp" \
  -o "$out"

"$out"
