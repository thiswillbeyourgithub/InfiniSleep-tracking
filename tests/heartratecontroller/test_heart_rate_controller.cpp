// Host harness for HeartRateController, the one place that sees every reading the heart rate task
// publishes.
//
// Exists for EpochReading(). An activity epoch used to read HeartRate() once, at the end of its
// settle window, and a single bad window just before that instant makes the task publish Running
// with 0, which cost the epoch its whole reading. Then it kept the last settled reading, which a
// few seconds of arm swing or footsteps settle as readily as a pulse. What the epoch needs is what
// the readings of its whole window agree on, and whether they agree is a matter of the order and
// the values updates arrive with, which a wrist cannot reproduce on demand and a test can.

#include <cstdio>
#include <initializer_list>
#include "components/heartrate/HeartRateController.h"
#include "components/ble/HeartRateService.h"
#include "heartratetask/HeartRateTask.h"

using namespace Pinetime::Controllers;
using States = HeartRateController::States;

static int failures = 0;

#define CHECK(cond)                                                                                                                        \
  do {                                                                                                                                     \
    if (!(cond)) {                                                                                                                         \
      printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);                                                                              \
      failures++;                                                                                                                          \
    }                                                                                                                                      \
  } while (0)

namespace {
  struct Fixture {
    Pinetime::Applications::HeartRateTask task;
    HeartRateService service;
    HeartRateController controller;

    explicit Fixture(bool withService = true) {
      controller.SetHeartRateTask(&task);
      if (withService) {
        controller.SetService(&service);
      }
      controller.ClearEpochReadings();
      controller.Start();
    }

    // `count` settled readings, one per full window as the task publishes them.
    void Settled(uint8_t bpm, int count) {
      for (int idx = 0; idx < count; idx++) {
        controller.Update(States::Running, bpm, 5);
      }
    }
  };

  constexpr int enough = HeartRateController::epochMinReadings;
}

int main() {
  setbuf(stdout, nullptr);
  printf("Convergence needs several full windows, not the first one\n");
  {
    Fixture f;
    f.controller.Update(States::Running, 64, 5);
    CHECK(!f.controller.IsConverged());
    f.controller.Update(States::Running, 64, 5);
    CHECK(!f.controller.IsConverged());
    f.controller.Update(States::Running, 64, 5);
    CHECK(f.controller.IsConverged());
    // A coarse half-window estimate breaks the run of full-window evidence.
    f.controller.Update(States::Running, 64, 10);
    CHECK(!f.controller.IsConverged());
    f.controller.Update(States::Running, 64, 5);
    f.controller.Update(States::Running, 64, 5);
    CHECK(!f.controller.IsConverged());
    f.controller.Update(States::Running, 64, 5);
    CHECK(f.controller.IsConverged());
    // A rejected window does the same.
    f.controller.Update(States::NotEnoughData, 0, 0);
    CHECK(!f.controller.IsConverged());
  }

  printf("Start and Stop update the state even before a task is attached\n");
  {
    HeartRateController controller;
    controller.Start();
    CHECK(controller.State() == States::NotEnoughData);
    CHECK(controller.HeartRate() == 0);
    CHECK(controller.Uncertainty() == 0);
    controller.Stop();
    CHECK(controller.State() == States::Stopped);
  }

  printf("A bad window at the end of the epoch keeps the good readings before it\n");
  {
    Fixture f;
    f.controller.Update(States::NotEnoughData, 0, 0);
    f.controller.Update(States::Running, 64, 10);
    f.Settled(62, enough);
    // What HeartRateTask publishes when Ppg asks for a reset after a good window.
    f.controller.Update(States::Running, 0, 0);
    // The snapshot the epoch used to take: nothing to record.
    CHECK(f.controller.HeartRate() == 0);
    CHECK(f.controller.EpochReading() == 62);
  }

  printf("A coarse estimate is not a settled reading\n");
  {
    Fixture f;
    // The half window estimate: Ppg reports it with the 10 bpm resolution of half a window.
    for (int idx = 0; idx < 2 * enough; idx++) {
      f.controller.Update(States::Running, 64, 10);
    }
    CHECK(f.controller.HeartRate() == 64);
    CHECK(f.controller.EpochReading() == 0);
    // Windows that disagree by more than the bound are not settled either.
    for (int idx = 0; idx < 2 * enough; idx++) {
      f.controller.Update(States::Running, 66, 12);
    }
    CHECK(f.controller.EpochReading() == 0);
    f.Settled(63, enough);
    CHECK(f.controller.EpochReading() == 63);
  }

  printf("A few settled readings are not enough to agree on\n");
  {
    Fixture f;
    f.Settled(63, enough - 1);
    CHECK(f.controller.EpochReading() == 0);
    f.Settled(63, 1);
    CHECK(f.controller.EpochReading() == 63);
  }

  printf("The median, not the last reading\n");
  {
    Fixture f;
    // A heart rate wandering within the bound, the last reading at its edge.
    for (uint8_t bpm : {60, 61, 62, 62, 63, 62, 61, 62, 63, 64}) {
      f.Settled(bpm, 3);
    }
    f.Settled(66, 1);
    CHECK(f.controller.EpochReading() == 62);
  }

  printf("Readings at two rates do not agree, an octave apart or a step cadence away\n");
  {
    // The second harmonic winning half the windows.
    Fixture octave;
    octave.Settled(62, enough);
    octave.Settled(124, enough);
    CHECK(octave.controller.EpochReading() == 0);
    // A resting pulse, then a walk whose footsteps the sensor reads instead.
    Fixture walk;
    walk.Settled(70, enough);
    walk.Settled(108, enough);
    CHECK(walk.controller.EpochReading() == 0);
  }

  printf("A minority of stray readings is outvoted\n");
  {
    Fixture f;
    f.Settled(58, 3 * enough);
    // An arm swing settling a few windows on its own, under the 30% that may disagree.
    f.Settled(116, enough);
    CHECK(f.controller.EpochReading() == 58);
  }

  printf("Readings past the capacity are dropped, not written past the end\n");
  {
    Fixture f;
    f.Settled(55, HeartRateController::epochReadingCapacity);
    f.Settled(110, HeartRateController::epochReadingCapacity);
    CHECK(f.controller.EpochReading() == 55);
  }

  printf("Nothing converged means no reading\n");
  {
    Fixture f;
    f.controller.Update(States::NotEnoughData, 0, 0);
    f.controller.Update(States::NotEnoughData, 0, 0);
    CHECK(f.controller.EpochReading() == 0);
  }

  printf("A reading from before the epoch is not this epoch's\n");
  {
    Fixture f;
    f.Settled(70, enough);
    f.controller.Stop();
    f.controller.ClearEpochReadings();
    f.controller.Start();
    f.controller.Update(States::NotEnoughData, 0, 0);
    CHECK(f.controller.EpochReading() == 0);
  }

  printf("An update after Stop is ignored, reading included\n");
  {
    Fixture f;
    f.controller.Stop();
    f.Settled(80, enough);
    CHECK(f.controller.EpochReading() == 0);
  }

  printf("A watch face goes on showing the last known reading, aging as it goes\n");
  {
    using Freshness = HeartRateController::Freshness;
    constexpr uint32_t t = 1762600000;
    Fixture f;
    f.controller.Stop();
    // Nothing since boot.
    CHECK(f.controller.ShownAt(t) == (HeartRateController::Shown {0, Freshness::None}));
    // A background measurement logged 54, then gave the sensor back.
    f.controller.NoteKnownReading(54, t);
    CHECK(f.controller.ShownAt(t + 10 * 60) == (HeartRateController::Shown {54, Freshness::Recent}));
    CHECK(f.controller.ShownAt(t + 30 * 60) == (HeartRateController::Shown {54, Freshness::Aging}));
    CHECK(f.controller.ShownAt(t + 65 * 60) == (HeartRateController::Shown {54, Freshness::Old}));
    // The clock set back by the phone is not an age that wraps around.
    CHECK(f.controller.ShownAt(t - 3600) == (HeartRateController::Shown {54, Freshness::Recent}));
    // Nothing logged is not a reading to remember.
    f.controller.NoteKnownReading(0, t + 3600);
    CHECK(f.controller.ShownAt(t + 65 * 60) == (HeartRateController::Shown {54, Freshness::Old}));

    // A measurement still converging keeps the old number up rather than blanking it.
    f.controller.Start();
    f.controller.Update(States::NotEnoughData, 0, 0);
    CHECK(f.controller.ShownAt(t + 65 * 60) == (HeartRateController::Shown {54, Freshness::Old}));
    // Its first reading takes over.
    f.controller.Update(States::Running, 61, 10);
    CHECK(f.controller.ShownAt(t + 65 * 60) == (HeartRateController::Shown {61, Freshness::Live}));
    // A bad window publishes Running with 0: back to the known reading, not to "?".
    f.controller.Update(States::Running, 0, 0);
    CHECK(f.controller.ShownAt(t + 65 * 60) == (HeartRateController::Shown {54, Freshness::Old}));
  }

  printf("A missing BLE service does not crash a reading\n");
  {
    Fixture f {false};
    f.controller.Update(States::Running, 64, 5);
    CHECK(f.controller.HeartRate() == 64);
  }

  printf("%s\n", failures == 0 ? "PASS" : "FAILED");
  return failures == 0 ? 0 : 1;
}
