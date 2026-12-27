#!/bin/sh
#
# Builds and runs the battery curve and learned curve tests on the host. No hardware, no docker, no toolchain beyond
# a C++17 compiler.
#
#   tests/battery/run.sh
#
# BatteryCurve.h is header only and free of the nRF headers BatteryController drags in, which is
# why the curve lives apart from the driver that reads the ADC: the reading is hardware, the shape
# of the number is not.

set -e

here="$(cd "$(dirname "$0")" && pwd)"
root="$here/../.."
out="${TMPDIR:-/tmp}"

for test in test_battery_curve test_learned_curve; do
  ${CXX:-c++} -std=c++17 -Wall -Wextra -g -fsanitize=address,undefined \
    -I "$here/../stubs" -I "$root/src" \
    "$here/$test.cpp" \
    -o "$out/$test"
  "$out/$test"
done

# The controller tests compile the production .cpp against narrow hardware stubs. The named-file
# filesystem and its fault injection are shared with the bond storage tests, including atomic
# rename and short-write behaviour.
for test in test_battery_controller test_battery_controller_adc test_battery_controller_flush test_battery_controller_percent; do
  ${CXX:-c++} -std=c++17 -Wall -Wextra -g -fsanitize=address,undefined \
    -I "$here/stubs" -I "$here/../bond/stubs" -I "$here/../stubs" -I "$root/src" \
    "$here/$test.cpp" "$root/src/components/battery/BatteryController.cpp" \
    -o "$out/$test"
  "$out/$test"
done
