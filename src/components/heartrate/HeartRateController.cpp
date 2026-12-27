#include "components/heartrate/HeartRateController.h"
#include <components/heartrate/Ppg.h>
#include <heartratetask/HeartRateTask.h>
#include <systemtask/SystemTask.h>
#include <algorithm>
#include <cstdlib>

using namespace Pinetime::Controllers;

namespace {
  // Stack-only RAII keeps every early return balanced. A null mutex or a failed take fails closed:
  // publications and state changes do not proceed without the synchronization they require.
  class ControllerLock {
  public:
    explicit ControllerLock(SemaphoreHandle_t mutex) : mutex {mutex} {
      if (mutex != nullptr) {
        locked = xSemaphoreTake(mutex, portMAX_DELAY) == pdTRUE;
      }
    }

    ~ControllerLock() {
      if (locked) {
        xSemaphoreGive(mutex);
      }
    }

    ControllerLock(const ControllerLock&) = delete;
    ControllerLock& operator=(const ControllerLock&) = delete;

    bool IsLocked() const {
      return locked;
    }

  private:
    SemaphoreHandle_t mutex;
    bool locked = false;
  };
}

HeartRateController::HeartRateController() : mutex {xSemaphoreCreateMutex()} {
}

uint32_t HeartRateController::Generation() const {
  ControllerLock lock {mutex};
  return lock.IsLocked() ? acquisitionGeneration : 0;
}

HeartRateController::States HeartRateController::State() const {
  ControllerLock lock {mutex};
  return lock.IsLocked() ? state : States::Stopped;
}

uint8_t HeartRateController::HeartRate() const {
  ControllerLock lock {mutex};
  return lock.IsLocked() ? heartRate : 0;
}

bool HeartRateController::LiveHeartRate(uint8_t& out) const {
  ControllerLock lock {mutex};
  if (!lock.IsLocked() || state != States::Running || heartRate == 0) {
    return false;
  }
  out = heartRate;
  return true;
}

uint8_t HeartRateController::Uncertainty() const {
  ControllerLock lock {mutex};
  return lock.IsLocked() ? uncertainty : 0;
}

bool HeartRateController::IsConverged() const {
  ControllerLock lock {mutex};
  return lock.IsLocked() && heartRate > 0 && uncertainty > 0 && uncertainty <= convergedUncertainty &&
         convergedWindowCount >= convergedWindowsRequired;
}

void HeartRateController::Update(HeartRateController::States newState,
                                 uint8_t heartRate,
                                 uint8_t uncertainty,
                                 uint32_t generation,
                                 uint32_t windowSerial) {
  bool notify = false;
  HeartRateService* serviceToNotify = nullptr;
  uint8_t heartRateToNotify = 0;
  {
    ControllerLock lock {mutex};
    if (!lock.IsLocked()) {
      return;
    }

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

    const bool settled =
      newState == States::Running && heartRate > 0 && uncertainty > 0 && uncertainty <= convergedUncertainty;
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
        notify = true;
        serviceToNotify = service;
        heartRateToNotify = heartRate;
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

  // NimBLE allocation and notification stay outside the controller lock.
  if (notify) {
    serviceToNotify->OnNewHeartRateValue(heartRateToNotify);
  }
}

uint8_t HeartRateController::EpochReading() const {
  std::array<uint8_t, epochReadingCapacity> sorted {};
  uint8_t count = 0;
  {
    ControllerLock lock {mutex};
    if (!lock.IsLocked()) {
      return 0;
    }
    count = epochReadingCount;
    sorted = epochReadings;
  }

  if (count < epochMinReadings) {
    return 0;
  }
  // nth_element reorders the snapshot, not the live evidence, and an epoch asks more than once.
  const auto end = sorted.begin() + count;
  const auto middle = sorted.begin() + count / 2;
  std::nth_element(sorted.begin(), middle, end);
  const int median = *middle;

  int agreeing = 0;
  for (auto it = sorted.begin(); it != end; ++it) {
    if (std::abs(static_cast<int>(*it) - median) <= epochAgreeBpm) {
      agreeing++;
    }
  }
  if (agreeing * 100 < epochAgreePercent * static_cast<int>(count)) {
    return 0;
  }
  return static_cast<uint8_t>(median);
}

void HeartRateController::ClearEpochReadings() {
  ControllerLock lock {mutex};
  if (!lock.IsLocked()) {
    return;
  }
  acquisitionGeneration++;
  epochReadingCount = 0;
  lastEpochWindowSerial = 0;
}

HeartRateController::Shown HeartRateController::ShownAt(uint32_t nowUtc) const {
  ControllerLock lock {mutex};
  if (!lock.IsLocked()) {
    return {0, Freshness::None};
  }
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

void HeartRateController::NoteKnownReading(uint8_t bpm, uint32_t utcSeconds) {
  ControllerLock lock {mutex};
  if (!lock.IsLocked()) {
    return;
  }
  if (bpm > 0) {
    knownHeartRate = bpm;
    knownAt = utcSeconds;
  }
}

void HeartRateController::ResetLocked(States newState) {
  acquisitionGeneration++;
  state = newState;
  // Whatever the last run left behind is not this run's reading, and must not be taken for one
  // before the sensor has said anything.
  heartRate = 0;
  uncertainty = 0;
  convergedWindowCount = 0;
}

void HeartRateController::Start() {
  Pinetime::Applications::HeartRateTask* taskToNotify = nullptr;
  {
    ControllerLock lock {mutex};
    if (!lock.IsLocked()) {
      return;
    }
    ResetLocked(States::NotEnoughData);
    taskToNotify = task;
  }
  if (taskToNotify != nullptr) {
    taskToNotify->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StartMeasurement);
  }
}

void HeartRateController::Stop() {
  Pinetime::Applications::HeartRateTask* taskToNotify = nullptr;
  {
    ControllerLock lock {mutex};
    if (!lock.IsLocked()) {
      return;
    }
    ResetLocked(States::Stopped);
    taskToNotify = task;
  }
  if (taskToNotify != nullptr) {
    taskToNotify->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StopMeasurement);
  }
}

void HeartRateController::SetHeartRateTask(Pinetime::Applications::HeartRateTask* task) {
  ControllerLock lock {mutex};
  if (lock.IsLocked()) {
    this->task = task;
  }
}

void HeartRateController::SetService(Pinetime::Controllers::HeartRateService* service) {
  ControllerLock lock {mutex};
  if (lock.IsLocked()) {
    this->service = service;
  }
}

void HeartRateController::SetWearerWatching(bool watching) {
  ControllerLock lock {mutex};
  if (lock.IsLocked()) {
    wearerWatching = watching;
  }
}

bool HeartRateController::IsWearerWatching() const {
  ControllerLock lock {mutex};
  return lock.IsLocked() && wearerWatching;
}
