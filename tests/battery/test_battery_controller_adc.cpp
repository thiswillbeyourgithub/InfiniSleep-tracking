#include "controller_fixture.h"

using namespace BatteryControllerTest;

namespace {
  void sampleErrorDoesNotLeaveTheAdcBusyForever() {
    printf("an ADC sample error releases the controller for the next measurement\n");
    FS fs;
    Fixture fixture(fs);
    fixture.SetPower(false, false);

    TestSaadc::SampleResult() = -5;
    fixture.battery.MeasureVoltage();
    CHECK(TestSaadc::SampleCalls() == 1);

    TestSaadc::SampleResult() = 0;
    TestSaadc::NextRaw() = restingRaw;
    fixture.battery.MeasureVoltage();
    CHECK(TestSaadc::SampleCalls() == 2);
    CHECK(TestSaadc::UninitCalls() >= 1);
  }
}

int main() {
  printf("battery controller ADC\n");
  sampleErrorDoesNotLeaveTheAdcBusyForever();
  return FinishTests();
}
