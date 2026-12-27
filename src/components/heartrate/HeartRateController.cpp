#include "components/heartrate/HeartRateController.h"
#include <components/heartrate/Ppg.h>
#include <heartratetask/HeartRateTask.h>
#include <systemtask/SystemTask.h>
#include <algorithm>
#include <cstdlib>

using namespace Pinetime::Controllers;

void HeartRateController::Update(HeartRateController::States newState,
                                 uint8_t heartRate,
                                 uint8_t uncertainty,
                                 uint32_t generation,
                                 uint32_t windowSerial) {
  // A sensor cycle can finish after ClearEpochReadings(), Start() or Stop(). Its generation rejects
  // it before it can touch either the publication or the serial floor, including after a Stop/Start
  // pair has reopened the controller with a new generation.
  if (generation != acquisitionGeneration) {
    return;
  }
  if (windowSerial < lastWindowSerial) {
    return;
  }
  const bool newWindow = windowSerial > lastWindowSerial;
  if (newWindow) {
    lastWindowSerial = windowSerial;
  }

  // Stopped means nobody has a measurement running, so this sample belongs to one that has already
  // ended: the heart rate task reads the sensor on its own schedule and can finish a cycle after
  // Stop() has been called but before it has taken the message off its queue. Letting that through
  // puts the state back to Running behind the back of whoever stopped it, which leaves a watch face
  // showing the reading for hours and, worse, leaves anything asking the controller who owns the
  // sensor with a permanently wrong answer.
  if (state == States::Stopped) {
    return;
  }

  const bool settled = newState == States::Running && heartRate > 0 && uncertainty > 0 && uncertainty <= convergedUncertainty;
  // A repeated settled delivery is not new evidence and cannot replace the value its serial brought.
  // A rejection or coarse estimate with the same serial still matters: an ambient reset can happen
  // between two full windows without advancing the PPG serial.
  if (!newWindow && settled) {
    return;
  }

  this->state = newState;
  this->uncertainty = uncertainty;
  if (this->heartRate != heartRate) {
    this->heartRate = heartRate;
    if (wearerWatching && service != nullptr) {
      service->OnNewHeartRateValue(heartRate);
    }
  }

  if (settled) {
    if (newWindow && convergedWindowCount < convergedWindowsRequired) {
      convergedWindowCount++;
    }
  } else {
    convergedWindowCount = 0;
  }

  // Consecutive full windows share 59 of 64 samples. Append only windows whose serials are far
  // enough apart to share none, so the agreement vote counts acquisitions rather than deliveries.
  if (settled && newWindow && epochReadingCount < epochReadingCapacity &&
      (epochReadingCount == 0 || windowSerial - lastEpochWindowSerial >= Ppg::independentWindowStride)) {
    epochReadings[epochReadingCount++] = heartRate;
    lastEpochWindowSerial = windowSerial;
  }
}

uint8_t HeartRateController::EpochReading() const {
  if (epochReadingCount < epochMinReadings) {
    return 0;
  }
  // A copy, since nth_element reorders, and an epoch asks more than once.
  std::array<uint8_t, epochReadingCapacity> sorted = epochReadings;
  const auto end = sorted.begin() + epochReadingCount;
  const auto middle = sorted.begin() + epochReadingCount / 2;
  std::nth_element(sorted.begin(), middle, end);
  const int median = *middle;

  int agreeing = 0;
  for (auto it = sorted.begin(); it != end; ++it) {
    if (std::abs(static_cast<int>(*it) - median) <= epochAgreeBpm) {
      agreeing++;
    }
  }
  if (agreeing * 100 < epochAgreePercent * static_cast<int>(epochReadingCount)) {
    return 0;
  }
  return static_cast<uint8_t>(median);
}

HeartRateController::Shown HeartRateController::ShownAt(uint32_t nowUtc) const {
  // A measurement between readings, or still converging, falls back to the last known reading
  // rather than blanking a number the wearer was looking at a moment ago.
  if (state == States::Running && heartRate > 0) {
    return {heartRate, Freshness::Live};
  }
  if (knownHeartRate == 0) {
    return {0, Freshness::None};
  }
  const uint32_t age = nowUtc > knownAt ? nowUtc - knownAt : 0;
  if (age < recentSeconds) {
    return {knownHeartRate, Freshness::Recent};
  }
  if (age < agingSeconds) {
    return {knownHeartRate, Freshness::Aging};
  }
  return {knownHeartRate, Freshness::Old};
}

void HeartRateController::Start() {
  acquisitionGeneration++;
  state = States::NotEnoughData;
  // Whatever the last run left behind is not this run's reading, and must not be taken for one
  // before the sensor has said anything.
  heartRate = 0;
  uncertainty = 0;
  convergedWindowCount = 0;
  if (task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StartMeasurement);
  }
}

void HeartRateController::Stop() {
  acquisitionGeneration++;
  state = States::Stopped;
  heartRate = 0;
  uncertainty = 0;
  convergedWindowCount = 0;
  if (task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StopMeasurement);
  }
}

void HeartRateController::SetHeartRateTask(Pinetime::Applications::HeartRateTask* task) {
  this->task = task;
}

void HeartRateController::SetService(Pinetime::Controllers::HeartRateService* service) {
  this->service = service;
}
