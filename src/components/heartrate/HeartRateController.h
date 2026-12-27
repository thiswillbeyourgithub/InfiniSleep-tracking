#pragma once

#include <array>
#include <cstdint>
#include <components/ble/HeartRateService.h>

namespace Pinetime {
  namespace Applications {
    class HeartRateTask;
  }

  namespace System {
    class SystemTask;
  }

  namespace Controllers {
    class HeartRateController {
    public:
      enum class States { Stopped, NotEnoughData, NoTouch, Running };

      HeartRateController() = default;
      void Start();
      void Stop();

      /// Identifies the current acquisition and epoch-evidence generation. The heart rate task
      /// captures this before a sensor cycle and returns it with that cycle's Update().
      uint32_t Generation() const {
        return acquisitionGeneration;
      }

      /// Applies one sensor-cycle publication. A generation older than Generation() is ignored before
      /// it can change the reading, convergence, epoch evidence or serial floor.
      void Update(States newState, uint8_t heartRate, uint8_t uncertainty, uint32_t generation, uint32_t windowSerial);

      void SetHeartRateTask(Applications::HeartRateTask* task);

      States State() const {
        return state;
      }

      uint8_t HeartRate() const {
        return heartRate;
      }

      /// Half width in bpm of the spread of the readings behind HeartRate(), or 0 when there is no
      /// reading.
      ///
      /// A measurement publishes a coarse estimate off half a window a few seconds in and tightens
      /// it as full windows arrive and agree, so the number on its own says nothing about how much
      /// signal is behind it. See Ppg::Uncertainty.
      uint8_t Uncertainty() const {
        return uncertainty;
      }

      /// Whether the reading is settled enough to stand on its own, rather than being shown as a
      /// range and kept out of the activity log, which EpochReading() and
      /// SystemTask::RecordManualHeartRate see to.
      ///
      /// The bound sits just under what half a window can resolve (Ppg::earlyDataLength, 10 bpm at
      /// the current window lengths), so a coarse estimate never passes for a settled reading.
      static constexpr uint8_t convergedUncertainty = 9;
      /// One full window can be a clean-looking arm swing or footstep. Require a short run of
      /// distinct full-window serials before manual logging treats the value as settled.
      static constexpr uint8_t convergedWindowsRequired = 3;

      bool IsConverged() const {
        return heartRate > 0 && uncertainty > 0 && uncertainty <= convergedUncertainty &&
               convergedWindowCount >= convergedWindowsRequired;
      }

      /// The heart rate a scheduled measurement settled on since ClearEpochReadings(), or 0 when
      /// its readings do not agree well enough to call it one.
      ///
      /// HeartRate() alone is a snapshot, and a poor one to sample at a fixed instant: after a good
      /// window, one bad window makes the task publish Running with 0 until the next good one lands
      /// a few seconds later. The first settled reading is not much better: an arm swing or a
      /// footstep is as clean and periodic as a pulse, and a few seconds of one settle just as well.
      /// So settled full windows are considered and the epoch takes their median, provided at least
      /// epochMinReadings independent ones came in and epochAgreePercent of them lie within
      /// epochAgreeBpm of it. Consecutive windows share 59 of 64 samples, so a window is appended
      /// only when its serial is at least Ppg::independentWindowStride beyond the previous one.
      /// Readings that disagree by more than that are either a heart rate still moving, after
      /// exercise, or something other than a heart rate; neither is a resting value worth logging,
      /// and the epoch measures longer or tries again instead.
      ///
      /// Settled only, because this is what goes into the activity log: the coarse estimate off
      /// half a window is a range of about 20 bpm. Kept here rather than in the epoch code because
      /// only the controller sees every update the task publishes.
      uint8_t EpochReading() const;

      /// Forgets the readings collected so far, so EpochReading() describes only what comes after
      /// this call, and invalidates any sensor cycle already in flight. Called at the start of every
      /// attempt of an activity epoch, so a reading from an earlier measurement is never taken for
      /// this one's.
      void ClearEpochReadings() {
        acquisitionGeneration++;
        epochReadingCount = 0;
        lastEpochWindowSerial = 0;
      }

      /// Independent full windows arrive every 6.5 seconds with the current 64-sample window and
      /// 5-sample slide. Sixteen hold the longest measurement an epoch runs,
      /// SystemTask::heartRateMaxMeasurePeriod of 60 seconds, with room to spare. Readings past it
      /// are dropped, which leaves the median of the first minute, still a fair answer.
      static constexpr uint8_t epochReadingCapacity = 16;
      /// Four independent windows span about 20 seconds and fit the 30-second settle period. At 70%
      /// agreement, at least three of the four must support the median.
      static constexpr uint8_t epochMinReadings = 4;
      /// About half a frequency bin of a full window (Ppg::ResolutionBpm(dataLength) is 5): readings
      /// of one steady heart rate fall in it, a heart rate an octave off or a step cadence does not.
      static constexpr uint8_t epochAgreeBpm = 5;
      static constexpr uint8_t epochAgreePercent = 70;

      /// Remembers a reading the watch stood behind, the one it logged, and when it was taken in UTC
      /// seconds, so that a screen can go on showing it once the measurement is over. A measurement
      /// the watch runs on its own schedule only runs with the screen off and is stopped before the
      /// screen comes back on, so without this a watch face would almost never have a number.
      void NoteKnownReading(uint8_t bpm, uint32_t utcSeconds) {
        if (bpm > 0) {
          knownHeartRate = bpm;
          knownAt = utcSeconds;
        }
      }

      /// How much a heart rate shown on a screen can be trusted to still be the wearer's.
      enum class Freshness {
        /// A measurement is running and this is its reading.
        Live,
        /// Measured within recentSeconds.
        Recent,
        /// Measured within agingSeconds.
        Aging,
        /// Older than that.
        Old,
        /// Nothing measured since the watch started.
        None,
      };

      static constexpr uint32_t recentSeconds = 15 * 60;
      static constexpr uint32_t agingSeconds = 60 * 60;

      struct Shown {
        /// 0 for Freshness::None, and for a live measurement that has no reading yet.
        uint8_t heartRate;
        Freshness freshness;

        bool operator==(const Shown& other) const {
          return heartRate == other.heartRate && freshness == other.freshness;
        }

        bool operator!=(const Shown& other) const {
          return !(*this == other);
        }
      };

      /// What a screen should show at nowUtc: the running measurement's reading if it has one,
      /// otherwise the last known reading and how old it is.
      ///
      /// For example, 54 noted at 14:00 and nothing running reads {54, Recent} at 14:10,
      /// {54, Aging} at 14:30 and {54, Old} at 15:05. A clock set backwards since counts as
      /// Recent rather than an age that wrapped around.
      Shown ShownAt(uint32_t nowUtc) const;

      void SetService(Pinetime::Controllers::HeartRateService* service);

      /// Whether the wearer can see what the sensor is measuring, which is whether the screen is on.
      /// Two things follow from it.
      ///
      /// Artifact rejection (Ppg::SetArtifactRejection) is on while nobody watches, since then the
      /// measurement is one the watch started for its own log, which would rather log nothing than
      /// a window of arm movement. The heart rate task applies it to every window.
      ///
      /// And a new reading is published on the BLE heart rate characteristic only while somebody
      /// watches. The characteristic reports a measurement somebody asked to watch, which is why it
      /// notifies every time the value changes. A measurement the watch started for its own
      /// activity log is not that: it converges through a handful of values over its settle
      /// window, and a subscriber that stores what it is notified ends up with a burst of
      /// samples seconds apart every time the watch polls, none of which anybody asked for.
      /// Those measurements reach the phone through the activity log instead, once, with the
      /// timestamp and the kind the watch actually recorded.
      ///
      /// The reading is still kept either way, since the log reads it back from here.
      void SetWearerWatching(bool watching) {
        wearerWatching = watching;
      }

      bool IsWearerWatching() const {
        return wearerWatching;
      }

    private:
      Applications::HeartRateTask* task = nullptr;
      uint32_t acquisitionGeneration = 0;
      States state = States::Stopped;
      uint8_t heartRate = 0;
      uint8_t uncertainty = 0;
      uint8_t convergedWindowCount = 0;
      uint32_t lastWindowSerial = 0;
      std::array<uint8_t, epochReadingCapacity> epochReadings {};
      uint8_t epochReadingCount = 0;
      uint32_t lastEpochWindowSerial = 0;
      uint8_t knownHeartRate = 0;
      uint32_t knownAt = 0;
      bool wearerWatching = true;
      Pinetime::Controllers::HeartRateService* service = nullptr;
    };
  }
}