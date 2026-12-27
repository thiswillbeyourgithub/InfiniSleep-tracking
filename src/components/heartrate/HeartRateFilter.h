#pragma once

#include <cstdint>

namespace Pinetime {
  namespace Controllers {
    /// Decides whether a logged heart rate is what it says or the octave of it, from the readings
    /// before it and the one after.
    ///
    /// The optical sensor's usual mistake is not noise but a factor of two: a wrist at 52 bpm whose
    /// pulse wave has a strong second harmonic reads 104, and the reverse happens too. Within one
    /// epoch Ppg already checks for that window by window, but a whole epoch can agree on the wrong
    /// octave, and nothing there remembers the epoch before. This does, as a Bayes filter over a grid
    /// of heart rates: a belief of where the heart rate is, carried forward between readings by a
    /// model of how fast it moves, and sharpened by each reading through a model of how the sensor
    /// errs.
    ///
    /// A purely causal filter would fold every real rise: 52, 52, then a genuine 104 after climbing
    /// stairs looks exactly like an octave error at the moment it arrives. What tells them apart is
    /// the next reading, 100 after a real rise and 53 after an error, so a reading is decided once the
    /// next one is known (a fixed lag of one). When there is no next reading the decision is causal.
    ///
    /// The answer is only ever the reading, its half or its double: this folds octaves back and never
    /// invents or smooths a value. For example, every 5 minutes:
    ///
    ///   52, 52, 52, 104, 100   -> 52, 52, 52, 104, 100  (the next one confirms the rise)
    ///   52, 52, 52, 104,  53   -> 52, 52, 52,  52,  53  (the next one says it was the harmonic)
    ///   52, then 104 an hour later -> kept, an hour is long enough for anything
    ///
    /// Pure arithmetic on purpose, so the host tests exercise exactly what the watch runs.
    class HeartRateFilter {
    public:
      /// Decides the reading taken at `at`, given the one taken after it at `nextAt`, or none if
      /// `next` is 0, then folds the decided reading into the belief, so calls must come in time
      /// order, one per reading. A next reading is evidence only when `nextAt` is later than `at`.
      /// Returns `reading` unchanged when it is 0, or when `at` predates the last folded reading;
      /// an out-of-order call leaves the belief untouched.
      uint8_t Resolve(uint8_t reading, uint32_t at, uint8_t next, uint32_t nextAt);

      /// Forgets every folded reading, for example when the newest end of the log is removed.
      /// The next Resolve() starts again from a uniform belief.
      void Reset();

      /// What a heart can plausibly beat at, so the only answers an octave may fold to.
      static constexpr uint8_t lowestBpm = 30;
      static constexpr uint8_t highestBpm = 220;
      static constexpr uint8_t binBpm = 4;
      /// 30 to 218 bpm. Wider bins than the 2 bpm a reading can resolve, since the answer is always
      /// one of three candidates an octave apart, and the belief costs 4 bytes a bin in RAM twice.
      static constexpr uint8_t bins = 48;

    private:
      /// Carries `from` forward by `seconds` into `to`.
      static void Predict(const float* from, float* to, uint32_t seconds);

      /// Probability density of the sensor reporting `reading` when the heart rate is `bpm`.
      static float Likelihood(uint8_t reading, float bpm);

      /// Belief after the last folded reading, summing to 1, or all zeros before the first one.
      float belief[bins] = {};
      float scratch[bins] = {};
      uint32_t beliefAt = 0;
      bool empty = true;
    };
  }
}
