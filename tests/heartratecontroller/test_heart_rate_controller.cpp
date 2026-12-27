// Host harness for HeartRateController, the one place that sees every reading the heart rate task
// publishes.
//
// Exists for EpochReading(). An activity epoch used to read HeartRate() once, at the end of its
// settle window, and a single bad window just before that instant makes the task publish Running
// with 0, which cost the epoch its whole reading. Then it kept the last settled reading, which a
// few seconds of arm swing or footsteps settle as readily as a pulse. What the epoch needs is what
// the readings of its whole window agree on, and whether they agree is a matter of the order and
// the values updates arrive with, which a wrist cannot reproduce on demand and a test can.

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include "components/heartrate/HeartRateController.h"
#include "components/heartrate/Ppg.h"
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

    void UpdateWithGeneration(States newState, uint8_t bpm, uint8_t uncertainty, uint32_t generation, uint32_t windowSerial) {
      controller.Update(newState, bpm, uncertainty, generation, windowSerial);
    }

    void UpdateAt(States newState, uint8_t bpm, uint8_t uncertainty, uint32_t windowSerial) {
      UpdateWithGeneration(newState, bpm, uncertainty, controller.Generation(), windowSerial);
    }

    void Update(States newState, uint8_t bpm, uint8_t uncertainty) {
      UpdateAt(newState, bpm, uncertainty, nextWindowSerial++);
    }

    // `count` settled readings whose full windows share no samples with their neighbours.
    void Settled(uint8_t bpm, int count) {
      for (int idx = 0; idx < count; idx++) {
        UpdateAt(States::Running, bpm, 5, nextWindowSerial);
        nextWindowSerial += Ppg::independentWindowStride;
      }
    }

    uint32_t nextWindowSerial = 1;
  };

  constexpr int enough = HeartRateController::epochMinReadings;
}

int main() {
  setbuf(stdout, nullptr);
  printf("Convergence needs several full windows, not the first one\n");
  {
    Fixture f;
    f.Update(States::Running, 64, 5);
    CHECK(!f.controller.IsConverged());
    f.Update(States::Running, 64, 5);
    CHECK(!f.controller.IsConverged());
    f.Update(States::Running, 64, 5);
    CHECK(f.controller.IsConverged());
    // A coarse half-window estimate breaks the run of full-window evidence.
    f.Update(States::Running, 64, 10);
    CHECK(!f.controller.IsConverged());
    f.Update(States::Running, 64, 5);
    f.Update(States::Running, 64, 5);
    CHECK(!f.controller.IsConverged());
    f.Update(States::Running, 64, 5);
    CHECK(f.controller.IsConverged());
    // A rejected window does the same.
    f.Update(States::NotEnoughData, 0, 0);
    CHECK(!f.controller.IsConverged());
  }

  printf("Only a new window serial extends convergence\n");
  {
    Fixture f;
    f.UpdateAt(States::Running, 64, 5, 1);
    f.UpdateAt(States::Running, 64, 5, 1);
    f.UpdateAt(States::Running, 64, 5, 1);
    CHECK(!f.controller.IsConverged());
    f.UpdateAt(States::Running, 64, 5, 2);
    CHECK(!f.controller.IsConverged());
    f.UpdateAt(States::Running, 64, 5, 3);
    CHECK(f.controller.IsConverged());
    // A repeated delivery cannot replace the value behind an already converged serial.
    f.UpdateAt(States::Running, 120, 5, 3);
    CHECK(f.controller.HeartRate() == 64);
    CHECK(f.controller.IsConverged());
    // The same serial can still report that its acquisition was rejected or reset.
    f.UpdateAt(States::NotEnoughData, 0, 0, 3);
    CHECK(f.controller.HeartRate() == 0);
    CHECK(!f.controller.IsConverged());
    // Nor can an older window arrive late and overwrite a newer one.
    f.UpdateAt(States::Running, 80, 5, 2);
    CHECK(f.controller.HeartRate() == 0);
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

  printf("A BLE snapshot is live only while running with a value\n");
  {
    Fixture f;
    uint8_t reading = 99;
    CHECK(!f.controller.LiveHeartRate(reading));
    CHECK(reading == 99);
    // A coarse estimate is still the current measurement, but is not converged enough to log.
    f.Update(States::Running, 72, 10);
    CHECK(f.controller.LiveHeartRate(reading));
    CHECK(reading == 72);
    CHECK(!f.controller.IsConverged());
    f.Update(States::Running, 0, 0);
    reading = 99;
    CHECK(!f.controller.LiveHeartRate(reading));
    CHECK(reading == 99);
    f.Update(States::Running, 72, 5);
    f.controller.Stop();
    reading = 99;
    CHECK(!f.controller.LiveHeartRate(reading));
    CHECK(reading == 99);
  }

  printf("A bad window at the end of the epoch keeps the good readings before it\n");
  {
    Fixture f;
    f.Update(States::NotEnoughData, 0, 0);
    f.Update(States::Running, 64, 10);
    f.Settled(62, enough);
    // What HeartRateTask publishes when Ppg asks for a reset after a good window.
    f.Update(States::Running, 0, 0);
    // The snapshot the epoch used to take: nothing to record.
    CHECK(f.controller.HeartRate() == 0);
    CHECK(f.controller.EpochReading() == 62);
  }

  printf("A coarse estimate is not a settled reading\n");
  {
    Fixture f;
    // The half window estimate: Ppg reports it with the 10 bpm resolution of half a window.
    for (int idx = 0; idx < 2 * enough; idx++) {
      f.Update(States::Running, 64, 10);
    }
    CHECK(f.controller.HeartRate() == 64);
    CHECK(f.controller.EpochReading() == 0);
    // Windows that disagree by more than the bound are not settled either.
    for (int idx = 0; idx < 2 * enough; idx++) {
      f.Update(States::Running, 66, 12);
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

  printf("Twenty overlapping updates are not twenty independent readings\n");
  {
    Fixture f;
    for (int idx = 0; idx < 20; idx++) {
      f.Update(States::Running, 60, 5);
    }
    CHECK(f.controller.IsConverged());
    CHECK(f.controller.EpochReading() == 0);
    // Once distinct, non-overlapping windows arrive, the same rate can be accepted.
    f.Settled(60, enough);
    CHECK(f.controller.EpochReading() == 60);
  }

  printf("The median, not the last reading\n");
  {
    Fixture f;
    // A heart rate wandering within the bound, the last reading at its edge.
    for (uint8_t bpm : {60, 61, 62, 62, 63, 62, 61, 62, 63, 64}) {
      f.Settled(bpm, 1);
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
    f.Update(States::NotEnoughData, 0, 0);
    f.Update(States::NotEnoughData, 0, 0);
    CHECK(f.controller.EpochReading() == 0);
  }

  printf("A reading from before the epoch is not this epoch's\n");
  {
    Fixture f;
    f.Settled(70, enough);
    f.controller.Stop();
    f.controller.ClearEpochReadings();
    f.controller.Start();
    f.Update(States::NotEnoughData, 0, 0);
    CHECK(f.controller.EpochReading() == 0);
  }

  printf("An update after Stop is ignored, reading included\n");
  {
    Fixture f;
    f.controller.Stop();
    f.Settled(80, enough);
    CHECK(f.controller.EpochReading() == 0);
  }

  printf("An update captured before ClearEpochReadings is rejected\n");
  {
    Fixture f;
    f.Update(States::NotEnoughData, 0, 0);
    const uint32_t staleGeneration = f.controller.Generation();
    f.controller.ClearEpochReadings();
    CHECK(f.controller.Generation() != staleGeneration);
    f.UpdateWithGeneration(States::Running, 80, 5, staleGeneration, 100);
    CHECK(f.controller.State() == States::NotEnoughData);
    CHECK(f.controller.HeartRate() == 0);
    // The rejected serial must not move the floor against the new acquisition.
    f.Update(States::Running, 81, 5);
    CHECK(f.controller.HeartRate() == 81);
  }

  printf("An update captured before Start is rejected\n");
  {
    Fixture f;
    f.Update(States::NotEnoughData, 0, 0);
    const uint32_t staleGeneration = f.controller.Generation();
    f.controller.Start();
    CHECK(f.controller.Generation() != staleGeneration);
    f.UpdateWithGeneration(States::Running, 90, 5, staleGeneration, 100);
    CHECK(f.controller.State() == States::NotEnoughData);
    CHECK(f.controller.HeartRate() == 0);
    f.Update(States::Running, 91, 5);
    CHECK(f.controller.HeartRate() == 91);
  }

  printf("A pre-Stop update cannot revive an acquisition after Stop and Start\n");
  {
    Fixture f;
    f.Update(States::Running, 70, 5);
    const uint32_t staleGeneration = f.controller.Generation();
    f.controller.Stop();
    f.UpdateWithGeneration(States::Running, 110, 5, staleGeneration, 100);
    CHECK(f.controller.State() == States::Stopped);
    CHECK(f.controller.HeartRate() == 0);
    f.controller.Start();
    f.UpdateWithGeneration(States::Running, 120, 5, staleGeneration, 101);
    CHECK(f.controller.State() == States::NotEnoughData);
    CHECK(f.controller.HeartRate() == 0);
    CHECK(!f.controller.IsConverged());
    f.Update(States::Running, 71, 5);
    CHECK(f.controller.HeartRate() == 71);
    CHECK(!f.controller.IsConverged());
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
    f.Update(States::NotEnoughData, 0, 0);
    CHECK(f.controller.ShownAt(t + 65 * 60) == (HeartRateController::Shown {54, Freshness::Old}));
    // Its first reading takes over.
    f.Update(States::Running, 61, 10);
    CHECK(f.controller.ShownAt(t + 65 * 60) == (HeartRateController::Shown {61, Freshness::Live}));
    // A bad window publishes Running with 0: back to the known reading, not to "?".
    f.Update(States::Running, 0, 0);
    CHECK(f.controller.ShownAt(t + 65 * 60) == (HeartRateController::Shown {54, Freshness::Old}));
  }

  printf("Real PPG windows produce independent epoch evidence inside the settle period\n");
  {
    constexpr float sampleRate = 1000.0f / Ppg::deltaTms;
    constexpr float pi = 3.14159265358979f;
    Ppg ppg;
    HeartRateController controller;
    controller.ClearEpochReadings();
    controller.Start();
    float phase = 0.0f;
    int firstConvergedSample = -1;
    int firstEpochSample = -1;
    int firstEpochBpm = 0;
    for (int idx = 0; idx < 30 * 1000 / Ppg::deltaTms; idx++) {
      const uint32_t generation = controller.Generation();
      phase += 2.0f * pi * (72.0f / 60.0f) / sampleRate;
      const float value = 20000.0f + 200.0f * std::sin(phase) + 50.0f * std::sin(2.0f * phase + 0.7f);
      const int8_t ambient = ppg.Preprocess(static_cast<uint16_t>(value), 100);
      if (ambient > 0) {
        ppg.Reset(true);
        controller.Update(States::NotEnoughData, 0, 0, generation, ppg.WindowSerial());
        continue;
      }
      const int bpm = ppg.HeartRate();
      const Ppg::WindowStatus status = ppg.Status();
      if (status == Ppg::WindowStatus::Valid) {
        controller.Update(States::Running, bpm, ppg.Uncertainty(), generation, ppg.WindowSerial());
      } else if (status != Ppg::WindowStatus::NoWindow) {
        controller.Update(States::NotEnoughData, 0, 0, generation, ppg.WindowSerial());
      }
      if (firstConvergedSample < 0 && controller.IsConverged()) {
        firstConvergedSample = idx;
      }
      const int epochBpm = controller.EpochReading();
      if (firstEpochSample < 0 && epochBpm > 0) {
        firstEpochSample = idx;
        firstEpochBpm = epochBpm;
      }
    }
    const float convergedAt = firstConvergedSample < 0 ? -1.0f : (firstConvergedSample + 1) / sampleRate;
    const float epochAt = firstEpochSample < 0 ? -1.0f : (firstEpochSample + 1) / sampleRate;
    printf("  72 bpm: converged at %.1f s, four independent windows agree at %.1f s = %d bpm\n", convergedAt, epochAt, firstEpochBpm);
    CHECK(convergedAt >= 6.0f && convergedAt <= 9.0f);
    CHECK(epochAt >= 25.0f && epochAt <= 27.0f);
    CHECK(std::abs(firstEpochBpm - 72) <= 3);
  }

  printf("A missing BLE service does not crash a reading\n");
  {
    Fixture f {false};
    f.Update(States::Running, 64, 5);
    CHECK(f.controller.HeartRate() == 64);
  }

  printf("%s\n", failures == 0 ? "PASS" : "FAILED");
  return failures == 0 ? 0 : 1;
}
