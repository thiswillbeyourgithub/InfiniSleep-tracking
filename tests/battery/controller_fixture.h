#pragma once

#include <cstdint>
#include <cstdio>

#include "components/battery/BatteryController.h"
#include "drivers/PinMap.h"
#include "hal/nrf_gpio.h"
#include "drivers/include/nrfx_saadc.h"

using Pinetime::Controllers::Battery;
using Pinetime::Controllers::FS;
using Pinetime::System::SystemTask;

static int failures = 0;

#define CHECK(cond)                                                                                                                        \
  do {                                                                                                                                     \
    if (!(cond)) {                                                                                                                         \
      printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                                                                             \
      failures++;                                                                                                                          \
    }                                                                                                                                      \
  } while (0)

namespace BatteryControllerTest {
  constexpr const char* curvePath = "/battery_curve.dat";
  constexpr int fullChargeRaw = 896;        // 4200 mV through the watch's divider and ADC
  constexpr int higherTerminationRaw = 912; // 4275 mV
  constexpr int restingRaw = 832;           // 3900 mV

  inline void ResetHardware() {
    TestClock::Ticks() = 0;
    TestGpio::Reset();
    TestSaadc::Reset();
  }

  struct Fixture {
    FS& fs;
    SystemTask task;
    Battery battery;

    explicit Fixture(FS& fs) : fs {fs} {
      ResetHardware();
      battery.Register(&task);
      battery.Init(fs);
    }

    void SetPower(bool present, bool charging) {
      TestGpio::Set(Pinetime::PinMap::PowerPresent, present ? 0 : 1);
      TestGpio::Set(Pinetime::PinMap::Charging, charging ? 0 : 1);
    }

    void Sample(int raw) {
      TestSaadc::NextRaw() = static_cast<nrf_saadc_value_t>(raw);
      TestSaadc::SampleResult() = 0;
      TestSaadc::CompleteSynchronously() = true;
      battery.MeasureVoltage();
    }

    void AdvanceSeconds(uint32_t seconds) {
      TestClock::Ticks() += seconds * configTICK_RATE_HZ;
    }
  };

  inline void MakeDirtyTermination(Fixture& fixture, int raw = fullChargeRaw) {
    // VBUS present with CHG inactive is the controller's current full-charge indication.
    fixture.SetPower(true, false);
    fixture.Sample(raw);
    fixture.SetPower(false, false);
    fixture.battery.ReadPowerState();
  }

  inline void SaveTermination(FS& fs, int raw = fullChargeRaw) {
    Fixture fixture(fs);
    MakeDirtyTermination(fixture, raw);
    CHECK(fixture.battery.IsDirty());
    fixture.battery.Flush();
    CHECK(!fixture.battery.IsDirty());
    CHECK(fs.files.find(curvePath) != fs.files.end());
  }

  inline int FinishTests() {
    if (failures == 0) {
      printf("  all checks passed\n");
      return 0;
    }
    printf("  %d check(s) failed\n", failures);
    return 1;
  }
}
