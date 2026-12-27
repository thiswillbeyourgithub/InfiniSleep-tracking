#include "components/heartrate/Ppg.h"
#include <algorithm>

using namespace Pinetime::Controllers;

namespace {
  float LinearInterpolation(const float* xValues, const float* yValues, int length, float pointX) {
    if (pointX > xValues[length - 1]) {
      return yValues[length - 1];
    } else if (pointX <= xValues[0]) {
      return yValues[0];
    }
    int index = 0;
    while (pointX > xValues[index] && index < length - 1) {
      index++;
    }
    float pointX0 = xValues[index - 1];
    float pointX1 = xValues[index];
    float pointY0 = yValues[index - 1];
    float pointY1 = yValues[index];
    float mu = (pointX - pointX0) / (pointX1 - pointX0);

    return (pointY0 * (1 - mu) + pointY1 * mu);
  }

  float PeakSearch(const float* xVals, const float* yVals, float threshold, float& width, float start, float end, int length) {
    int peaks = 0;
    bool enabled = false;
    float minBin = 0.0f;
    float maxBin = 0.0f;
    float peakCenter = 0.0f;
    float prevValue = LinearInterpolation(xVals, yVals, length, start - 0.01f);
    float currValue = LinearInterpolation(xVals, yVals, length, start);
    float idx = start;
    while (idx < end) {
      float nextValue = LinearInterpolation(xVals, yVals, length, idx + 0.01f);
      if (currValue < threshold) {
        enabled = true;
      }
      if (currValue >= threshold and enabled) {
        if (prevValue < threshold) {
          minBin = idx;
        } else if (nextValue <= threshold) {
          maxBin = idx;
          peaks++;
          width = maxBin - minBin;
          peakCenter = width / 2.0f + minBin;
        }
      }
      prevValue = currValue;
      currValue = nextValue;
      idx += 0.01f;
    }
    if (peaks != 1) {
      width = 0.0f;
      peakCenter = 0.0f;
    }
    return peakCenter;
  }

  float SpectrumMean(const float* signal, int start, int end) {
    int total = 0;
    float mean = 0.0f;
    for (int idx = start; idx < end; idx++) {
      mean += signal[idx];
      total++;
    }
    if (total > 0) {
      mean /= static_cast<float>(total);
    }
    return mean;
  }

  float SignalToNoise(const float* signal, int start, int end, float max) {
    float mean = SpectrumMean(signal, start, end);
    return max / mean;
  }

  // Simple bandpass filter using exponential moving average
  void Filter30to240(std::array<float, Ppg::dataLength>& signal, int length) {
    // From:
    // https://www.norwegiancreations.com/2016/03/arduino-tutorial-simple-high-pass-band-pass-and-band-stop-filtering/

    // 0.268 is ~0.5Hz and 0.816 is ~4Hz cutoff at 10Hz sampling
    float expAlpha = 0.816f;
    float expAvg = 0.0f;
    for (int loop = 0; loop < 4; loop++) {
      expAvg = signal.front();
      for (int idx = 0; idx < length; idx++) {
        expAvg = (expAlpha * signal.at(idx)) + ((1 - expAlpha) * expAvg);
        signal[idx] = expAvg;
      }
    }
    expAlpha = 0.268f;
    for (int loop = 0; loop < 4; loop++) {
      expAvg = signal.front();
      for (int idx = 0; idx < length; idx++) {
        expAvg = (expAlpha * signal.at(idx)) + ((1 - expAlpha) * expAvg);
        signal[idx] -= expAvg;
      }
    }
  }

  int SpectrumArgMax(const float* data, int start, int end) {
    int argMax = start;
    for (int idx = start; idx < end; idx++) {
      if (data[idx] > data[argMax]) {
        argMax = idx;
      }
    }
    return argMax;
  }

  // Height of the highest local maximum within a bin of `center`, or 0 when there is none. Used to
  // look for the harmonic partner of the strongest peak, half or twice its frequency.
  float PeakNear(const float* data, int center) {
    float peak = 0.0f;
    for (int idx = std::max(center - 1, 1); idx <= center + 1 && idx < Ppg::spectrumLength - 1; idx++) {
      if (data[idx] > data[idx - 1] && data[idx] >= data[idx + 1] && data[idx] > peak) {
        peak = data[idx];
      }
    }
    return peak;
  }

  // Highest magnitude within a bin of `center`, including a rising or falling skirt. A merged
  // fundamental and harmonic need not contain a local maximum, so this is intentionally different
  // from PeakNear().
  float MaxNear(const float* data, int center) {
    float maximum = 0.0f;
    for (int idx = std::max(center - 1, 1); idx <= center + 1 && idx < Ppg::spectrumLength - 1; idx++) {
      maximum = std::max(maximum, data[idx]);
    }
    return maximum;
  }

  void Detrend(std::array<float, Ppg::dataLength>& signal, int size) {
    float offset = signal.front();
    float slope = (signal.at(size - 1) - offset) / static_cast<float>(size - 1);

    for (int idx = 0; idx < size; idx++) {
      signal[idx] -= (slope * static_cast<float>(idx) + offset);
    }
    for (int idx = 0; idx < size - 1; idx++) {
      signal[idx] = signal[idx + 1] - signal[idx];
    }
  }

  // Hanning Coefficients from numpy: python -c 'import numpy;print(numpy.hanning(64))'
  // Note: Harcoded and must be updated if constexpr dataLength is changed. Prevents the need to
  // use cosf() which results in an extra ~5KB in storage.
  // This data is symetrical so just using the first half (saves 128B when dataLength is 64).
  static constexpr float hanning[Ppg::dataLength >> 1] {
    0.0f,        0.00248461f, 0.00991376f, 0.0222136f,  0.03926189f, 0.06088921f, 0.08688061f, 0.11697778f,
    0.15088159f, 0.1882551f,  0.22872687f, 0.27189467f, 0.31732949f, 0.36457977f, 0.41317591f, 0.46263495f,
    0.51246535f, 0.56217185f, 0.61126047f, 0.65924333f, 0.70564355f, 0.75f,       0.79187184f, 0.83084292f,
    0.86652594f, 0.89856625f, 0.92664544f, 0.95048443f, 0.96984631f, 0.98453864f, 0.99441541f, 0.99937846f};

  // Applies the Hanning window over the first `length` samples, in place.
  //
  // A window shorter than dataLength strides through the same table rather than carrying a second
  // one: numpy.hanning(32) and every other entry of numpy.hanning(64) are never more than 0.03
  // apart, which is nothing next to what halving the sample count costs in resolution.
  void ApplyHanning(std::array<float, Ppg::dataLength>& signal, int length) {
    const int stride = Ppg::dataLength / length;
    int hannIdx = 0;
    for (int idx = 0; idx < length; idx++) {
      if (idx >= length >> 1) {
        hannIdx -= stride;
      }
      signal[idx] *= hanning[hannIdx];
      if (idx < length >> 1) {
        hannIdx += stride;
      }
    }
  }
}

Ppg::Ppg() {
  dataAverage.fill(0.0f);
  spectrum.fill(0.0f);
}

int8_t Ppg::Preprocess(uint16_t hrs, uint32_t als) {
  if (dataIndex < dataLength) {
    dataHRS[dataIndex++] = hrs;
  }
  alsValue = als;
  if (alsValue > alsThreshold) {
    return 1;
  }
  return 0;
}

void Ppg::UpdateAlsThreshold() {
  alsThreshold = alsValue > UINT32_MAX / alsFactor ? UINT32_MAX : alsValue * alsFactor;
}

int Ppg::HeartRate() {
  windowStatus = WindowStatus::NoWindow;
  if (dataIndex < dataLength) {
    // Not a full window yet. As soon as half of one is in, estimate from that, so the wearer is
    // shown a number a few seconds in rather than waiting out the whole window. Once per
    // acquisition only: the samples between here and a full window buy too little resolution to be
    // worth another spectrum, and it is the full window that refines the reading anyway.
    if (dataIndex < earlyDataLength || earlyEstimateTaken) {
      return 0;
    }
    earlyEstimateTaken = true;
    if (artifactRejection) {
      // A coarse half-window peak is not enough evidence for a measurement nobody can see. In
      // particular, low rates near the ROI boundary and periodic motion can look plausible here.
      // Keep the ambient-light handling, but wait for a full window before publishing anything.
      UpdateAlsThreshold();
      uncertainty = 0;
      windowStatus = WindowStatus::HeldBack;
      return 0;
    }
    const int hr = EarlyHeartRate();
    windowStatus = hr > 0 ? WindowStatus::Valid : WindowStatus::Invalid;
    return hr;
  }
  // Clear the old request before processing, so a reset requested while this window is handled
  // survives until the next one instead of being overwritten here.
  const bool init = resetSpectralAvg;
  resetSpectralAvg = false;
  int hr = ProcessHeartRate(init);
  // Make room for overlapWindow number of new samples
  for (int idx = 0; idx < dataLength - overlapWindow; idx++) {
    dataHRS[idx] = dataHRS[idx + overlapWindow];
  }
  dataIndex = dataLength - overlapWindow;
  return hr;
}

void Ppg::Reset(bool resetDaqBuffer) {
  if (resetDaqBuffer) {
    dataIndex = 0;
    // A fresh acquisition, so it gets a coarse estimate of its own. A reset that keeps the samples
    // does not: they have already been through one.
    earlyEstimateTaken = false;
  }
  ResetSpectralAverage();
  ResetHeartRateAverage();
  alsThreshold = UINT32_MAX;
  alsValue = 0;
  resetSpectralAvg = true;
  windowStatus = WindowStatus::NoWindow;
}

void Ppg::ResetSpectralAverage() {
  spectralAvgCount = 0;
  spectralAvgIndex = 0;
  spectrum.fill(0.0f);
}

void Ppg::ResetHeartRateAverage() {
  avgIndex = 0;
  dataAverage.fill(0.0f);
  lastPeakLocation = 0.0f;
  uncertainty = 0;
  hrSpread = 0.0f;
  octaveJumps = 0;
}

int Ppg::InvalidWindow() {
  // A bad window is not evidence for the old reading, so do not publish the positive survivors of the
  // previous average as fresh confirmation. Keep that average internally: when a valid window returns,
  // its spread against the new one is what makes the uncertainty honest during a transition.
  uncertainty = 0;
  UpdateAlsThreshold();
  windowStatus = WindowStatus::Invalid;
  return 0;
}

// Turns the oldest `length` samples of the acquisition buffer into a magnitude spectrum, left in vReal.
//
// A window shorter than dataLength is zero padded to it, so the bin spacing does not change and the
// region of interest and the peak search stay valid. What the missing samples cost is resolution:
// the peak comes out dataLength / length times as wide.
void Ppg::ComputeSpectrum(uint16_t length) {
  std::copy_n(dataHRS.begin(), length, vReal.begin());
  Detrend(vReal, length);
  Filter30to240(vReal, length);
  ApplyHanning(vReal, length);
  std::fill(vReal.begin() + length, vReal.end(), 0.0f);
  vImag.fill(0.0f);
  // Compute the FFT in place, then leave its magnitude in vReal.
  ArduinoFFT<float> FFT = ArduinoFFT<float>(vReal.data(), vImag.data(), dataLength, sampleFreq);
  FFT.compute(FFTDirection::Forward);
  FFT.complexToMagnitude();
}

// Locates the heart rate in the current spectrum. Returns its frequency (Hz), or 0 when the
// spectrum holds no single clean peak inside the plausible range. Clobbers vImag.
float Ppg::PeakFrequency(const float* values, float maxWidth, bool early) {
  float location = 0.0f;
  float peakWidth = 0.0f;
  const int top = SpectrumArgMax(values, hrROIbegin, hrROIend);
  float max = values[top];
  float signalToNoiseRatio = SignalToNoise(values, hrROIbegin, hrROIend, max);
  if (signalToNoiseRatio > signalToNoiseThreshold && values[0] < dcThreshold * max) {
    // A pulse is not a sine, so its spectrum carries a second harmonic at twice the heart rate, and
    // Detrend differentiates, which weighs every bin by its frequency: a harmonic half the height
    // of the fundamental in the raw signal comes out level with it. Left to the peak search, the two
    // read as two candidates and the window is thrown away, or the harmonic wins and the heart rate
    // is reported doubled. So the search ends below the harmonic. A real peak at half the strongest
    // frequency identifies the lower one as the heart rate only when the strongest has no significant
    // harmonic of its own. That guard keeps a real 120 bpm pulse with a 60 bpm arm swing at 120.
    //
    // The same reasoning applies below minHR, but there the lower peak must not become a reading:
    // fold to it and let the range check reject it. Half-window spectra are wider and can merge the
    // fundamental and harmonic into one skirt, so their ambiguous cases are held back instead.
    // These are conservative evidence checks, not a claim that every below-minimum signal can be
    // identified at this resolution.
    const bool fullWindow = !early;
    float searchEnd = static_cast<float>(hrROIend);
    const int halfBin = (top + 1) / 2;
    const float fundamental = top >= 2 * hrROIbegin ? PeakNear(values, halfBin) : 0.0f;
    const float secondHarmonic = PeakNear(values, 2 * top);
    const float halfMax = MaxNear(values, halfBin);
    const bool halfFrequencyBelowMinimum = top < 2.0f * minHR / freqResolution;

    // A below-minimum fundamental with only skirt evidence must not be published as its harmonic.
    if (fullWindow && halfFrequencyBelowMinimum && fundamental > 0.0f && fundamental < fundamentalThreshold * max &&
        halfMax >= artifactHarmonicThreshold * max) {
      return 0.0f;
    }
    // At low SNR, or below the supported fundamental range, a weak local peak plus a substantial
    // half-frequency skirt is ambiguous. Reject it when the next harmonic does not resolve it.
    if (fullWindow && (signalToNoiseRatio < 2.0f * signalToNoiseThreshold || halfFrequencyBelowMinimum) &&
        top >= 2 * hrROIbegin && top <= lowHarmonicMaxBin && halfMax >= artifactHarmonicThreshold * max &&
        fundamental < fundamentalThreshold * max && secondHarmonic < lowSkirtHarmonicThreshold * max) {
      return 0.0f;
    }

    const bool secondHarmonicComputable = 2 * top + 1 < spectrumLength - 1;
    if (early && secondHarmonicComputable && secondHarmonic < secondHarmonicThreshold * max &&
        (halfFrequencyBelowMinimum || fundamental < fundamentalThreshold * max)) {
      return 0.0f;
    }
    // A merged early skirt can have no local half-frequency maximum at all. MaxNear() still sees
    // its energy; withhold the coarse estimate rather than turning that energy into a doubled rate.
    if (early && top >= earlyHarmonicMinBin && top <= lowHarmonicMaxBin && fundamental == 0.0f &&
        secondHarmonic < earlySkirtHarmonicThreshold * max &&
        (halfFrequencyBelowMinimum || halfMax >= fundamentalThreshold * max)) {
      return 0.0f;
    }

    const bool weakLowFundamental = fullWindow && top <= weakLowFundamentalMaxBin && fundamental > 0.0f &&
                                    fundamental < fundamentalThreshold * max && secondHarmonic < secondHarmonicThreshold * max;
    bool foldedLowFundamental = false;
    if ((fundamental >= fundamentalThreshold * max &&
         (secondHarmonic < secondHarmonicThreshold * max || halfFrequencyBelowMinimum)) ||
        weakLowFundamental) {
      foldedLowFundamental = fullWindow;
      max = fundamental;
      searchEnd = 0.75f * static_cast<float>(top);
    } else if (secondHarmonic > 0.0f) {
      searchEnd = std::min(searchEnd, 1.5f * static_cast<float>(top));
    }
    // Reuse VImag for interpolation x values passed to PeakSearch
    for (int idx = 0; idx < dataLength; idx++) {
      vImag[idx] = idx;
    }
    location = PeakSearch(vImag.data(),
                          values,
                          peakDetectionThreshold * max,
                          peakWidth,
                          static_cast<float>(hrROIbegin),
                          searchEnd,
                          spectrum.size());
    location *= freqResolution;
    // Interpolation can move a below-minimum partner just across the boundary. Half a bin is the
    // resolution floor, so do not turn that boundary error into a valid low reading. Valid rates
    // above this branch's strongest-peak limit are not affected by this conservative margin.
    if (foldedLowFundamental && halfFrequencyBelowMinimum && location < minHR + freqResolution / 2.0f) {
      location = 0.0f;
    }
  }
  // Peak too wide? (broad spectrum noise or large, rapid HR change)
  if (peakWidth > maxWidth) {
    location = 0.0f;
  }
  // Check HR limits
  if (location < minHR || location > maxHR) {
    location = 0.0f;
  }
  return location;
}

// A coarse estimate from the first half window, published while the rest of the window fills.
//
// It leaves the running spectral average and the heart rate average alone on purpose. Those belong
// to the full length windows: half a window has half the magnitude and twice the peak width, so
// averaging one into them would bias every reading that follows.
int Ppg::EarlyHeartRate() {
  ComputeSpectrum(earlyDataLength);
  std::copy_n(vReal.begin(), spectrumLength, spectrum.begin());
  // Written straight into the spectrum the peak search reads, so make sure the first full window
  // replaces it rather than averaging itself with it.
  resetSpectralAvg = true;
  // Half the samples spread the peak over twice the bins, which the width limit has to allow for.
  const float location = PeakFrequency(spectrum.data(),
                                       maxPeakWidth * static_cast<float>(dataLength) / static_cast<float>(earlyDataLength),
                                       true);
  // Arm ambient light rejection now rather than seconds from now, when the full window lands.
  UpdateAlsThreshold();
  if (location == 0.0f) {
    return 0;
  }
  uncertainty = ResolutionBpm(earlyDataLength);
  return static_cast<int>((location * 60.0f) + 0.5f);
}

// Pass init == true to reset spectral averaging. Status() says whether the return value is new
// evidence, an invalid window, or a valid window held back for confirmation.
int Ppg::ProcessHeartRate(bool init) {
  windowSerial++;
  ComputeSpectrum(dataLength);
  // Movement rejected on the raw samples never enters the spectral history.
  const bool artifact = artifactRejection && HasMotionArtifact();
  if (artifact) {
    const int result = InvalidWindow();
    windowStatus = WindowStatus::Artifact;
    return result;
  }

  const float currentLocation = PeakFrequency(vReal.data(), maxPeakWidth, false);
  // Continuous periodic motion can inflate every raw segment's swing and hide from the wander
  // gate. A pulse normally carries its second harmonic, while a near-sinusoidal footstep or strap
  // motion does not. Reject an unsupported published peak before it enters the spectral history,
  // so it cannot keep confirming itself after the movement stops.
  if (artifactRejection && currentLocation > 0.0f && !HasHarmonicSupport(vReal.data(), currentLocation)) {
    const int result = InvalidWindow();
    windowStatus = WindowStatus::Artifact;
    return result;
  }
  SpectrumAverage(vReal.data(), init);
  // The current window can veto the historical average: otherwise old spectra keep publishing a
  // pulse after the signal has disappeared. The finite history still ages every old spectrum out.
  if (currentLocation == 0.0f) {
    return InvalidWindow();
  }
  float location = PeakFrequency(spectrum.data(), maxPeakWidth, false);
  if (location == 0.0f) {
    return InvalidWindow();
  }
  UpdateAlsThreshold();
  // A window an octave away from the reading is held back until enough of them in a row say the
  // reading is the one that is wrong. Averaged in straight away, a few of them would drag the
  // reading to a value in between that is neither.
  bool heldBack = false;
  if (lastPeakLocation > 0.0f) {
    const float ratio = location / lastPeakLocation;
    if ((ratio > 1.7f && ratio < 2.3f) || (ratio > 1.0f / 2.3f && ratio < 1.0f / 1.7f)) {
      octaveJumps++;
      heldBack = octaveJumps < octaveJumpWindows;
      if (!heldBack) {
        // The reading was the wrong octave, so is everything averaged into it
        dataAverage.fill(0.0f);
        octaveJumps = 0;
      }
    } else {
      octaveJumps = 0;
    }
  }
  if (heldBack) {
    // The old value may remain on a screen as a known reading, but this window did not confirm it.
    // In particular, do not append it to the epoch's settled evidence with a fresh uncertainty of 5.
    uncertainty = 0;
    windowStatus = WindowStatus::HeldBack;
    return 0;
  }
  location = HeartRateAverage(location);
  lastPeakLocation = location;
  const int rtn = static_cast<int>((location * 60.0f) + 0.5f);
  // The reading is the average of the windows behind it, so how far apart those windows fell is
  // what it is worth, floored at what one window can resolve.
  uncertainty = std::max(ResolutionBpm(dataLength), static_cast<uint8_t>((hrSpread * 60.0f / 2.0f) + 0.999f));
  windowStatus = WindowStatus::Valid;
  return rtn;
}

// Whether the peak at `location` Hz carries its own second harmonic. Unverifiable means accepted:
// when the harmonic falls outside the computable spectrum or no local maximum is found at the
// peak, the window is let through rather than rejected on a check that could not run. The harmonic
// search includes one bin on either side because interpolation and the window skirt can move the
// measurable maximum away from the exact integer multiple.
bool Ppg::HasHarmonicSupport(const float* values, float location) const {
  const int bin = static_cast<int>(location / freqResolution + 0.5f);
  if (bin <= 0 || 2 * bin + 1 >= spectrumLength - 1) {
    return true;
  }
  const float peak = PeakNear(values, bin);
  if (peak <= 0.0f) {
    return true;
  }
  const float harmonic = MaxNear(values, 2 * bin);
  return harmonic >= artifactHarmonicThreshold * peak;
}

// Whether the window looks like movement rather than a pulse, judged on the raw samples.
//
// At rest the baseline under the pulse is a straight line over a window, or close to one: the LED
// level drifts slowly, and breathing bends it gently. When the arm or the strap moves, blood shifts
// and the sensor's pressure on the skin changes, and the baseline lurches by many times the pulse.
// So the window is cut into segments, a line is fitted through their means, and the window is
// rejected when the means stray from that line by more than artifactWanderFactor times the swing of
// the steadiest segment, which stands for the pulse since movement only ever adds to a swing.
//
// This catches movement that shows in the baseline, not all of it: a steady walk with a snug strap
// can put a clean, periodic footstep into the signal without moving the baseline. HasHarmonicSupport
// rejects a published peak with no pulse-like harmonic, but harmonic-rich motion and motion above
// the computable harmonic range remain ambiguous. EpochReading()'s agreement over a minute is the
// last defense for those cases.
bool Ppg::HasMotionArtifact() const {
  constexpr int segmentLength = dataLength / artifactSegments;
  std::array<float, artifactSegments> means {};
  float pulse = 0.0f;
  for (int segment = 0; segment < artifactSegments; segment++) {
    uint16_t low = UINT16_MAX;
    uint16_t high = 0;
    float sum = 0.0f;
    for (int idx = segment * segmentLength; idx < (segment + 1) * segmentLength; idx++) {
      low = std::min(low, dataHRS[idx]);
      high = std::max(high, dataHRS[idx]);
      sum += static_cast<float>(dataHRS[idx]);
    }
    means[segment] = sum / static_cast<float>(segmentLength);
    const float swing = static_cast<float>(high - low);
    if (segment == 0 || swing < pulse) {
      pulse = swing;
    }
  }

  // Least squares line through the means, at positions centred on 0 so the intercept is their mean.
  float mean = 0.0f;
  for (float value : means) {
    mean += value;
  }
  mean /= static_cast<float>(artifactSegments);
  float slopeNumerator = 0.0f;
  float slopeDenominator = 0.0f;
  for (int segment = 0; segment < artifactSegments; segment++) {
    const float position = static_cast<float>(segment) - static_cast<float>(artifactSegments - 1) / 2.0f;
    slopeNumerator += position * (means[segment] - mean);
    slopeDenominator += position * position;
  }
  const float slope = slopeNumerator / slopeDenominator;

  float lowest = 0.0f;
  float highest = 0.0f;
  for (int segment = 0; segment < artifactSegments; segment++) {
    const float position = static_cast<float>(segment) - static_cast<float>(artifactSegments - 1) / 2.0f;
    const float residual = means[segment] - mean - slope * position;
    lowest = std::min(lowest, residual);
    highest = std::max(highest, residual);
  }
  return highest - lowest > artifactWanderFactor * pulse;
}

void Ppg::SpectrumAverage(const float* data, bool reset) {
  if (reset) {
    ResetSpectralAverage();
  }
  std::copy_n(data, spectrumLength, spectralHistory[spectralAvgIndex].begin());
  spectralAvgIndex = (spectralAvgIndex + 1) % spectralHistory.size();
  if (spectralAvgCount < spectralHistory.size()) {
    spectralAvgCount++;
  }

  spectrum.fill(0.0f);
  for (uint16_t history = 0; history < spectralAvgCount; history++) {
    for (uint16_t idx = 0; idx < spectrumLength; idx++) {
      spectrum[idx] += spectralHistory[history][idx];
    }
  }
  for (float& value : spectrum) {
    value /= static_cast<float>(spectralAvgCount);
  }
}

float Ppg::HeartRateAverage(float hr) {
  avgIndex++;
  avgIndex %= dataAverage.size();
  dataAverage[avgIndex] = hr;
  float avg = 0.0f;
  float total = 0.0f;
  float min = 300.0f;
  float max = 0.0f;
  for (const float& value : dataAverage) {
    if (value > 0.0f) {
      avg += value;
      if (value < min)
        min = value;
      if (value > max)
        max = value;
      total++;
    }
  }
  if (total > 0) {
    avg /= total;
    hrSpread = max - min;
  } else {
    avg = 0.0f;
    hrSpread = 0.0f;
  }
  return avg;
}
