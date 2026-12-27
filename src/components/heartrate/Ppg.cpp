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

  float PeakSearch(float* xVals, float* yVals, float threshold, float& width, float start, float end, int length) {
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

  float SpectrumMean(const std::array<float, Ppg::spectrumLength>& signal, int start, int end) {
    int total = 0;
    float mean = 0.0f;
    for (int idx = start; idx < end; idx++) {
      mean += signal.at(idx);
      total++;
    }
    if (total > 0) {
      mean /= static_cast<float>(total);
    }
    return mean;
  }

  float SignalToNoise(const std::array<float, Ppg::spectrumLength>& signal, int start, int end, float max) {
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

  int SpectrumArgMax(const std::array<float, Ppg::spectrumLength>& data, int start, int end) {
    int argMax = start;
    for (int idx = start; idx < end; idx++) {
      if (data.at(idx) > data.at(argMax)) {
        argMax = idx;
      }
    }
    return argMax;
  }

  // Height of the highest local maximum within a bin of `center`, or 0 when there is none. Used to
  // look for the harmonic partner of the strongest peak, half or twice its frequency.
  float PeakNear(const std::array<float, Ppg::spectrumLength>& data, int center) {
    float peak = 0.0f;
    for (int idx = std::max(center - 1, 1); idx <= center + 1 && idx < Ppg::spectrumLength - 1; idx++) {
      if (data.at(idx) > data.at(idx - 1) && data.at(idx) >= data.at(idx + 1) && data.at(idx) > peak) {
        peak = data.at(idx);
      }
    }
    return peak;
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
  if (dataIndex < dataLength) {
    // Not a full window yet. As soon as half of one is in, estimate from that, so the wearer is
    // shown a number a few seconds in rather than waiting out the whole window. Once per
    // acquisition only: the samples between here and a full window buy too little resolution to be
    // worth another spectrum, and it is the full window that refines the reading anyway.
    if (dataIndex < earlyDataLength || earlyEstimateTaken) {
      return 0;
    }
    earlyEstimateTaken = true;
    return EarlyHeartRate();
  }
  int hr = ProcessHeartRate(resetSpectralAvg);
  resetSpectralAvg = false;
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
  avgIndex = 0;
  dataAverage.fill(0.0f);
  lastPeakLocation = 0.0f;
  alsThreshold = UINT32_MAX;
  alsValue = 0;
  resetSpectralAvg = true;
  spectrum.fill(0.0f);
  uncertainty = 0;
  hrSpread = 0.0f;
  octaveJumps = 0;
}

// Turns the oldest `length` samples of the acquisition buffer into a power spectrum, left in vReal.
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
  // Compute in place power spectrum
  ArduinoFFT<float> FFT = ArduinoFFT<float>(vReal.data(), vImag.data(), dataLength, sampleFreq);
  FFT.compute(FFTDirection::Forward);
  FFT.complexToMagnitude();
}

// Locates the heart rate in the current spectrum. Returns its frequency (Hz), or 0 when the
// spectrum holds no single clean peak inside the plausible range. Clobbers vImag.
float Ppg::PeakFrequency(float maxWidth) {
  float location = 0.0f;
  float peakWidth = 0.0f;
  const int top = SpectrumArgMax(spectrum, hrROIbegin, hrROIend);
  float max = spectrum.at(top);
  float signalToNoiseRatio = SignalToNoise(spectrum, hrROIbegin, hrROIend, max);
  if (signalToNoiseRatio > signalToNoiseThreshold && spectrum.at(0) < dcThreshold * max) {
    // A pulse is not a sine, so its spectrum carries a second harmonic at twice the heart rate, and
    // Detrend differentiates, which weighs every bin by its frequency: a harmonic half the height
    // of the fundamental in the raw signal comes out level with it. Left to the peak search, the two
    // read as two candidates and the window is thrown away, or the harmonic wins and the heart rate
    // is reported doubled. So the search ends below the harmonic. When a real peak sits at half the
    // frequency of the strongest one, the strongest is the harmonic and the lower one the heart rate.
    float searchEnd = static_cast<float>(hrROIend);
    const float fundamental = top >= 2 * hrROIbegin ? PeakNear(spectrum, (top + 1) / 2) : 0.0f;
    if (fundamental >= harmonicThreshold * max) {
      max = fundamental;
      searchEnd = 0.75f * static_cast<float>(top);
    } else if (PeakNear(spectrum, 2 * top) > 0.0f) {
      searchEnd = std::min(searchEnd, 1.5f * static_cast<float>(top));
    }
    // Reuse VImag for interpolation x values passed to PeakSearch
    for (int idx = 0; idx < dataLength; idx++) {
      vImag[idx] = idx;
    }
    location = PeakSearch(vImag.data(),
                          spectrum.data(),
                          peakDetectionThreshold * max,
                          peakWidth,
                          static_cast<float>(hrROIbegin),
                          searchEnd,
                          spectrum.size());
    location *= freqResolution;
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
  const float location = PeakFrequency(maxPeakWidth * static_cast<float>(dataLength) / static_cast<float>(earlyDataLength));
  // Arm ambient light rejection now rather than seconds from now, when the full window lands.
  UpdateAlsThreshold();
  if (location == 0.0f) {
    return 0;
  }
  uncertainty = ResolutionBpm(earlyDataLength);
  return static_cast<int>((location * 60.0f) + 0.5f);
}

// Pass init == true to reset spectral averaging.
// Returns -1 (Reset Acquisition), 0 (Unable to obtain HR) or HR (BPM).
int Ppg::ProcessHeartRate(bool init) {
  ComputeSpectrum(dataLength);
  SpectrumAverage(vReal.data(), spectrum.data(), spectrum.size(), init);
  // A rejected window counts as a bad one, so it restarts the spectral average and ages out of the
  // heart rate average like any other, and is not published (see the end).
  const bool artifact = artifactRejection && HasMotionArtifact();
  peakLocation = artifact ? 0.0f : PeakFrequency(maxPeakWidth);
  // Reset spectral averaging if bad reading
  if (peakLocation == 0.0f) {
    resetSpectralAvg = true;
  }
  // Set the ambient light threshold and return HR in BPM
  UpdateAlsThreshold();
  // A window an octave away from the reading is held back until enough of them in a row say the
  // reading is the one that is wrong. Averaged in straight away, a few of them would drag the
  // reading to a value in between that is neither.
  bool heldBack = false;
  if (peakLocation > 0.0f && lastPeakLocation > 0.0f) {
    const float ratio = peakLocation / lastPeakLocation;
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
  // Get current average HR. If HR reduced to zero, return -1 (reset) else HR
  peakLocation = heldBack ? lastPeakLocation : HeartRateAverage(peakLocation);
  int rtn = -1;
  if (peakLocation == 0.0f && lastPeakLocation > 0.0f) {
    lastPeakLocation = 0.0f;
  } else {
    lastPeakLocation = peakLocation;
    rtn = static_cast<int>((peakLocation * 60.0f) + 0.5f);
  }
  // The reading is the average of the windows behind it, so how far apart those windows fell is
  // what it is worth, floored at what one window can resolve.
  uncertainty = 0;
  if (rtn > 0) {
    uncertainty = std::max(ResolutionBpm(dataLength), static_cast<uint8_t>((hrSpread * 60.0f / 2.0f) + 0.999f));
  }
  // The average of the windows before a rejected one is still a number, but publishing it would
  // hand whoever collects readings the same value again as if this window had confirmed it. Nothing
  // new, which is what 0 tells the task.
  if (artifact && rtn > 0) {
    return 0;
  }
  return rtn;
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
// can put a clean, periodic footstep into the signal without moving the baseline, and nothing in
// the signal alone tells that from a pulse. EpochReading()'s agreement over a minute is what stands
// against that.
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

void Ppg::SpectrumAverage(const float* data, float* spectrum, int length, bool reset) {
  if (reset) {
    spectralAvgCount = 0;
  }
  float count = static_cast<float>(spectralAvgCount);
  for (int idx = 0; idx < length; idx++) {
    spectrum[idx] = (spectrum[idx] * count + data[idx]) / (count + 1);
  }
  if (spectralAvgCount < spectralAvgMax) {
    spectralAvgCount++;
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
