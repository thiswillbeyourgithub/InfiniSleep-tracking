#include "controller_fixture.h"

using namespace BatteryControllerTest;

namespace {
  void bootOnBatteryStartsTheRestoredDischarge() {
    printf("boot on battery starts learning without requiring another unplug\n");
    FS fs;
    SaveTermination(fs);

    Fixture fixture(fs);
    fixture.SetPower(false, false);
    fixture.Sample(restingRaw);
    // Let the one-hour settling window elapse, then cross several slices slowly enough for the
    // learned curve to record them. Plugging in folds those crossings and marks the file dirty.
    for (int i = 0; i < 7; i++) {
      fixture.AdvanceSeconds(600);
      fixture.Sample(restingRaw);
    }
    for (int raw = restingRaw - 1; raw >= restingRaw - 40; raw--) {
      fixture.AdvanceSeconds(600);
      fixture.Sample(raw);
    }
    fixture.SetPower(true, true);
    fixture.battery.ReadPowerState();
    CHECK(fixture.battery.IsDirty());
  }
}

int main() {
  printf("battery controller boot\n");
  bootOnBatteryStartsTheRestoredDischarge();
  return FinishTests();
}
