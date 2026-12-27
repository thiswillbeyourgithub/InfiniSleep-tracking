#include "heartratetask/HeartRateTask.h"
#include <drivers/Hrs3300.h>
#include <components/heartrate/HeartRateController.h>
#include <nrf_log.h>

using namespace Pinetime::Applications;

HeartRateTask::HeartRateTask(Drivers::Hrs3300& heartRateSensor, Controllers::HeartRateController& controller)
  : heartRateSensor {heartRateSensor}, controller {controller} {
}

void HeartRateTask::Start() {
  messageQueue = xQueueCreate(10, 1);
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
    uint32_t delay;
    if (state == States::Running) {
      if (measurementStarted) {
        delay = ppg.deltaTms;
      } else {
        delay = 100;
      }
    } else {
      delay = portMAX_DELAY;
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
    if (measurementStarted) {
      auto sensorData = heartRateSensor.ReadHrsAls();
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
  BaseType_t xHigherPriorityTaskWoken = pdFALSE;
  xQueueSendFromISR(messageQueue, &msg, &xHigherPriorityTaskWoken);
  portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

void HeartRateTask::StartMeasurement() {
  heartRateSensor.Enable();
  ppg.Reset(true);
  vTaskDelay(100);
}

void HeartRateTask::StopMeasurement() {
  heartRateSensor.Disable();
  ppg.Reset(true);
  vTaskDelay(100);
}
