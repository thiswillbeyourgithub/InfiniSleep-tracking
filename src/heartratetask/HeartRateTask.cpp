#include "heartratetask/HeartRateTask.h"
#include <drivers/Hrs3300.h>
#include <components/heartrate/HeartRateController.h>
#include <nrf_log.h>

using namespace Pinetime::Applications;

namespace {
  // The sensor needs 100 milliseconds to settle after power changes. FreeRTOS ticks are not
  // milliseconds on the watch, so convert once and share the delay between both power transitions.
  constexpr TickType_t sensorSettleDelay = pdMS_TO_TICKS(100);
}

HeartRateTask::HeartRateTask(Drivers::Hrs3300& heartRateSensor, Controllers::HeartRateController& controller)
  : heartRateSensor {heartRateSensor}, controller {controller} {
}

void HeartRateTask::Start() {
  messageQueue = xQueueCreate(10, sizeof(Messages));
  if (messageQueue == nullptr) {
    APP_ERROR_HANDLER(NRF_ERROR_NO_MEM);
    return;
  }
  controller.SetHeartRateTask(this);

  if (pdPASS != xTaskCreate(HeartRateTask::Process, "Heartrate", 500, this, 0, &taskHandle)) {
    APP_ERROR_HANDLER(NRF_ERROR_NO_MEM);
  }
}

void HeartRateTask::Process(void* instance) {
  auto* app = static_cast<HeartRateTask*>(instance);
  app->Work();
}

void HeartRateTask::Work() {
  while (true) {
    Messages msg;
    // Only a running measurement needs a sampling timeout. Otherwise sleep until a message arrives:
    // polling while idle wastes power, and ppg.deltaTms is milliseconds rather than FreeRTOS ticks.
    TickType_t delay = portMAX_DELAY;
    if (state == States::Running && measurementStarted) {
      delay = pdMS_TO_TICKS(ppg.deltaTms);
    }

    if (xQueueReceive(messageQueue, &msg, delay)) {
      switch (msg) {
        case Messages::GoToSleep:
          StopMeasurement();
          state = States::Idle;
          break;
        case Messages::WakeUp:
          state = States::Running;
          if (measurementStarted) {
            StartMeasurement();
          }
          break;
        case Messages::StartMeasurement:
          if (measurementStarted) {
            break;
          }
          StartMeasurement();
          measurementStarted = true;
          break;
        case Messages::StopMeasurement:
          if (!measurementStarted) {
            break;
          }
          StopMeasurement();
          measurementStarted = false;
          break;
      }
    }

    const uint32_t generation = controller.Generation();
    // GoToSleep powers the sensor down but deliberately leaves measurementStarted set, so WakeUp can
    // resume the wearer's measurement. The state check keeps that preserved request from reading the
    // disabled sensor once more on the way to sleep.
    if (state == States::Running && measurementStarted) {
      Drivers::Hrs3300::PackedHrsAls sensorData {};
      if (!heartRateSensor.ReadHrsAls(sensorData)) {
        // No sample means no new PPG window. Invalidate the old publication rather than decoding
        // an untouched buffer or leaving its previous value marked as live.
        controller.Update(Controllers::HeartRateController::States::NotEnoughData, 0, 0, generation, ppg.WindowSerial());
        continue;
      }
      int8_t ambient = ppg.Preprocess(sensorData.hrs, sensorData.als);
      if (ambient > 0) {
        ppg.Reset(true);
        controller.Update(Controllers::HeartRateController::States::NotEnoughData, 0, 0, generation, ppg.WindowSerial());
        continue;
      }

      // Every window rather than at the start of a measurement, since the screen can come on or go
      // off halfway through one, and the window should be judged by who is watching when it closes.
      ppg.SetArtifactRejection(!controller.IsWearerWatching());
      const int bpm = ppg.HeartRate();
      switch (ppg.Status()) {
        case Controllers::Ppg::WindowStatus::NoWindow:
          // No new estimate was due. Keep the last publication rather than treating this as a reject.
          break;
        case Controllers::Ppg::WindowStatus::Valid:
          controller.Update(Controllers::HeartRateController::States::Running, bpm, ppg.Uncertainty(), generation, ppg.WindowSerial());
          break;
        case Controllers::Ppg::WindowStatus::Invalid:
        case Controllers::Ppg::WindowStatus::Artifact:
        case Controllers::Ppg::WindowStatus::HeldBack:
          // This window did not confirm the old value. Clear it instead of leaving a stale positive
          // value marked Live or adding the old value to the epoch again.
          controller.Update(Controllers::HeartRateController::States::NotEnoughData, 0, 0, generation, ppg.WindowSerial());
          break;
      }
    }
  }
}

void HeartRateTask::PushMessage(HeartRateTask::Messages msg) {
  // Every caller is a task: the display, SystemTask, or the controller on their behalf. Using the
  // ISR API here corrupts the queue bookkeeping on some FreeRTOS ports.
  if (messageQueue == nullptr) {
    APP_ERROR_HANDLER(NRF_ERROR_NO_MEM);
    return;
  }
  if (xQueueSend(messageQueue, &msg, portMAX_DELAY) != pdPASS) {
    // A full queue cannot fail with an infinite wait. Reaching this branch therefore means the
    // queue or scheduler is broken; continuing would silently lose a start, stop, sleep or wake.
    APP_ERROR_HANDLER(NRF_ERROR_NO_MEM);
  }
}

void HeartRateTask::StartMeasurement() {
  heartRateSensor.Enable();
  ppg.Reset(true);
  vTaskDelay(sensorSettleDelay);
}

void HeartRateTask::StopMeasurement() {
  heartRateSensor.Disable();
  ppg.Reset(true);
  vTaskDelay(sensorSettleDelay);
}
