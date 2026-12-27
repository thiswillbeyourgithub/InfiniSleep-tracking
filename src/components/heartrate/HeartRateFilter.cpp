#include "components/heartrate/HeartRateFilter.h"

#include <cmath>

using namespace Pinetime::Controllers;

namespace {
  // How the sensor errs, as a mixture: most readings are the heart rate give or take a few beats,
  // some are its double (the pulse wave's second harmonic won), fewer its half, and a few are
  // nothing to do with it at all. The last term is what keeps one wild reading from being
  // impossible, which would let it drag the belief anywhere.
  constexpr float readingSpread = 4.0f;  // bpm
  constexpr float rightOctave = 0.85f;
  constexpr float doubled = 0.05f;
  constexpr float halved = 0.03f;
  constexpr float unrelated = 0.07f;
  constexpr float readingRange = HeartRateFilter::highestBpm - HeartRateFilter::lowestBpm;

  // How the heart rate moves between readings, also as a mixture: a drift that widens with time,
  // about 2 bpm per square root of a minute, so about 4.5 bpm after 5 minutes and 15.5 after an hour,
  // or a jump to anywhere, likelier the longer the gap: about 8% after 5 minutes, 63% after an hour.
  // The jump is what lets a real change win when the next reading backs it up, instead of being
  // folded because it was far from the last one.
  constexpr float driftFloor = 4.0f;          // bpm squared, even readings seconds apart
  constexpr float driftPerMinute = 4.0f;      // bpm squared per minute
  constexpr float jumpTimeConstant = 60.0f;  // minutes

  constexpr float Pi = 3.14159265f;

  float Gaussian(float x, float mean, float sigma) {
    const float z = (x - mean) / sigma;
    return std::exp(-0.5f * z * z) / (sigma * std::sqrt(2.0f * Pi));
  }

  float BinBpm(uint8_t bin) {
    return static_cast<float>(HeartRateFilter::lowestBpm + bin * HeartRateFilter::binBpm);
  }

  /// The drift's spread and the chance of a jump over `seconds`.
  struct Transition {
    float sigma;
    float jump;
    float normaliser;

    explicit Transition(uint32_t seconds) {
      const float minutes = static_cast<float>(seconds) / 60.0f;
      sigma = std::sqrt(driftFloor + driftPerMinute * minutes);
      jump = 1.0f - std::exp(-minutes / jumpTimeConstant);
      // Normalised over every offset the grid can express, so mass drifting past either end is lost
      // rather than piled onto the edge bins.
      normaliser = 0.0f;
      for (int offset = -(HeartRateFilter::bins - 1); offset < HeartRateFilter::bins; offset++) {
        normaliser += Weight(offset);
      }
    }

    float Weight(int offset) const {
      const float bpm = static_cast<float>(offset * HeartRateFilter::binBpm);
      return std::exp(-0.5f * bpm * bpm / (sigma * sigma));
    }

    /// The drift part of moving belief from bin `from` to bin `to`. Symmetric, which is what lets the
    /// same weights carry the next reading's evidence back.
    float Drift(uint8_t from, uint8_t to) const {
      return Weight(static_cast<int>(to) - static_cast<int>(from)) / normaliser;
    }
  };
}

float HeartRateFilter::Likelihood(uint8_t reading, float bpm) {
  const float y = static_cast<float>(reading);
  return rightOctave * Gaussian(y, bpm, readingSpread) + doubled * Gaussian(y, 2.0f * bpm, readingSpread) +
         halved * Gaussian(y, 0.5f * bpm, readingSpread) + unrelated / readingRange;
}

void HeartRateFilter::Predict(const float* from, float* to, uint32_t seconds) {
  const Transition transition(seconds);
  float total = 0.0f;
  for (uint8_t bin = 0; bin < bins; bin++) {
    total += from[bin];
  }
  for (uint8_t bin = 0; bin < bins; bin++) {
    float drifted = 0.0f;
    for (uint8_t source = 0; source < bins; source++) {
      drifted += transition.Drift(source, bin) * from[source];
    }
    to[bin] = (1.0f - transition.jump) * drifted + transition.jump * total / bins;
  }
}

void HeartRateFilter::Reset() {
  // Both arrays are completely overwritten by the next Resolve(), so only the state matters.
  beliefAt = 0;
  empty = true;
}

uint8_t HeartRateFilter::Resolve(uint8_t reading, uint32_t at, uint8_t next, uint32_t nextAt) {
  if (reading == 0) {
    return reading;
  }
  if (!empty && at < beliefAt) {
    return reading;
  }

  // Forward: what the readings so far say about now, times what this reading says.
  if (empty) {
    for (uint8_t bin = 0; bin < bins; bin++) {
      scratch[bin] = 1.0f / bins;
    }
  } else {
    Predict(belief, scratch, at - beliefAt);
  }
  float total = 0.0f;
  for (uint8_t bin = 0; bin < bins; bin++) {
    belief[bin] = Likelihood(reading, BinBpm(bin)) * scratch[bin];
    total += belief[bin];
  }
  // The unrelated term keeps every bin above zero, so this only guards against underflow.
  if (total > 0.0f) {
    for (uint8_t bin = 0; bin < bins; bin++) {
      belief[bin] /= total;
    }
  }
  // Backward, one step: how well each heart rate now explains the next reading, once carried to it.
  // Left out when there is none or its timestamp is not later, which makes the decision causal.
  const bool lookAhead = next != 0 && nextAt > at;
  if (lookAhead) {
    for (uint8_t bin = 0; bin < bins; bin++) {
      scratch[bin] = Likelihood(next, BinBpm(bin));
    }
  }
  const Transition transition(lookAhead ? nextAt - at : 0);
  float nextTotal = 0.0f;
  if (lookAhead) {
    for (uint8_t bin = 0; bin < bins; bin++) {
      nextTotal += scratch[bin];
    }
  }

  // The three answers on offer, each scored by how much of the smoothed belief lies near it.
  const int candidates[3] = {reading, reading / 2, reading * 2};
  float scores[3] = {};
  for (uint8_t bin = 0; bin < bins; bin++) {
    float evidence = 1.0f;
    if (lookAhead) {
      float drifted = 0.0f;
      for (uint8_t target = 0; target < bins; target++) {
        drifted += transition.Drift(bin, target) * scratch[target];
      }
      evidence = (1.0f - transition.jump) * drifted + transition.jump * nextTotal / bins;
    }
    const float smoothed = belief[bin] * evidence;
    for (uint8_t i = 0; i < 3; i++) {
      scores[i] += smoothed * Gaussian(BinBpm(bin), static_cast<float>(candidates[i]), readingSpread);
    }
  }

  // The reading stands unless an octave of it, one a heart can plausibly beat at, does strictly better.
  uint8_t chosen = 0;
  for (uint8_t i = 1; i < 3; i++) {
    if (candidates[i] >= lowestBpm && candidates[i] <= highestBpm && scores[i] > scores[chosen]) {
      chosen = i;
    }
  }
  const uint8_t decided = static_cast<uint8_t>(candidates[chosen]);

  // Fold the answer, not the raw reading. The raw posterior and the decided posterior have the
  // same predicted prior, so their likelihood ratio converts one into the other without another
  // grid array. The unrelated term keeps both likelihoods nonzero.
  float decidedTotal = 0.0f;
  for (uint8_t bin = 0; bin < bins; bin++) {
    belief[bin] *= Likelihood(decided, BinBpm(bin)) / Likelihood(reading, BinBpm(bin));
    decidedTotal += belief[bin];
  }
  if (decidedTotal > 0.0f) {
    for (uint8_t bin = 0; bin < bins; bin++) {
      belief[bin] /= decidedTotal;
    }
  }
  beliefAt = at;
  empty = false;
  return decided;
}
