#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
// Note: Change internal define 'sqrt_internal sqrt' to
// 'sqrt_internal sqrtf' to save ~3KB of flash.
#define sqrt_internal sqrtf
#define FFT_SPEED_OVER_PRECISION
#include "libs/arduinoFFT/src/arduinoFFT.h"

namespace Pinetime {
  namespace Controllers {
    class Ppg {
    public:
      Ppg();
      int8_t Preprocess(uint16_t hrs, uint32_t als);
      int HeartRate();

      /// What the latest HeartRate() call actually produced. NoWindow means that no new estimate was
      /// due, so the caller must keep its previous publication. Every other status is new evidence.
      enum class WindowStatus : uint8_t { NoWindow, Valid, Invalid, Artifact, HeldBack };
      WindowStatus Status() const {
        return windowStatus;
      }

      /// Identity of the latest full-window slide. It advances for valid and rejected windows alike,
      /// never for the half-window estimate, and is deliberately not reset with the acquisition.
      uint32_t WindowSerial() const {
        return windowSerial;
      }

      /// Half width in bpm of the spread of the readings behind the last heart rate returned, or 0
      /// when there is no reading.
      ///
      /// A measurement publishes a coarse estimate as soon as it has half a window and tightens it
      /// as full windows arrive and agree, so the number on its own says nothing about how much
      /// signal is behind it. Never narrower than the frequency resolution of a single window: no
      /// amount of agreement between windows beats the width of a bin.
      uint8_t Uncertainty() const {
        return uncertainty;
      }

      void Reset(bool resetDaqBuffer);

      /// Whether windows whose baseline moves too much against the pulse are thrown away rather than
      /// read, see HasMotionArtifact() and HasHarmonicSupport(). Meant for measurements nobody is
      /// watching: a heart rate app that goes blank whenever the arm moves is worse than one that
      /// briefly shows a poor number, whereas a scheduled measurement has a minute to find a still
      /// stretch and logs nothing at all rather than a wrong number. Unwatched acquisitions wait for
      /// a full window and require harmonic support, so a pulse with no measurable second harmonic is
      /// held back rather than risk publishing periodic motion. Harmonic-rich motion and motion whose
      /// harmonic is above the computable spectrum remain ambiguous and are left to epoch agreement.
      void SetArtifactRejection(bool enabled) {
        artifactRejection = enabled;
      }

      static constexpr int deltaTms = 100;
      // Daq dataLength: Must be power of 2
      static constexpr uint16_t dataLength = 64;
      static constexpr uint16_t spectrumLength = dataLength >> 1;
      // Samples behind the first, coarse estimate. Half a window, zero padded to the full length so
      // that the bin spacing, the region of interest and the peak search stay the ones the full
      // window uses. It buys a number in half the time, at twice the uncertainty.
      static constexpr uint16_t earlyDataLength = dataLength >> 1;
      // Number of new samples between full-window analyses: a 0.5 second update rate at 10 Hz.
      static constexpr uint16_t overlapWindow = 5;
      // Serial distance at which two full windows share no samples. One less still overlaps.
      static constexpr uint16_t independentWindowStride = (dataLength + overlapWindow - 1) / overlapWindow;

    private:
      // The sampling frequency (Hz) based on sampling time in milliseconds (DeltaTms)
      static constexpr float sampleFreq = 1000.0f / static_cast<float>(deltaTms);
      // The frequency resolution (Hz)
      static constexpr float freqResolution = sampleFreq / dataLength;
      // Number of recent full-window spectra in the running average. The history is finite: once
      // these windows have been replaced, a spectrum from an earlier signal cannot survive.
      static constexpr uint16_t spectralAverageLength = 20;
      // Multiple Peaks above this threshold (% of max) are rejected
      static constexpr float peakDetectionThreshold = 0.6f;
      // A local maximum at half the strongest peak can be the fundamental when the strongest peak is
      // its second harmonic. This lower bound still rejects the small half-frequency peak produced by
      // the arm-swing cases below (under 0.08 of the strongest), while a true 65 bpm fundamental stays
      // above 0.20 even when its raw second harmonic is three times as strong.
      static constexpr float fundamentalThreshold = 0.15f;
      // A significant local maximum at twice the strongest peak says that the strongest peak is a
      // fundamental in its own right, so do not fold it down to half its frequency. The arm-swing
      // cases have about 0.19 here; the doubled 65 bpm peak has about 0.001.
      static constexpr float secondHarmonicThreshold = 0.12f;
      // A low-frequency skirt can hide a fundamental even when PeakNear() finds no local maximum.
      // These limits are deliberately separate: the half-window spectrum is wider and needs the
      // more conservative early guard, while the full-window guard must not reject a transitioning
      // two-peak spectrum merely because its old and new rates are both present.
      static constexpr float lowSkirtHarmonicThreshold = 0.30f;
      static constexpr float earlySkirtHarmonicThreshold = 0.35f;
      // Bin limits for the low-rate ambiguity guards. At 10 Hz with 64 samples, bin 11 is about
      // 103 bpm. The weak-fold limit stays one bin lower so a transitioning 60 to 100 bpm spectrum
      // is not reinterpreted as a steady low-rate harmonic family.
      static constexpr int lowHarmonicMaxBin = 11;
      static constexpr int earlyHarmonicMinBin = 7;
      static constexpr int weakLowFundamentalMaxBin = 10;
      // Consecutive windows a peak an octave away from the current reading (twice or half of it)
      // has to hold before it replaces the reading. A heart rate does not double in a few seconds,
      // a harmonic or an arm swing winning a window or two does.
      static constexpr uint8_t octaveJumpWindows = 8;
      // Maximum peak width (bins) at threshold for valid peak.
      static constexpr float maxPeakWidth = 2.5f;
      // Metric for spectrum noise level.
      static constexpr float signalToNoiseThreshold = 3.0f;
      // Heart rate Region Of Interest begin (bins)
      static constexpr uint16_t hrROIbegin = static_cast<uint16_t>((30.0f / 60.0f) / freqResolution + 0.5f);
      // Heart rate Region Of Interest end (bins)
      static constexpr uint16_t hrROIend = static_cast<uint16_t>((240.0f / 60.0f) / freqResolution + 0.5f);
      // Minimum HR (Hz)
      static constexpr float minHR = 40.0f / 60.0f;
      // Maximum HR (Hz)
      static constexpr float maxHR = 230.0f / 60.0f;
      // Threshold for high DC level after filtering, as a fraction of the strongest peak in the
      // heart rate region of interest. Relative rather than absolute because the spectrum is not
      // normalised: every magnitude in it, the DC residual included, scales with how strong the
      // pulse is, so an absolute limit rejects exactly the windows with the most signal in them.
      static constexpr float dcThreshold = 0.5f;
      // Ambient light must more than double before the acquisition is reset. Integer arithmetic
      // keeps the threshold from wrapping when the sensor reports a bright-light value.
      static constexpr uint32_t alsFactor = 2;
      // Artifact rejection splits a window into this many segments, 1.6 s each: at least one beat
      // in every one of them down to 38 bpm, so each segment's swing carries a whole pulse.
      static constexpr uint16_t artifactSegments = 4;
      // How far the segment means may stray from a straight line, peak to peak, as a multiple of
      // the pulse's own peak to peak swing, before the window is taken for movement rather than a
      // pulse. Not fitted to recorded data, there is none: chosen loose, so that breathing twice the
      // size of the pulse (the robustness test) passes with room to spare, while the baseline
      // excursions of an arm or a strap moving, which run to many times the pulse, do not.
      static constexpr float artifactWanderFactor = 4.0f;
      // Minimum second-harmonic magnitude, relative to the published peak, for an unwatched window.
      // The host regressions cover weak and strong pulses, noise, breathing, harmonics and continuous
      // sinusoidal motion. This is deliberately conservative: failing the check costs a reading,
      // while passing periodic motion could put a wrong rate in the activity log.
      static constexpr float artifactHarmonicThreshold = 0.05f;

      // Half the frequency resolution of a window of `length` samples, in bpm, rounded up: the
      // closest a single window can pin a heart rate down.
      // Note: HeartRateController::convergedUncertainty is chosen against these, so that a reading
      // from a half window never passes for a settled one.
      static constexpr uint8_t ResolutionBpm(uint16_t length) {
        return static_cast<uint8_t>((sampleFreq / static_cast<float>(length)) * 60.0f / 2.0f + 0.999f);
      }

      // Raw ADC data
      std::array<uint16_t, dataLength> dataHRS;
      // Stores Real numbers from FFT
      std::array<float, dataLength> vReal;
      // Stores Imaginary numbers from FFT
      std::array<float, dataLength> vImag;
      // Stores the magnitude spectrum calculated from FFT real and imag values
      std::array<float, spectrumLength> spectrum;
      // The finite history behind spectrum. Raw artifact rejects never enter it, and every spectrum
      // ages out after spectralAverageLength newer windows.
      std::array<std::array<float, spectrumLength>, spectralAverageLength> spectralHistory {};
      // Stores each new valid HR value (Hz), averaged for HR output.
      std::array<float, 20> dataAverage;

      uint16_t avgIndex = 0;
      uint16_t spectralAvgCount = 0;
      uint16_t spectralAvgIndex = 0;
      float lastPeakLocation = 0.0f;
      uint32_t alsThreshold = UINT32_MAX;
      uint32_t alsValue = 0;
      uint32_t windowSerial = 0;
      uint16_t dataIndex = 0;
      bool resetSpectralAvg = true;
      WindowStatus windowStatus = WindowStatus::NoWindow;
      uint8_t uncertainty = 0;
      // Spread (Hz) between the highest and the lowest reading behind the last average
      float hrSpread = 0.0f;
      // Whether this acquisition has had its coarse estimate. One per acquisition, no more.
      bool earlyEstimateTaken = false;
      // Windows in a row whose peak was an octave away from the reading
      uint8_t octaveJumps = 0;
      bool artifactRejection = false;

      bool HasMotionArtifact() const;
      bool HasHarmonicSupport(const float* values, float location) const;
      void UpdateAlsThreshold();
      void ResetSpectralAverage();
      void ResetHeartRateAverage();
      int InvalidWindow();
      int ProcessHeartRate(bool init);
      int EarlyHeartRate();
      void ComputeSpectrum(uint16_t length);
      // early selects the conservative half-window policy; full windows use the low-fundamental
      // fold and ambiguity guards. The two modes intentionally share the peak search, not policy.
      float PeakFrequency(const float* values, float maxWidth, bool early);
      float HeartRateAverage(float hr);
      void SpectrumAverage(const float* data, bool reset);
    };
  }
}
