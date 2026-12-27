// Host harness for Ppg, the photoplethysmograph that turns HRS3300 samples into a heart rate.
//
// Exists because the only other way to time a measurement is to put the watch on a wrist and count
// seconds, and because the window arithmetic (how many samples buy how much frequency resolution,
// and how long that makes the wearer wait) is exactly the kind of thing a synthetic pulse can pin
// down and a wrist cannot.
//
// Ppg needs no stubs: it depends on arduinoFFT, which is a header, and on nothing else.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>
#include "components/heartrate/Ppg.h"

using namespace Pinetime::Controllers;

static int failures = 0;

#define CHECK(cond)                                                                                                                        \
  do {                                                                                                                                     \
    if (!(cond)) {                                                                                                                         \
      printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);                                                                              \
      failures++;                                                                                                                          \
    }                                                                                                                                      \
  } while (0)

namespace {
  constexpr float sampleRate = 1000.0f / Ppg::deltaTms;
  constexpr float pi = 3.14159265358979f;

  struct Reading {
    int sample;
    int bpm;
    uint8_t uncertainty;
  };

  struct Run {
    std::vector<Reading> readings;
    int invalidWindows = 0;
    int artifactWindows = 0;
    int heldBackWindows = 0;
    int heldBackPublications = 0;

    bool Any() const {
      return !readings.empty();
    }

    // Seconds from the first sample to the first heart rate the wearer is shown.
    float FirstAt() const {
      return readings.empty() ? -1.0f : static_cast<float>(readings.front().sample + 1) / sampleRate;
    }

    int First() const {
      return readings.empty() ? 0 : readings.front().bpm;
    }

    int Last() const {
      return readings.empty() ? 0 : readings.back().bpm;
    }

    uint8_t FirstUncertainty() const {
      return readings.empty() ? 0 : readings.front().uncertainty;
    }

    uint8_t LastUncertainty() const {
      return readings.empty() ? 0 : readings.back().uncertainty;
    }

    // Whether every reading was published with a spread wide enough to cover the truth. A reading
    // shown as a range has to be a range the heart rate is actually in.
    bool Honest(float bpm) const {
      for (const Reading& reading : readings) {
        if (reading.uncertainty == 0 || std::abs(reading.bpm - static_cast<int>(bpm)) > reading.uncertainty) {
          return false;
        }
      }
      return true;
    }

    // Worst reading of the run, which is what a wearer watching the screen would notice.
    int WorstError(float bpm) const {
      int worst = 0;
      for (const Reading& reading : readings) {
        const int error = std::abs(reading.bpm - static_cast<int>(bpm));
        if (error > worst) {
          worst = error;
        }
      }
      return worst;
    }
  };

  struct StepRun {
    std::vector<Reading> readings;
    int heldBackWindows = 0;
    int heldBackPublications = 0;
    float firstTargetAt = -1.0f;
    int maxUncertainty = 0;
  };

  // A pulse the sensor could plausibly see: a fundamental at the heart rate, a second harmonic for
  // the dicrotic notch, a slow baseline for breathing, an arm swinging once a second as when walking
  // (from `swingFrom` seconds on, for `swingFor` of them), white noise, all on the DC level the LED returns. Amplitudes are in ADC counts, the units Hrs3300::ReadHrsAls hands over.
  //
  // Fed the way HeartRateTask feeds the sensor: one sample every deltaTms, then whatever
  // HeartRate() has to say about it. The ambient light handling is copied from HeartRateTask::Work,
  // so a reading here is a reading on the watch.
  //
  // `swingHz` moves the swing off one a second, to a footstep cadence for instance, and `sway` adds
  // the baseline lurching an arm or a strap moving puts under it over the same seconds, at two
  // frequencies below the heart rate band so the bandpass filter, not the gate, would hide it.
  // `rejectArtifacts` is what HeartRateTask sets while the screen is off.
  Run Measure(float bpm,
              float seconds,
              float amplitude = 200.0f,
              float noise = 10.0f,
              float drift = 0.0f,
              float harmonic = 0.25f,
              float swing = 0.0f,
              float swingFrom = 0.0f,
              float swingFor = 1e9f,
              float swingHz = 1.0f,
              float sway = 0.0f,
              bool rejectArtifacts = false,
              uint32_t als = 100) {
    Ppg ppg;
    ppg.SetArtifactRejection(rejectArtifacts);
    Run run;
    uint32_t seed = 12345;
    const int samples = static_cast<int>(seconds * sampleRate);
    for (int idx = 0; idx < samples; idx++) {
      const float t = static_cast<float>(idx) / sampleRate;
      const bool moving = t >= swingFrom && t < swingFrom + swingFor;
      float value = 20000.0f + amplitude * sinf(2.0f * pi * (bpm / 60.0f) * t) +
                    harmonic * amplitude * sinf(4.0f * pi * (bpm / 60.0f) * t + 0.7f) + drift * sinf(2.0f * pi * 0.25f * t) +
                    (moving ? swing * sinf(2.0f * pi * swingHz * t + 0.3f) : 0.0f) +
                    (moving ? sway * (sinf(2.0f * pi * 0.23f * t) + 0.7f * sinf(2.0f * pi * 0.37f * t + 1.3f)) : 0.0f);
      if (noise > 0.0f) {
        seed = seed * 1103515245u + 12345u;
        value += noise * ((static_cast<float>((seed >> 16) & 0x7fff) / 16383.5f) - 1.0f);
      }
      const int8_t ambient = ppg.Preprocess(static_cast<uint16_t>(value), als);
      int reading = ppg.HeartRate();
      if (ppg.Status() == Ppg::WindowStatus::Invalid) {
        run.invalidWindows++;
      } else if (ppg.Status() == Ppg::WindowStatus::Artifact) {
        run.artifactWindows++;
      } else if (ppg.Status() == Ppg::WindowStatus::HeldBack) {
        run.heldBackWindows++;
        if (reading > 0) {
          run.heldBackPublications++;
        }
      }
      if (ambient > 0) {
        ppg.Reset(true);
        reading = 0;
      }
      if (reading > 0) {
        run.readings.push_back({idx, reading, ppg.Uncertainty()});
      }
    }
    return run;
  }

  StepRun MeasureStep(float from, float to) {
    constexpr float stepAt = 15.0f;
    constexpr float seconds = 50.0f;
    Ppg ppg;
    StepRun run;
    float phase = 0.0f;
    const int samples = static_cast<int>(seconds * sampleRate);
    for (int idx = 0; idx < samples; idx++) {
      const float t = static_cast<float>(idx) / sampleRate;
      const float bpm = t < stepAt ? from : to;
      // Continuous phase avoids manufacturing a click that is not present in a real rate change.
      phase += 2.0f * pi * (bpm / 60.0f) / sampleRate;
      const float value = 20000.0f + 200.0f * sinf(phase) + 50.0f * sinf(2.0f * phase + 0.7f);
      ppg.Preprocess(static_cast<uint16_t>(value), 100);
      const int reading = ppg.HeartRate();
      const auto status = ppg.Status();
      if (status == Ppg::WindowStatus::HeldBack) {
        run.heldBackWindows++;
        if (reading > 0) {
          run.heldBackPublications++;
        }
      }
      if (status != Ppg::WindowStatus::Valid || reading <= 0) {
        continue;
      }
      run.readings.push_back({idx, reading, ppg.Uncertainty()});
      run.maxUncertainty = std::max(run.maxUncertainty, static_cast<int>(ppg.Uncertainty()));
      if (t >= stepAt && run.firstTargetAt < 0.0f && std::abs(reading - static_cast<int>(to)) <= 3) {
        run.firstTargetAt = t;
      }
    }
    return run;
  }

  // What the wearer should not have to wait longer than, in seconds: one window for a pulse too
  // weak for the coarse estimate, half a window plus a sample for anything a wrist actually gives.
  constexpr float latencyLimit = (Ppg::dataLength + 1) * Ppg::deltaTms / 1000.0f;
  constexpr float earlyLatencyLimit = (Ppg::earlyDataLength + 1) * Ppg::deltaTms / 1000.0f;

  // Half the frequency resolution of a window of `length` samples, in bpm, rounded up: the tightest
  // spread a reading off that window can honestly claim. Ppg::ResolutionBpm is the same arithmetic,
  // written out again here so the test does not agree with the code by construction.
  constexpr int ResolutionBpm(int length) {
    return static_cast<int>((60.0f * 1000.0f / (length * Ppg::deltaTms) / 2.0f) + 0.999f);
  }
}

int main() {
  printf("Ppg: %d samples a window at %.0f Hz, %.3f Hz a bin, %.1f bpm a bin\n",
         Ppg::dataLength,
         sampleRate,
         sampleRate / static_cast<float>(Ppg::dataLength),
         sampleRate / static_cast<float>(Ppg::dataLength) * 60.0f);
  printf("     coarse estimate off %d samples, so %.1f s at worst, refined from %.1f s\n",
         Ppg::earlyDataLength,
         earlyLatencyLimit,
         latencyLimit);

  printf("full-window serials identify slides, not half-window estimates\n");
  {
    static_assert(Ppg::independentWindowStride * Ppg::overlapWindow >= Ppg::dataLength);
    static_assert((Ppg::independentWindowStride - 1) * Ppg::overlapWindow < Ppg::dataLength);
    Ppg ppg;
    CHECK(ppg.WindowSerial() == 0);
    for (int idx = 0; idx < Ppg::earlyDataLength; idx++) {
      ppg.Preprocess(20000, 100);
      ppg.HeartRate();
    }
    CHECK(ppg.WindowSerial() == 0);
    for (int idx = Ppg::earlyDataLength; idx < Ppg::dataLength - 1; idx++) {
      ppg.Preprocess(20000, 100);
      ppg.HeartRate();
    }
    CHECK(ppg.WindowSerial() == 0);
    ppg.Preprocess(20000, 100);
    ppg.HeartRate();
    CHECK(ppg.WindowSerial() == 1);
    // No new sample and no new slide means no new identity, even if the caller asks again.
    ppg.HeartRate();
    CHECK(ppg.Status() == Ppg::WindowStatus::NoWindow);
    CHECK(ppg.WindowSerial() == 1);
    // Flat input is rejected, but every full window still advances the serial exactly once.
    for (uint32_t expected = 2; expected <= 4; expected++) {
      for (int idx = 0; idx < Ppg::overlapWindow; idx++) {
        ppg.Preprocess(20000, 100);
        ppg.HeartRate();
      }
      CHECK(ppg.WindowSerial() == expected);
    }
    ppg.Reset(true);
    CHECK(ppg.WindowSerial() == 4);
    for (int idx = 0; idx < Ppg::dataLength; idx++) {
      ppg.Preprocess(20000, 100);
      ppg.HeartRate();
    }
    CHECK(ppg.WindowSerial() == 5);
  }

  // How strong the pulse is must not decide whether it is found at all: every magnitude in the
  // spectrum scales with it, so any threshold compared against one has to scale too.
  printf("accuracy and latency against pulse strength\n");
  for (float amplitude : {20.0f, 60.0f, 200.0f, 600.0f, 2000.0f}) {
    for (float bpm : {50.0f, 60.0f, 72.0f, 90.0f, 120.0f, 160.0f}) {
      Run run = Measure(bpm, 20.0f, amplitude);
      printf("  %6.0f counts %5.0f bpm: first %5.2f s = %3d bpm +- %2d, at 20 s = %3d bpm +- %2d, worst error %2d, %2zu readings\n",
             amplitude,
             bpm,
             run.FirstAt(),
             run.First(),
             run.FirstUncertainty(),
             run.Last(),
             run.LastUncertainty(),
             run.WorstError(bpm),
             run.readings.size());
      CHECK(run.Any());
      CHECK(run.FirstAt() > 0.0f && run.FirstAt() <= latencyLimit);
      CHECK(run.WorstError(bpm) <= 3);
      CHECK(run.Honest(bpm));
      // A settled reading is tighter than a coarse one can ever claim to be, which is what tells
      // the two apart everywhere downstream.
      CHECK(run.LastUncertainty() < ResolutionBpm(Ppg::earlyDataLength));
      // Anything a wrist gives is found in half a window; only a pulse too weak for that waits.
      if (amplitude >= 200.0f) {
        CHECK(run.FirstAt() <= earlyLatencyLimit);
        CHECK(run.FirstUncertainty() == ResolutionBpm(Ppg::earlyDataLength));
      }
    }
  }

  printf("robustness to noise and a breathing baseline\n");
  for (float noise : {0.0f, 10.0f, 40.0f}) {
    for (float drift : {0.0f, 400.0f}) {
      for (float bpm : {50.0f, 72.0f, 120.0f}) {
        Run run = Measure(bpm, 20.0f, 200.0f, noise, drift);
        printf("  noise %4.0f drift %4.0f %5.0f bpm: first %5.2f s, at 20 s = %3d bpm, worst error %2d\n",
               noise,
               drift,
               bpm,
               run.FirstAt(),
               run.Last(),
               run.WorstError(bpm));
        CHECK(run.Any());
        CHECK(run.FirstAt() > 0.0f && run.FirstAt() <= earlyLatencyLimit);
        CHECK(run.WorstError(bpm) <= 3);
        CHECK(run.Honest(bpm));
      }
    }
  }

  // A pulse whose second harmonic is as strong as the fundamental, the shape a sharp systolic rise
  // gives. Detrend differentiates, so in the spectrum the harmonic comes out about twice the heart
  // rate, and a 65 bpm wrist was read as 130.
  printf("second harmonic as strong as, or stronger than, the heart rate\n");
  for (const auto& [bpm, harmonic] : {std::pair {50.0f, 1.0f},
                                      std::pair {65.0f, 1.0f},
                                      std::pair {65.0f, 1.4f},
                                      std::pair {65.0f, 1.5f},
                                      std::pair {65.0f, 2.0f},
                                      std::pair {65.0f, 3.0f},
                                      std::pair {80.0f, 1.0f},
                                      std::pair {100.0f, 1.0f}}) {
    Run run = Measure(bpm, 20.0f, 200.0f, 10.0f, 0.0f, harmonic);
    printf("  %5.0f bpm harmonic %.1f: %2zu readings, first %3d, at 20 s = %3d bpm, worst error %2d\n",
           bpm,
           harmonic,
           run.readings.size(),
           run.First(),
           run.Last(),
           run.WorstError(bpm));
    CHECK(run.Any());
    CHECK(run.WorstError(bpm) <= 3);
  }

  // A harmonic of a rate below the 40 bpm minimum can otherwise look like a valid rate. These are
  // synthetic counterexamples, not a claim that every possible below-minimum signal is separable at
  // this window length: the tested harmonic families must stay silent rather than publish a doubled
  // rate, while valid low rates keep their full-window accuracy and availability.
  printf("below-minimum rates and low-rate harmonic controls\n");
  for (float harmonic : {0.25f, 1.0f, 3.0f}) {
    for (float noise : {0.0f, 10.0f, 40.0f}) {
      for (float amplitude : {20.0f, 60.0f, 200.0f, 600.0f, 2000.0f}) {
        for (float bpm : {32.0f, 33.0f, 38.0f, 39.0f}) {
          const Run run = Measure(bpm, 30.0f, amplitude, noise, 0.0f, harmonic);
          if (run.Any()) {
            printf("  BELOW harmonic %.2f noise %.0f amplitude %.0f bpm %.0f: %zu readings, first %d, worst %d\n",
                   harmonic,
                   noise,
                   amplitude,
                   bpm,
                   run.readings.size(),
                   run.First(),
                   run.WorstError(bpm));
          }
          CHECK(!run.Any());
        }
      }
    }
  }
  for (float bpm : {40.0f, 41.0f, 42.0f, 45.0f, 48.0f}) {
    for (float amplitude : {20.0f, 60.0f, 200.0f, 600.0f, 2000.0f}) {
      const Run run = Measure(bpm, 30.0f, amplitude, 10.0f);
      if (amplitude >= 200.0f) {
        CHECK(run.Any());
        CHECK(run.FirstAt() > 0.0f && run.FirstAt() <= latencyLimit);
      }
      if (run.Any()) {
        CHECK(run.WorstError(bpm) <= 3);
        CHECK(run.Honest(bpm));
      }
    }
  }
  for (float harmonic : {1.0f, 2.0f, 3.0f}) {
    for (float bpm : {40.0f, 42.0f, 45.0f, 48.0f}) {
      const Run run = Measure(bpm, 30.0f, 200.0f, 0.0f, 0.0f, harmonic);
      printf("  valid low rate %.0f bpm harmonic %.0f: %zu readings, first %d, last %d, worst %d\n",
             bpm,
             harmonic,
             run.readings.size(),
             run.First(),
             run.Last(),
             run.WorstError(bpm));
      CHECK(run.Any());
      CHECK(run.WorstError(bpm) <= 3);
      CHECK(run.Honest(bpm));
    }
  }

  // Bright steady light is not a change in ambient light. The ALS register exposes 17 bits, so
  // values above 16 bits must not wrap the threshold and reset every sample forever.
  printf("steady bright ambient light\n");
  for (uint32_t als : {32767u, 32768u, 40000u, 60000u}) {
    Run run = Measure(72.0f, 20.0f, 200.0f, 10.0f, 0.0f, 0.25f, 0.0f, 0.0f, 1e9f, 1.0f, 0.0f, false, als);
    printf("  ALS %5u: %2zu readings, at 20 s = %3d bpm +- %2d\n", als, run.readings.size(), run.Last(), run.LastUncertainty());
    CHECK(run.Any());
    CHECK(std::abs(run.Last() - 72) <= 3);
    CHECK(run.LastUncertainty() < ResolutionBpm(Ppg::earlyDataLength));
  }

  // An arm swinging at 1 Hz puts a peak at 60 "bpm", right where half of a 120 bpm heart rate would
  // be. When a few seconds of it win a few windows in the middle of a measurement, those windows must
  // not be averaged in: they dragged the reading to a value in between that is neither.
  printf("a few seconds of arm swing at half the heart rate\n");
  for (const auto& [swing, seconds] : {std::pair {200.0f, 6.0f}, std::pair {300.0f, 4.0f}}) {
    Run run = Measure(120.0f, 40.0f, 200.0f, 10.0f, 0.0f, 0.25f, swing, 20.0f, seconds);
    printf("  swing %3.0f for %.0f s: %2zu readings, at 40 s = %3d bpm, worst error %2d\n",
           swing,
           seconds,
           run.readings.size(),
           run.Last(),
           run.WorstError(120.0f));
    CHECK(run.Any());
    CHECK(run.WorstError(120.0f) <= 3);
  }

  // A sustained rate change must eventually beat the octave hold-back, but a window waiting for
  // confirmation must not republish the old rate as fresh, tightly bounded evidence.
  printf("sustained heart rate steps\n");
  for (const auto& [from, to] : {std::pair {60.0f, 120.0f}, std::pair {60.0f, 110.0f}, std::pair {120.0f, 60.0f}}) {
    const StepRun run = MeasureStep(from, to);
    printf("  %3.0f to %3.0f: %2zu readings, %d held back, target at %.1f s\n",
           from,
           to,
           run.readings.size(),
           run.heldBackWindows,
           run.firstTargetAt);
    CHECK(run.heldBackWindows > 0);
    CHECK(run.heldBackPublications == 0);
    CHECK(run.firstTargetAt >= 15.0f && run.firstTargetAt <= 30.0f);
    CHECK(!run.readings.empty() && std::abs(run.readings.back().bpm - static_cast<int>(to)) <= 3);
  }

  // This step is outside the octave ratio window. Old and new evidence must widen the reported range
  // while the average moves, rather than resetting the spread and claiming a precise intermediate value.
  {
    const StepRun run = MeasureStep(60.0f, 100.0f);
    printf("   60 to 100: %2zu readings, target at %.1f s, widest range +- %d bpm\n",
           run.readings.size(),
           run.firstTargetAt,
           run.maxUncertainty);
    CHECK(run.heldBackWindows == 0);
    CHECK(run.heldBackPublications == 0);
    CHECK(run.maxUncertainty >= 20);
    CHECK(run.firstTargetAt >= 15.0f && run.firstTargetAt <= 35.0f);
    CHECK(!run.readings.empty() && std::abs(run.readings.back().bpm - 100) <= 3);
  }

  // Artifact rejection must cost a still wrist no settled readings: whatever the pulse strength,
  // the noise or the breathing, a measurement nobody watches keeps the watched full-window evidence.
  // Only the coarse half-window publication is intentionally withheld.
  printf("artifact rejection leaves a still wrist alone\n");
  const auto settledCount = [](const Run& run) {
    return std::count_if(run.readings.begin(), run.readings.end(), [](const Reading& reading) {
      return reading.uncertainty < ResolutionBpm(Ppg::earlyDataLength);
    });
  };
  for (float amplitude : {20.0f, 200.0f, 2000.0f}) {
    for (float drift : {0.0f, 400.0f}) {
      for (float bpm : {50.0f, 72.0f, 120.0f}) {
        const Run watched = Measure(bpm, 30.0f, amplitude, 10.0f, drift);
        const Run unwatched = Measure(bpm, 30.0f, amplitude, 10.0f, drift, 0.25f, 0.0f, 0.0f, 1e9f, 1.0f, 0.0f, true);
        printf("  %5.0f counts drift %3.0f %4.0f bpm: %2zu readings watched, %2zu unwatched, at 30 s = %3d bpm\n",
               amplitude,
               drift,
               bpm,
               watched.readings.size(),
               unwatched.readings.size(),
               unwatched.Last());
        // Unwatched mode waits for a full window instead of publishing the coarse half-window
        // estimate. The number of settled windows must still match the watched measurement.
        CHECK(unwatched.readings.size() <= watched.readings.size());
        CHECK(watched.readings.size() <= unwatched.readings.size() + 1);
        CHECK(settledCount(unwatched) == settledCount(watched));
        CHECK(unwatched.WorstError(bpm) <= 3);
      }
    }
  }

  // Continuous periodic motion from the first sample has no clean history to compare against. It
  // also inflates every raw segment's swing, so the baseline wander gate can mask itself. A pulse
  // waveform normally has a second harmonic; a near-sinusoidal footstep or strap motion does not.
  // Unwatched mode must reject the motion peak and withhold its coarse estimate rather than log the
  // motion rate.
  printf("continuous periodic motion from startup\n");
  for (float swing : {1200.0f, 2400.0f}) {
    const Run run = Measure(65.0f, 50.0f, 200.0f, 10.0f, 0.0f, 0.25f, swing, 0.0f, 1e9f, 1.8f, 0.0f, true);
    printf("  swing %4.0f continuous: %2zu readings/%2d artifacts, at 50 s = %3d bpm\n",
           swing,
           run.readings.size(),
           run.artifactWindows,
           run.Last());
    CHECK(run.artifactWindows > 0);
    CHECK(!run.Any());
  }
  // Moderate motion for which the harmonic fold-down still finds the real pulse must remain
  // available. The gate rejects an unsupported published peak, not every window with movement.
  {
    const Run run = Measure(65.0f, 50.0f, 200.0f, 10.0f, 0.0f, 0.25f, 600.0f, 0.0f, 1e9f, 1.8f, 0.0f, true);
    printf("  swing  600 continuous (fold-down still correct): %2zu readings/%2d artifacts, at 50 s = %3d bpm\n",
           run.readings.size(),
           run.artifactWindows,
           run.Last());
    CHECK(run.Any());
    CHECK(run.artifactWindows == 0);
    CHECK(run.WorstError(65.0f) <= 3);
    CHECK(std::abs(run.Last() - 65) <= 3);
  }

  // A walk the way the sensor can see it: footsteps at 1.8 Hz over a baseline the moving arm drags
  // about by many times the pulse. Both modes can veto a bad current window. Unwatched mode also
  // keeps raw movement out of the spectral history, which must produce more explicit rejects.
  //
  // What this does not show, because synthetic data cannot: that every window thrown away would have
  // been wrong. Whether a real arm produces windows the spectrum gets wrong and the gate catches is
  // for a wrist to tell. Footsteps over a baseline that moves no more than they swing can pass the
  // gate as a pulse would: comparing the baseline to the swing keeps breathing from looking like
  // movement.
  printf("a walk in the middle of an unwatched measurement\n");
  for (float sway : {4000.0f, 8000.0f}) {
    const Run watched = Measure(65.0f, 50.0f, 200.0f, 10.0f, 0.0f, 0.25f, 300.0f, 15.0f, 20.0f, 1.8f, sway);
    const Run unwatched = Measure(65.0f, 50.0f, 200.0f, 10.0f, 0.0f, 0.25f, 300.0f, 15.0f, 20.0f, 1.8f, sway, true);
    printf("  sway %4.0f: watched %2zu readings/%2d artifacts, worst error %2d; unwatched %2zu readings/%2d artifacts, worst error %2d, at 50 s = %3d bpm\n",
           sway,
           watched.readings.size(),
           watched.artifactWindows,
           watched.WorstError(65.0f),
           unwatched.readings.size(),
           unwatched.artifactWindows,
           unwatched.WorstError(65.0f),
           unwatched.Last());
    CHECK(watched.artifactWindows == 0);
    CHECK(unwatched.artifactWindows > 0);
    CHECK(unwatched.WorstError(65.0f) <= watched.WorstError(65.0f));
    CHECK(std::abs(unwatched.Last() - 65) <= 3);
  }

  // Once the acquisition buffer contains only flat input, no window can confirm the pulse that was
  // there before. Averaging only the positive survivors of the old heart rate history republishes
  // that pulse as fresh evidence instead.
  printf("signal loss invalidates the old reading\n");
  for (bool rejectArtifacts : {false, true}) {
    Ppg ppg;
    ppg.SetArtifactRejection(rejectArtifacts);
    int positiveWindowsAfterFlat = 0;
    int invalidWindowsAfterFlat = 0;
    for (int idx = 0; idx < 500; idx++) {
      const bool clean = idx < 250;
      const float t = static_cast<float>(idx) / sampleRate;
      const float value = clean ? 20000.0f + 200.0f * sinf(2.0f * pi * 1.2f * t) +
                                      50.0f * sinf(4.0f * pi * 1.2f * t + 0.7f)
                                : 20000.0f;
      ppg.Preprocess(static_cast<uint16_t>(value), 100);
      const int reading = ppg.HeartRate();
      const bool fullWindow = idx >= Ppg::dataLength - 1 && (idx - (Ppg::dataLength - 1)) % 5 == 0;
      if (idx >= 320 && fullWindow && reading > 0) {
        positiveWindowsAfterFlat++;
      }
      if (idx >= 320 && fullWindow && ppg.Status() == Ppg::WindowStatus::Invalid) {
        invalidWindowsAfterFlat++;
      }
    }
    printf("  artifact rejection %d: %d positive and %d invalid windows after the buffer went flat\n",
           rejectArtifacts,
           positiveWindowsAfterFlat,
           invalidWindowsAfterFlat);
    CHECK(positiveWindowsAfterFlat == 0);
    CHECK(invalidWindowsAfterFlat > 0);
  }

  // Nothing on the wrist means no reading, however loud the noise. A watch that invents a number
  // here logs it as a heart rate, which is worse than showing nothing.
  printf("no pulse\n");
  for (bool rejectArtifacts : {false, true}) {
    for (float noise : {10.0f, 40.0f, 200.0f}) {
      Run run = Measure(72.0f, 20.0f, 0.0f, noise, 0.0f, 0.25f, 0.0f, 0.0f, 1e9f, 1.0f, 0.0f, rejectArtifacts);
      printf("  noise only %4.0f rejection %d: %2zu readings\n", noise, rejectArtifacts, run.readings.size());
      CHECK(!run.Any());
    }
    Run run = Measure(72.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.25f, 0.0f, 0.0f, 1e9f, 1.0f, 0.0f, rejectArtifacts);
    printf("  flat signal rejection %d: %2zu readings\n", rejectArtifacts, run.readings.size());
    CHECK(!run.Any());
  }

  printf("%s\n", failures == 0 ? "PASS" : "FAILED");
  return failures == 0 ? 0 : 1;
}
