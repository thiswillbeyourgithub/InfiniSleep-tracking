// ThreadSanitizer harness for the controller fields shared by the heart rate, system, display and
// BLE tasks. Run through run-races.sh; TSan cannot be combined with the ASan build in run.sh.

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include "components/heartrate/HeartRateController.h"

using Pinetime::Controllers::HeartRateController;
using States = HeartRateController::States;

namespace {
  constexpr int epochIterations = 20000;
  constexpr int stopIterations = 100;

  int RaceEpochReads() {
    HeartRateController controller;
    controller.Start();
    std::atomic<bool> go {false};
    std::atomic<int> badReadings {0};

    std::thread producer([&]() {
      while (!go.load(std::memory_order_acquire)) {
      }
      for (int idx = 1; idx <= epochIterations; idx++) {
        const uint32_t generation = controller.Generation();
        controller.Update(States::Running, 60 + (idx % 5), 5, generation, idx);
      }
    });
    std::thread consumer([&]() {
      while (!go.load(std::memory_order_acquire)) {
      }
      for (int idx = 0; idx < epochIterations; idx++) {
        controller.ClearEpochReadings();
        const int heartRate = controller.EpochReading();
        if (heartRate != 0 && (heartRate < 60 || heartRate > 64)) {
          badReadings.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });

    go.store(true, std::memory_order_release);
    producer.join();
    consumer.join();
    printf("epoch race: %d readings outside {0, 60..64}\n", badReadings.load());
    return badReadings.load() == 0 ? 0 : 1;
  }

  int RaceStop() {
    int failures = 0;
    for (int idx = 0; idx < stopIterations; idx++) {
      HeartRateController controller;
      controller.Start();
      const uint32_t generation = controller.Generation();
      std::atomic<bool> go {false};

      std::thread stopper([&]() {
        while (!go.load(std::memory_order_acquire)) {
        }
        controller.Stop();
      });
      std::thread producer([&]() {
        while (!go.load(std::memory_order_acquire)) {
        }
        controller.Update(States::Running, 70, 5, generation, 1);
      });

      go.store(true, std::memory_order_release);
      stopper.join();
      producer.join();
      if (controller.State() != States::Stopped || controller.HeartRate() != 0) {
        failures++;
      }
    }
    printf("stop race: %d of %d runs ended outside Stopped with no reading\n", failures, stopIterations);
    return failures == 0 ? 0 : 1;
  }
}

int main(int argc, char** argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s epoch|stop\n", argv[0]);
    return 2;
  }
  const std::string test = argv[1];
  if (test == "epoch") {
    return RaceEpochReads();
  }
  if (test == "stop") {
    return RaceStop();
  }
  fprintf(stderr, "unknown test: %s\n", argv[1]);
  return 2;
}
