#include <cstdio>
#include <vector>

#include "heartratetask/HeartRateTask.h"
#include <components/heartrate/HeartRateController.h>
#include <drivers/Hrs3300.h>
#include <nrf_log.h>
#include <queue.h>

using Pinetime::Applications::HeartRateTask;
using Pinetime::Controllers::HeartRateController;
using Pinetime::Controllers::Ppg;
using Pinetime::Drivers::Hrs3300;

namespace {
  int failures = 0;

  void Check(bool condition, const char* expression, int line) {
    if (!condition) {
      std::printf("  FAIL line %d: %s\n", line, expression);
      failures++;
    }
  }

#define CHECK(condition) Check((condition), #condition, __LINE__)

  void ResetDoubles() {
    TestTasks::Delays().clear();
    TestTasks::CreateCalls() = 0;
    TestQueues::ReceiveSteps().clear();
    TestQueues::ReceiveDelays().clear();
    TestQueues::SentMessages().clear();
    TestQueues::SendWaits().clear();
    TestQueues::SendResult() = pdPASS;
    TestQueues::IsrSends() = 0;
    TestQueues::IsrYields() = 0;
    TestQueues::CreatedItemSize() = 0;
    TestQueues::FailCreation() = false;
    TestPpg::Steps().clear();
    TestPpg::Current() = {};
    TestPpg::UnexpectedReads() = 0;
    TestPpg::HeartRateCalls() = 0;
    TestPpg::ResetCalls() = 0;
    TestPpg::ArtifactRejection().clear();
    TestErrors::Codes().clear();
  }

  void Message(HeartRateTask::Messages message) {
    TestQueues::ReceiveSteps().push_back({true, static_cast<uint8_t>(message)});
  }

  void Timeout() {
    TestQueues::ReceiveSteps().push_back({false, 0});
  }

  void Sample(Ppg::WindowStatus status, uint8_t bpm, uint8_t uncertainty, uint32_t serial, int8_t ambient = 0) {
    TestPpg::Steps().push_back({ambient, bpm, uncertainty, status, serial});
  }

  void RunWork(HeartRateTask& task) {
    try {
      task.Work();
    } catch (const TestQueues::ExitLoop&) {
    }
  }

  void PrintDelays(const char* what, const std::vector<TickType_t>& delays) {
    std::printf("%s", what);
    for (TickType_t delay : delays) {
      std::printf(" %lu", static_cast<unsigned long>(delay));
    }
    std::printf("\n");
  }

  void SleepDoesNotSampleDisabledSensor() {
    std::printf("GoToSleep disables sampling but preserves the measurement for WakeUp\n");
    ResetDoubles();
    Hrs3300 sensor;
    HeartRateController controller;
    HeartRateTask task(sensor, controller);
    task.Start();

    Message(HeartRateTask::Messages::StartMeasurement);
    Sample(Ppg::WindowStatus::NoWindow, 0, 0, 1);
    Message(HeartRateTask::Messages::GoToSleep);
    RunWork(task);

    std::printf("  sensor reads=%d, unexpected PPG reads=%d\n", sensor.readCalls, TestPpg::UnexpectedReads());
    PrintDelays("  task delays:", TestTasks::Delays());
    PrintDelays("  receive delays:", TestQueues::ReceiveDelays());

    CHECK(sensor.readCalls == 1);
    CHECK(TestPpg::UnexpectedReads() == 0);
    CHECK(task.IsMeasuring());
    CHECK(sensor.enableCalls == 1);
    CHECK(sensor.disableCalls == 1);
    CHECK((TestTasks::Delays() == std::vector<TickType_t> {pdMS_TO_TICKS(100), pdMS_TO_TICKS(100)}));
    CHECK(TestQueues::ReceiveDelays().size() == 3);
    if (TestQueues::ReceiveDelays().size() == 3) {
      CHECK(TestQueues::ReceiveDelays()[0] == portMAX_DELAY);
      CHECK(TestQueues::ReceiveDelays()[1] == pdMS_TO_TICKS(Ppg::deltaTms));
      CHECK(TestQueues::ReceiveDelays()[2] == portMAX_DELAY);
    }
    CHECK(pdMS_TO_TICKS(100) == 102);
  }

  void PushMessageUsesTaskApiAndHandlesFailure() {
    std::printf("PushMessage uses a task queue send and handles failure\n");
    ResetDoubles();
    Hrs3300 sensor;
    HeartRateController controller;
    HeartRateTask task(sensor, controller);
    task.Start();
    TestQueues::SendResult() = pdFAIL;

    task.PushMessage(HeartRateTask::Messages::WakeUp);

    std::printf("  ISR sends=%d, error handlers=%zu\n", TestQueues::IsrSends(), TestErrors::Codes().size());
    CHECK(TestQueues::IsrSends() == 0);
    CHECK(TestQueues::IsrYields() == 0);
    CHECK(TestQueues::SentMessages() == std::vector<uint8_t> {static_cast<uint8_t>(HeartRateTask::Messages::WakeUp)});
    CHECK(TestQueues::SendWaits() == std::vector<TickType_t> {portMAX_DELAY});
    CHECK(TestErrors::Codes() == std::vector<int> {NRF_ERROR_NO_MEM});
    CHECK(TestQueues::CreatedItemSize() == sizeof(HeartRateTask::Messages));
  }

  void QueueCreationFailureIsHandled() {
    std::printf("queue creation failure is handled before task creation\n");
    ResetDoubles();
    TestQueues::FailCreation() = true;
    Hrs3300 sensor;
    HeartRateController controller;
    HeartRateTask task(sensor, controller);

    task.Start();

    CHECK(TestErrors::Codes() == std::vector<int> {NRF_ERROR_NO_MEM});
    CHECK(TestTasks::CreateCalls() == 0);
  }

  void PublicationCarriesGenerationAndWindowSerial() {
    std::printf("every publication path carries the captured generation and exact window serial\n");
    ResetDoubles();
    Hrs3300 sensor;
    HeartRateController controller;
    HeartRateTask task(sensor, controller);
    task.Start();

    Message(HeartRateTask::Messages::StartMeasurement);
    Sample(Ppg::WindowStatus::Valid, 72, 5, 41);
    Timeout();
    Sample(Ppg::WindowStatus::Invalid, 0, 0, 42);
    Timeout();
    Sample(Ppg::WindowStatus::Artifact, 0, 0, 43);
    Timeout();
    Sample(Ppg::WindowStatus::HeldBack, 0, 0, 44);
    Timeout();
    Sample(Ppg::WindowStatus::Valid, 99, 3, 45, 1);
    RunWork(task);

    const HeartRateController::States expectedStates[] = {HeartRateController::States::Running,
                                                           HeartRateController::States::NotEnoughData,
                                                           HeartRateController::States::NotEnoughData,
                                                           HeartRateController::States::NotEnoughData,
                                                           HeartRateController::States::NotEnoughData};
    CHECK(controller.updates.size() == 5);
    if (controller.updates.size() == 5) {
      for (size_t i = 0; i < controller.updates.size(); i++) {
        const auto& update = controller.updates[i];
        CHECK(update.state == expectedStates[i]);
        CHECK(update.generation == controller.generation);
        CHECK(update.windowSerial == 41 + i);
        if (i == 0) {
          CHECK(update.heartRate == 72);
          CHECK(update.uncertainty == 5);
        } else {
          CHECK(update.heartRate == 0);
          CHECK(update.uncertainty == 0);
        }
      }
    }
    CHECK(TestPpg::HeartRateCalls() == 4);
    CHECK((TestPpg::ArtifactRejection() == std::vector<bool> {true, true, true, true}));
  }

  void FailedAcquisitionInvalidatesWithoutReadingPpg() {
    std::printf("a failed sensor read invalidates the old value without processing PPG data\n");
    ResetDoubles();
    Hrs3300 sensor;
    sensor.readResults = {true, false};
    HeartRateController controller;
    HeartRateTask task(sensor, controller);
    task.Start();

    Message(HeartRateTask::Messages::StartMeasurement);
    Sample(Ppg::WindowStatus::Valid, 72, 5, 51);
    Timeout();
    RunWork(task);

    CHECK(sensor.readCalls == 2);
    CHECK(TestPpg::HeartRateCalls() == 1);
    CHECK(TestPpg::UnexpectedReads() == 0);
    CHECK(controller.updates.size() == 2);
    if (controller.updates.size() == 2) {
      CHECK(controller.updates[0].state == HeartRateController::States::Running);
      CHECK(controller.updates[0].heartRate == 72);
      CHECK(controller.updates[0].uncertainty == 5);
      CHECK(controller.updates[1].state == HeartRateController::States::NotEnoughData);
      CHECK(controller.updates[1].heartRate == 0);
      CHECK(controller.updates[1].uncertainty == 0);
      for (const auto& update : controller.updates) {
        CHECK(update.generation == controller.generation);
        CHECK(update.windowSerial == 51);
      }
    }
  }
}

int main() {
  SleepDoesNotSampleDisabledSensor();
  PushMessageUsesTaskApiAndHandlesFailure();
  QueueCreationFailureIsHandled();
  PublicationCarriesGenerationAndWindowSerial();
  FailedAcquisitionInvalidatesWithoutReadingPpg();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all passed\n");
  return 0;
}
