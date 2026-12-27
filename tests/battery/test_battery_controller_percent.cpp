#include "controller_fixture.h"

using namespace BatteryControllerTest;

namespace {
  constexpr int highRaw = 811;    // about 3804 mV and 40 percent on the reference curve
  constexpr int dipRaw = 798;     // 3740 mV and 22 percent
  constexpr int chargedRaw = 832; // 3900 mV and 65 percent

  uint8_t ComputedPercent(const Fixture& fixture) {
    // These fixtures have no credible termination, so the controller's curve is untrained and its
    // calibration is the identity. An independent untrained curve exposes the newly computed value
    // even when the controller correctly withholds it from PercentRemaining().
    Pinetime::Controllers::LearnedCurve curve;
    return curve.Percent(fixture.battery.Voltage());
  }

  void dipRecoveryNeedsThreeHigherSamples() {
    printf("a load dip recovers only on the third consecutive higher reading\n");
    FS fs;
    Fixture fixture(fs);
    fixture.SetPower(false, false);
    fixture.Sample(highRaw);
    const uint8_t high = fixture.battery.PercentRemaining();
    CHECK(high == ComputedPercent(fixture));

    fixture.Sample(dipRaw);
    const uint8_t low = fixture.battery.PercentRemaining();
    CHECK(low == ComputedPercent(fixture));
    CHECK(low < high);

    fixture.Sample(highRaw);
    CHECK(ComputedPercent(fixture) == high);
    CHECK(fixture.battery.PercentRemaining() == low);
    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == low);
    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == high);

    // The downward direction remains immediate after the filtered recovery.
    fixture.Sample(dipRaw);
    CHECK(fixture.battery.PercentRemaining() == low);
  }

  void anEqualReadingRestartsTheRecoveryCount() {
    printf("an equal reading interrupts the consecutive recovery count\n");
    FS fs;
    Fixture fixture(fs);
    fixture.SetPower(false, false);
    fixture.Sample(highRaw);
    const uint8_t high = fixture.battery.PercentRemaining();
    fixture.Sample(dipRaw);
    const uint8_t low = fixture.battery.PercentRemaining();

    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == low);
    fixture.Sample(dipRaw);
    CHECK(fixture.battery.PercentRemaining() == low);

    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == low);
    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == low);
    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == high);
  }

  void aPowerTransitionRestartsTheRecoveryCount() {
    printf("a power transition prevents samples from different sessions being combined\n");
    FS fs;
    Fixture fixture(fs);
    fixture.SetPower(false, false);
    fixture.Sample(highRaw);
    const uint8_t high = fixture.battery.PercentRemaining();
    fixture.Sample(dipRaw);
    const uint8_t low = fixture.battery.PercentRemaining();
    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == low);

    fixture.SetPower(true, true);
    fixture.battery.ReadPowerState();
    fixture.SetPower(false, false);
    fixture.battery.ReadPowerState();

    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == low);
    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == low);
    fixture.Sample(highRaw);
    CHECK(fixture.battery.PercentRemaining() == high);
  }

  void aShortChargeIsRecoveredWithoutAPoweredSample() {
    printf("a charge between ADC samples is accepted after consistent discharging readings\n");
    FS fs;
    Fixture fixture(fs);
    fixture.SetPower(false, false);
    fixture.Sample(highRaw);
    const uint8_t before = fixture.battery.PercentRemaining();

    // The charge begins and ends without an ADC conversion. The first reading afterwards sees the
    // higher resting voltage, but one reading alone must not undo the discharge ratchet.
    fixture.SetPower(true, true);
    fixture.battery.ReadPowerState();
    fixture.SetPower(false, false);
    fixture.battery.ReadPowerState();

    fixture.Sample(chargedRaw);
    const uint8_t charged = ComputedPercent(fixture);
    CHECK(charged > before);
    CHECK(fixture.battery.PercentRemaining() == before);
    fixture.Sample(chargedRaw);
    CHECK(fixture.battery.PercentRemaining() == before);
    fixture.Sample(chargedRaw);
    CHECK(fixture.battery.PercentRemaining() == charged);
  }

  void poweredIncreasesRemainImmediate() {
    printf("an increase while actively charging is still published immediately\n");
    FS fs;
    Fixture fixture(fs);
    fixture.SetPower(false, false);
    fixture.Sample(highRaw);
    const uint8_t before = fixture.battery.PercentRemaining();

    fixture.SetPower(true, true);
    fixture.battery.ReadPowerState();
    fixture.Sample(chargedRaw);
    CHECK(ComputedPercent(fixture) > before);
    CHECK(fixture.battery.PercentRemaining() == ComputedPercent(fixture));
  }
}

int main() {
  printf("battery controller percent\n");
  dipRecoveryNeedsThreeHigherSamples();
  anEqualReadingRestartsTheRecoveryCount();
  aPowerTransitionRestartsTheRecoveryCount();
  aShortChargeIsRecoveredWithoutAPoweredSample();
  poweredIncreasesRemainImmediate();
  return FinishTests();
}
