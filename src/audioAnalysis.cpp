#include "audioAnalysis.h"
#include "animationPrimitives.h"
#include <math.h>

float AudioTrend::update(float rms) {
  history[next] = rms;
  next = (next + 1) % capacity;
  if (count < capacity) ++count;
  if (count < 10) return 0.f;

  // Compare equally sized halves, skipping the oldest sample for odd lengths.
  const int half = count / 2;
  float recent = 0.f, older = 0.f;
  for (int i = 0; i < half; ++i) {
    const int index = next + capacity - 2 * half + i;
    older += history[index % capacity];
    recent += history[(index + half) % capacity];
  }
  const float change = older > 1e-6f ? 5.f * (recent - older) / older : 0.f;
  trend += .1f * (fmaxf(-1.f, fminf(1.f, change)) - trend);
  return trend;
}

namespace {
void fftRadix2(float* re, float* im, int n) {
  constexpr float kTwoPi = 6.28318530718f;
  int j = 0;
  for (int i = 1; i < n; ++i) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      const float tr = re[i];
      re[i] = re[j];
      re[j] = tr;
      const float ti = im[i];
      im[i] = im[j];
      im[j] = ti;
    }
  }
  for (int len = 2; len <= n; len <<= 1) {
    const int half = len >> 1;
    const float ang = -kTwoPi / float(len);
    const float wcr = cosf(ang);
    const float wci = sinf(ang);
    for (int i = 0; i < n; i += len) {
      float wr = 1.f;
      float wi = 0.f;
      for (int k = 0; k < half; ++k) {
        const float ur = re[i + k];
        const float ui = im[i + k];
        const float vr = re[i + k + half] * wr - im[i + k + half] * wi;
        const float vi = re[i + k + half] * wi + im[i + k + half] * wr;
        re[i + k] = ur + vr;
        im[i + k] = ui + vi;
        re[i + k + half] = ur - vr;
        im[i + k + half] = ui - vi;
        const float nwr = wr * wcr - wi * wci;
        wi = wr * wci + wi * wcr;
        wr = nwr;
      }
    }
  }
}
}  // namespace

void MicHighPass::process(int32_t* words, unsigned count) {
  // Two trapezoidal integrators keep the low cutoff stable in single precision.
  constexpr float damping = 1.41421356f;
  const float g = tanf(3.14159265f * 40.f / SAMPLE_RATE);
  const float gain = 1.f / (1.f + g * (g + damping));
  for (unsigned i = 0; i < count; ++i) {
    const float x = float(words[i] >> 8);
    const float high = (x - (damping + g) * bandState - lowState) * gain;
    const float band = bandState + g * high;
    bandState = band + g * high;
    lowState += 2.f * g * band;
    const float sample = fmaxf(-8388608.f, fminf(8388607.f, high));
    words[i] = int32_t(sample + (sample < 0.f ? -0.5f : 0.5f)) * 256;
  }
}

RawAudioStats measureRawAudioStats(const int32_t* words, unsigned count) {
  RawAudioStats stats;
  if (!words || count == 0) return stats;
  double sum = 0.0;
  for (unsigned i = 0; i < count; ++i) {
    sum += double(words[i] >> 8);
  }
  const float mean = float(sum / double(count));
  double energy = 0.0;
  float peakAbs = 0.f;
  for (unsigned i = 0; i < count; ++i) {
    const float ac = float(words[i] >> 8) - mean;
    energy += double(ac) * double(ac);
    const float a = fabsf(ac);
    if (a > peakAbs) peakAbs = a;
  }
  stats.rms = sqrtf(float(energy / double(count)));
  stats.peakAbs = peakAbs;
  return stats;
}

PreparedPcm prepareDetectorSamples(const int32_t* words, int16_t* out,
                                   unsigned count, float floor, float reference) {
  PreparedPcm result{};
  if (!words || !out || count == 0) return result;

  double sum = 0.0;
  for (unsigned i = 0; i < count; ++i) {
    sum += double(words[i] >> 8);  // Signed 24-bit sample, left-aligned in 32-bit I2S slot.
  }
  const float mean = float(sum / double(count));

  double energy = 0.0;
  for (unsigned i = 0; i < count; ++i) {
    const float ac = float(words[i] >> 8) - mean;
    energy += double(ac) * double(ac);
  }
  result.rms = sqrtf(float(energy / double(count)));
  const float safeFloor = fmaxf(0.f, floor);
  if (result.rms <= safeFloor) {
    for (unsigned i = 0; i < count; ++i) out[i] = 0;
    result.silent = true;
    return result;
  }

  result.silent = false;
  // Smooth noise-floor attenuation avoids abrupt gating clicks right above floor,
  // while 4096 / reference leaves ~18 dB of transient headroom below int16 full scale.
  const float gate = (result.rms - safeFloor) / result.rms;
  const float scale = (4096.f / fmaxf(1.f, reference)) * gate;
  for (unsigned i = 0; i < count; ++i) {
    const float sample = (float(words[i] >> 8) - mean) * scale;
    out[i] = int16_t(fminf(32767.f, fmaxf(-32768.f, sample)));
  }
  return result;
}

float normalizeTempoBpm(float bpm) {
  if (!(bpm > 20.f) || bpm > 600.f) return 0.f;
  while (bpm > 160.f) bpm *= 0.5f;
  while (bpm < 60.f) bpm *= 2.f;
  return bpm;
}

TempoSpectrumAnalyzer::TempoSpectrumAnalyzer() {
  initTables();
}

void TempoSpectrumAnalyzer::initTables() {
  constexpr float kTwoPi = 6.28318530718f;
  for (int i = 0; i < SAMPLES; ++i) {
    hann[i] = 0.5f * (1.f - cosf(kTwoPi * float(i) / float(SAMPLES - 1)));
  }
  constexpr float fmin = 65.f;
  constexpr float fmax = 6400.f;
  const float lr = logf(fmax / fmin);
  const float denom = 2.f * float(FFT_BANDS - 1);
  float edges[FFT_BANDS + 1];
  edges[0] = fmin * expf(-lr / denom);
  for (int i = 1; i < FFT_BANDS; ++i) {
    edges[i] = fmin * expf(lr * float(2 * i - 1) / denom);
  }
  edges[FFT_BANDS] = fminf(float(SAMPLE_RATE) * 0.5f, fmax * expf(lr / denom));

  const float df = float(SAMPLE_RATE) / float(SAMPLES);
  constexpr int numRaw = SAMPLES / 2 + 1;
  for (int k = 0; k < numRaw; ++k) {
    const float freq = float(k) * df;
    int lo = 0;
    int hi = FFT_BANDS - 1;
    while (lo < hi) {
      const int mid = (lo + hi + 1) / 2;
      if (edges[mid] <= freq) lo = mid;
      else hi = mid - 1;
    }
    lut[k] = uint8_t(lo);
  }
  kStart = int(ceilf((edges[0] - 0.5f * df) / df));
  if (kStart < 1) kStart = 1;
  kEnd = int(ceilf((edges[FFT_BANDS] + 0.5f * df) / df));
  if (kEnd > numRaw) kEnd = numRaw;

  int counts[FFT_BANDS] = {};
  for (int k = kStart; k < kEnd; ++k) ++counts[lut[k]];
  for (int b = 0; b < FFT_BANDS; ++b) {
    invBandScale[b] = counts[b] > 0 ? (1.f / (float(counts[b]) * float(SAMPLES))) : 0.f;
  }
  tablesReady = true;
}

void TempoSpectrumAnalyzer::reset() {
  for (float& s : curSamples) s = 0.f;
  for (float& s : prevHalf) s = 0.f;
  for (float& f : bandFast) f = 0.f;
  for (float& s : bandSlow) s = 0.f;
  bandModEma = 0.f;
  havePrevHalf = false;
  haveBands = false;
}

void TempoSpectrumAnalyzer::extractOne(const float* firstHalf, const float* secondHalf,
                                       float* outBands, float* outDomHz) {
  constexpr int H = SAMPLES / 2;
  double sum = 0.0;
  for (int i = 0; i < H; ++i) sum += double(firstHalf[i]);
  for (int i = 0; i < H; ++i) sum += double(secondHalf[i]);
  const float mean = float(sum / double(SAMPLES));

  for (int i = 0; i < H; ++i) {
    re[i] = (firstHalf[i] - mean) * hann[i];
    im[i] = 0.f;
  }
  for (int i = 0; i < H; ++i) {
    re[H + i] = (secondHalf[i] - mean) * hann[H + i];
    im[H + i] = 0.f;
  }
  fftRadix2(re, im, SAMPLES);

  for (int b = 0; b < FFT_BANDS; ++b) outBands[b] = 0.f;
  int peakK = kStart;
  float peakMag = 0.f;
  for (int k = kStart; k < kEnd; ++k) {
    const float mag = sqrtf(re[k] * re[k] + im[k] * im[k]);
    im[k] = mag;
    outBands[lut[k]] += mag;
    if (mag > peakMag) {
      peakMag = mag;
      peakK = k;
    }
  }
  for (int b = 0; b < FFT_BANDS; ++b) {
    outBands[b] *= invBandScale[b];
  }
  if (outDomHz) {
    if (peakMag > 1e-3f) {
      float peakPos = float(peakK);
      if (peakK > kStart && peakK + 1 < kEnd) {
        const float magL = im[peakK - 1];
        const float magR = im[peakK + 1];
        const float denom = magL - 2.f * peakMag + magR;
        if (denom < -1e-6f) {
          peakPos += fmaxf(-0.5f, fminf(0.5f, 0.5f * (magL - magR) / denom));
        }
      }
      *outDomHz = peakPos * (float(SAMPLE_RATE) / float(SAMPLES));
    } else {
      *outDomHz = 0.f;
    }
  }
}

TempoSpectrumResult TempoSpectrumAnalyzer::analyze(const int32_t* words,
                                                   unsigned count,
                                                   float dtSeconds) {
  TempoSpectrumResult res;
  if (!words || count != SAMPLES) return res;
  if (!tablesReady) initTables();

  constexpr int H = SAMPLES / 2;
  for (unsigned i = 0; i < SAMPLES; ++i) {
    curSamples[i] = float(words[i] >> 8);
  }

  if (havePrevHalf) {
    extractOne(prevHalf, curSamples, res.prevHalfBands, nullptr);
  } else {
    extractOne(curSamples, curSamples + H, res.prevHalfBands, nullptr);
  }
  extractOne(curSamples, curSamples + H, res.curBands, &res.dominantFreqHz);

  for (int i = 0; i < H; ++i) prevHalf[i] = curSamples[H + i];
  havePrevHalf = true;

  const float dt = fminf(0.2f, fmaxf(0.004f, dtSeconds));
  const float aFast = Animation::smoothingTimeConstant(dt, 0.16f);
  const float aSlow = Animation::smoothingTimeConstant(dt, 2.0f);
  float bModSum = 0.f;
  float bassRise = 0.f, midRise = 0.f, highRise = 0.f;
  for (int b = 0; b < FFT_BANDS; ++b) {
    const float bv = 0.5f * (res.prevHalfBands[b] + res.curBands[b]);
    if (!haveBands) {
      bandFast[b] = bv;
      bandSlow[b] = bv;
    } else {
      // Compare against the recent spectrum before incorporating this hop.
      // Limit the vote of a single bin (e.g. persistent hum or mic rumble).
      const float ratio = fminf(4.f, bv / fmaxf(1.f, bandFast[b]));
      if (b < 5) bassRise += ratio;
      else if (b < 10) midRise += ratio;
      else highRise += ratio;
      bandFast[b] = Animation::approach(bandFast[b], bv, aFast);
      bandSlow[b] = Animation::approach(bandSlow[b], bv, aSlow);
    }
    if (b < 12) {
      bModSum += fabsf(bandFast[b] - bandSlow[b]) / fmaxf(1e-4f, bandSlow[b]);
    }
  }
  if (!haveBands) {
    haveBands = true;
    bandModEma = 0.f;
  } else {
    bandModEma = Animation::approach(
        bandModEma, bModSum / 12.f, Animation::smoothingTimeConstant(dt, 1.5f));
  }
  // The six high bands average many FFT bins each, so a much smaller
  // simultaneous rise is meaningful there than in the single-bin bass.
  res.attack = bassRise > 5.f * 1.90f || midRise > 5.f * 1.80f || highRise > 6.f * 1.28f;
  res.bandMod = bandModEma;
  res.valid = true;
  return res;
}

void AudioAutoGain::reset() {
  initialized = false;
  gateOpen = false;
  warmupSec = 0.f;
  floorEst = 50.f;
  refEst = 1500.f;
  envRms = 50.f;
  for (int i = 0; i < kSubWindows; ++i) {
    subMin[i] = 50.f;
    subMax[i] = 50.f;
  }
  subFilled = 0;
  subIdx = 0;
  curSubMin = 0.f;
  curSubMax = 0.f;
  subElapsed = 0.f;
}

AutoGainResult AudioAutoGain::update(float rms, float peakAbs, float dtSeconds,
                                     bool enabled, float manualFloor, float manualRef,
                                     bool musicActive) {
  AutoGainResult out;
  const float safeRms = fmaxf(0.f, rms);
  const float safePeak = fmaxf(safeRms, peakAbs);

  if (!enabled) {
    out.floor = fmaxf(0.f, manualFloor);
    out.reference = fmaxf(1.f, manualRef);
    out.silent = safeRms <= out.floor;
    out.autoActive = false;
    gateOpen = !out.silent;
    return out;
  }

  const float dt = fminf(0.2f, fmaxf(0.004f, dtSeconds));
  if (!initialized) {
    // Initial empty DMA blocks tell us nothing about the room.
    if (safeRms == 0.f) return out;
    // A loud or bright start is more likely to be music. Open immediately
    // while letting quieter rooms seed above the old 120-unit cap.
    const bool musicStart = safeRms >= 1000.f || musicActive;
    floorEst = fmaxf(5.f, musicStart ? fminf(safeRms, 120.f) : safeRms);
    refEst = fmaxf(fmaxf(floorEst * 5.f, 250.f), safeRms * 1.15f);
    envRms = safeRms;
    for (int i = 0; i < kSubWindows; ++i) {
      subMin[i] = envRms;
      subMax[i] = envRms;
    }
    subFilled = 0;
    subIdx = 0;
    curSubMin = envRms;
    curSubMax = envRms;
    subElapsed = 0.f;
    warmupSec = 0.f;
    gateOpen = false;
    initialized = true;
  }

  warmupSec = fminf(10.f, warmupSec + dt);
  // 0.22s RMS envelope smooths away frame-to-frame 1/f fan fluctuations while
  // preserving beat-level music modulation across sub-windows.
  envRms = Animation::approach(envRms, safeRms, Animation::smoothingTimeConstant(dt, 0.22f));

  // Sliding 6.0s minimum-statistics window (4 x 1.5s sub-windows) to distinguish
  // steady background noise (AC/fan) from dynamically or spectrally modulated music.
  if (envRms < curSubMin) curSubMin = envRms;
  if (envRms > curSubMax) curSubMax = envRms;
  subElapsed += dt;
  if (subElapsed >= 1.5f) {
    subMin[subIdx] = curSubMin;
    subMax[subIdx] = curSubMax;
    subIdx = (subIdx + 1) % kSubWindows;
    if (subFilled < kSubWindows) ++subFilled;
    curSubMin = envRms;
    curSubMax = envRms;
    subElapsed = 0.f;
  }

  float winMin = curSubMin;
  float winMax = curSubMax;
  for (int i = 0; i < subFilled; ++i) {
    if (subMin[i] < winMin) winMin = subMin[i];
    if (subMax[i] > winMax) winMax = subMax[i];
  }
  const float fullMod = winMax / fmaxf(1.f, winMin);

  // Average quiet startup blocks for up to 320 ms. A sudden doubling
  // opens the gate without including the attack in the room estimate.
  // After calibration use asymmetric floor tracking:
  // - Fast drop whenever room gets quieter (locks onto quiet room in ~1s).
  // - Slow rise ONLY after a full 6s window proves both scalar envelope modulation (< 1.32x)
  //   AND spectral/rhythm music activity are absent, blocking brickwall-EDM creep.
  if (calibrating() && musicActive) {
    floorEst = fminf(floorEst, 120.f);
  } else if (calibrating() && safeRms < 2.f * floorEst) {
    floorEst += (safeRms - floorEst) * (dt / warmupSec);
  } else if (safeRms < floorEst) {
    const float downTau = warmupSec < 2.f ? 0.15f : 0.45f;
    floorEst = Animation::approach(floorEst, safeRms, Animation::smoothingTimeConstant(dt, downTau));
  } else if (warmupSec >= 6.0f && subFilled >= kSubWindows &&
             fullMod < 1.32f && !musicActive && winMin > floorEst) {
    floorEst = Animation::approach(floorEst, winMin, Animation::smoothingTimeConstant(dt, 6.0f));
  }
  floorEst = fmaxf(5.f, fminf(200000.f, floorEst));

  // Margin (~+2.6 dB + small INMP441 thermal offset) keeps silence clean while opening on quiet songs.
  const float effectiveFloor = fmaxf(12.f, floorEst * 1.35f + 12.f);

  // Schmitt-trigger hysteresis prevents rapid chatter right at the noise-floor edge.
  if (!gateOpen) {
    if (safeRms > effectiveFloor * 1.15f) gateOpen = true;
  } else {
    if (safeRms < effectiveFloor * 0.92f) gateOpen = false;
  }
  const bool silent = !gateOpen;

  // Program-loudness reference tracker + instantaneous peak-headroom guard.
  // Slower 0.75s attack lets single 80 ms kicks pass un-squashed while still tracking loudness,
  // and 31000 cap engages only when true int16 hard clipping is imminent.
  const float peakGuardRef = safePeak * (4096.f / 31000.f);
  const float targetRef = fmaxf(safeRms * 1.15f, peakGuardRef);
  if (!silent) {
    if (targetRef > refEst) {
      refEst = Animation::approach(refEst, targetRef, Animation::smoothingTimeConstant(dt, 0.75f));
    } else if (safeRms > effectiveFloor * 1.6f) {
      refEst = Animation::approach(refEst, targetRef, Animation::smoothingTimeConstant(dt, 10.0f));
    }
  }
  // Freeze refEst during silence so gain never pumps up between tracks.
  refEst = fmaxf(refEst, fmaxf(effectiveFloor * 4.0f, 200.f));

  out.floor = effectiveFloor;
  out.reference = fmaxf(refEst, peakGuardRef);
  out.silent = silent;
  out.autoActive = true;
  return out;
}

void AudioFrameTracker::reset() {
  levelHold = 0;
  for (float& h : bandHold) h = 0;
  fluxReady = false;
  bassCoherence = bassWeight = 1.f;
  rawScale = 1.f;
  for (float& s : bandScale) s = 0.f;
  for (float& l : prevLog) l = 0;
  for (float& l : prevLog2) l = 0;
  for (float& n : novelty) n = 0;
  noveltyHead = 0;
  noveltyCount = 0;
  noveltyMean = 0;
  prevNovelty = 0;
  for (float& a : acfBuf) a = 0;
  for (float& f : scanFourier) f = 0;
  for (float& f : scanFourier2) f = 0;
  for (float& h : scanHybrid) h = 0;
  for (float& b : tempoBelief) b = 0;
  scanPhase = 0;
  avgHopDt = 0.032f;
  scanHopRate = 31.25f;
  smoothBpm = 0;
  tempoConfidence = 0;
  lastPeakRatio = 0;
  lastAcf = 0;
  lastFourier = 0;
  tempoLocked = false;
  tracking = tapped = heardSignal = false;
  resetMeter();
  tapCount = 0;
  tapBeat = 1;
  tapBeatPending = false;
  tapDownbeatPending = false;
  clockPhase = 0;
  followEighths = false;
  phaseCos = 0;
  phaseSin = 0;
  clockBeat = 1;
}

void AudioFrameTracker::tapTempo(uint32_t nowMs) {
  bool freshSequence = (tapCount == 0);
  if (tapCount > 0) {
    const uint32_t gap = uint32_t(nowMs - tapTimes[tapCount - 1]);
    if (gap < 150) return;  // Debounce accidental double-tap
    if (gap > 2200) {
      freshSequence = true;
    } else if (tapCount >= 2) {
      const uint32_t prevGap = uint32_t(tapTimes[tapCount - 1] - tapTimes[tapCount - 2]);
      if (prevGap > 0) {
        const float ratio = float(gap) / float(prevGap);
        if (ratio < 0.65f || ratio > 1.54f) freshSequence = true;
      }
    }
  }
  if (freshSequence) {
    tapCount = 1;
    tapTimes[0] = nowMs;
    tapBeat = 1;
    clockBeat = 1;
  } else {
    if (tapCount < 6) {
      tapTimes[tapCount++] = nowMs;
    } else {
      for (int i = 1; i < 6; ++i) tapTimes[i - 1] = tapTimes[i];
      tapTimes[5] = nowMs;
    }
    tapBeat = uint8_t((tapBeat % 4) + 1);
    clockBeat = tapBeat;
  }
  resetMeter();
  tapped = true;
  // Align beat phase immediately onto the tap & queue an instant beat pulse on the tree.
  clockPhase = 0.f;
  followEighths = false;
  phaseCos = 0.f;
  phaseSin = 0.f;
  tapBeatPending = true;
  if (clockBeat == 1) tapDownbeatPending = true;
  if (tapCount >= 2) {
    const uint32_t spanMs = uint32_t(tapTimes[tapCount - 1] - tapTimes[0]);
    if (spanMs > 0) {
      const float avgMs = float(spanMs) / float(tapCount - 1);
      const float bpm = fmaxf(50.f, fminf(200.f, 60000.f / avgMs));
      smoothBpm = bpm;
      tempoConfidence = 1.f;
      tempoLocked = true;
    }
  }
}

void AudioFrameTracker::scaleTempo(float factor) {
  if (!(factor > 0.f) || smoothBpm <= 0.f) return;
  const float scaled = fmaxf(50.f, fminf(200.f, smoothBpm * factor));
  smoothBpm = scaled;
  resetMeter();
  tapped = false;
  tempoLocked = true;
  if (tempoConfidence < 0.75f) tempoConfidence = 0.75f;
  // Seed belief histogram around the scaled tempo so unlocking later stays smooth.
  for (int i = 0; i < kTempoBins; ++i) {
    const float dist = fabsf(float(kMinBpm + i) - scaled);
    tempoBelief[i] = expf(-0.5f * (dist / 2.5f) * (dist / 2.5f)) * 0.6f;
  }
}

void AudioFrameTracker::setTempoLocked(bool locked) {
  // Do not turn the internal acquisition rate into a user-visible tempo.
  if (locked && smoothBpm <= 0.f) return;
  tempoLocked = locked;
  if (!locked) {
    tapped = false;
    tapCount = 0;
    tapBeat = 1;
  }
}

float AudioFrameTracker::interpAcf(float lag) const {
  if (lag < 10.f || lag >= float(kMaxAcfLag) - 0.5f) return 0.f;
  const int c = int(roundf(lag));
  if (c <= 10 || c >= kMaxAcfLag - 1) {
    const int lo = int(lag);
    const float frac = lag - float(lo);
    return acfBuf[lo] + (acfBuf[lo + 1] - acfBuf[lo]) * frac;
  }
  const float d = lag - float(c);
  const float yL = acfBuf[c - 1];
  const float yC = acfBuf[c];
  const float yR = acfBuf[c + 1];
  return yC + 0.5f * d * (yR - yL) + 0.5f * d * d * (yL - 2.f * yC + yR);
}

void AudioFrameTracker::stepSpectralFlux(const float* src, float stepDt,
                                         float& outFlux, float& outBassFlux) {
  outFlux = 0.f;
  outBassFlux = 0.f;
  if (!src) return;

  float frameMean = 0.f;
  int activeBins = 0;
  for (int b = 0; b < FFT_BANDS; ++b) {
    if (src[b] > 0.f) {
      frameMean += src[b];
      ++activeBins;
    }
  }
  frameMean = activeBins > 0 ? (frameMean / float(activeBins)) : 0.f;

  if (!fluxReady && frameMean > 1e-4f) {
    rawScale = frameMean;
    for (int b = 0; b < FFT_BANDS; ++b) {
      bandScale[b] = fmaxf(src[b], frameMean * 0.22f);
    }
  } else {
    const float scaleTau = frameMean > rawScale ? 2.5f : 4.5f;
    rawScale = fmaxf(1e-4f, Animation::approach(
        rawScale, fmaxf(1e-4f, frameMean),
        Animation::smoothingTimeConstant(stepDt, scaleTau)));
    const float bAlphaUp = Animation::smoothingTimeConstant(stepDt, 2.2f);
    const float bAlphaDn = Animation::smoothingTimeConstant(stepDt, 4.0f);
    for (int b = 0; b < FFT_BANDS; ++b) {
      const float v = fmaxf(0.f, src[b]);
      bandScale[b] = Animation::approach(
          bandScale[b], v, v > bandScale[b] ? bAlphaUp : bAlphaDn);
    }
  }

  float curLog[FFT_BANDS];
  const float minRef = fmaxf(1e-4f, rawScale * 0.22f);
  for (int b = 0; b < FFT_BANDS; ++b) {
    const float refScale = fmaxf(bandScale[b], minRef);
    curLog[b] = logf(1.f + 3.0f * fmaxf(0.f, src[b]) / refScale);
  }

  if (fluxReady) {
    // Room rumble can move the narrow bass bands independently. Keep kick
    // weighting when bass is strong or the bands rise and fall together.
    float lowSum = 0.f, lowMotion = 0.f, lowScale = 0.f;
    for (int b = 0; b < 4; ++b) {
      const float d = curLog[b] - prevLog[b];
      lowSum += d;
      lowMotion += fabsf(d);
      lowScale += bandScale[b];
    }
    if (lowMotion > 0.05f) {
      const float agreement = fabsf(lowSum) / lowMotion;
      bassCoherence += (agreement - bassCoherence) * (stepDt / 0.5f);
    }
    const float bassLevel = 0.25f * lowScale / rawScale;
    bassWeight = Animation::clamp01(fmaxf(
        (bassCoherence - 0.68f) / 0.20f, (bassLevel - 1.f) / 0.5f));
    for (int b = 0; b < FFT_BANDS; ++b) {
      // Same-band reverb-tail comparison avoids louder low bands muting mid/treble onsets.
      const float ref = fmaxf(prevLog[b], prevLog2[b] * 0.88f);
      const float diff = curLog[b] - ref;
      if (diff > 0.f) {
        const float base = b < 4 ? 1.75f : (b < 10 ? 1.10f : (b < 14 ? 0.45f : 0.15f));
        const float lightBass = b < 5 ? 0.25f : 1.f;
        const float weight = lightBass + (base - lightBass) * bassWeight;
        outFlux += diff * weight;
        if (b < 5) outBassFlux += diff;
      }
    }
  } else if (frameMean > 1e-4f) {
    fluxReady = true;
  }

  for (int b = 0; b < FFT_BANDS; ++b) {
    prevLog2[b] = prevLog[b];
    prevLog[b] = curLog[b];
  }
}

void AudioFrameTracker::runTempogramStep(float hopRate, float /*dt*/) {
  constexpr int kNoveltyMask = kNoveltyLen - 1;
  const int n = noveltyCount;
  constexpr float kTwoPi = 6.283185307f;

  if (scanPhase == 0) {
    scanHopRate = hopRate;
    for (float& a : acfBuf) a = 0.f;
    // 3-tap [0.25, 0.5, 0.25] smoothing + mean subtraction eliminates pedestal & half-integer lag split.
    float sNov[kNoveltyLen];
    float sMean = 0.f;
    for (int k = 0; k < n; ++k) {
      const float c = novelty[(noveltyHead - 1 - k) & kNoveltyMask];
      const float l = k > 0 ? novelty[(noveltyHead - k) & kNoveltyMask] : c;
      const float r = (k + 1 < n) ? novelty[(noveltyHead - 2 - k) & kNoveltyMask] : c;
      sNov[k] = 0.25f * l + 0.50f * c + 0.25f * r;
      sMean += sNov[k];
    }
    sMean /= float(n);
    float var0 = 0.f;
    for (int k = 0; k < n; ++k) {
      sNov[k] -= sMean;
      var0 += sNov[k] * sNov[k];
    }
    var0 /= float(n);
    if (var0 > 1e-6f) {
      const float invVar0 = 1.f / var0;
      for (int lag = 10; lag <= kMaxAcfLag; ++lag) {
        if (lag >= n - 8) break;
        float sum = 0.f;
        const int pairs = n - lag;
        for (int k = 0; k < pairs; ++k) {
          sum += sNov[k] * sNov[k + lag];
        }
        acfBuf[lag] = (sum / float(pairs)) * invVar0;
      }
    }
    acfBuf[0] = var0;
  }

  const int startBin = (scanPhase * kTempoBins) / 4;
  const int endBin = ((scanPhase + 1) * kTempoBins) / 4;
  if (acfBuf[0] > 1e-6f) {
    // Pre-compute windowed onset buffer and sum once for [0..1] Fourier normalization.
    float wVals[kNoveltyLen];
    float winSum = 0.f;
    const float winStep = kTwoPi / float(n > 1 ? n - 1 : 1);
    const float wCw = cosf(winStep);
    const float wSw = sinf(winStep);
    float wRe = 1.f;
    float wIm = 0.f;
    for (int k = 0; k < n; ++k) {
      const float win = 0.5f * (1.f - wRe);
      const float v = novelty[(noveltyHead - 1 - k) & kNoveltyMask] * win;
      wVals[k] = v;
      winSum += v;
      const float nwRe = wRe * wCw - wIm * wSw;
      const float nwIm = wRe * wSw + wIm * wCw;
      wRe = nwRe;
      wIm = nwIm;
    }
    const float invWinSum = winSum > 1e-5f ? (1.f / winSum) : 0.f;

    for (int idx = startBin; idx < endBin; ++idx) {
      const float bpm = float(kMinBpm + idx);
      // Fast complex-phasor recurrence evaluating fundamental (f1) and 2nd harmonic (f2) simultaneously.
      const float omega = kTwoPi * (bpm / 60.f) / scanHopRate;
      const float cw = cosf(omega);
      const float sw = sinf(omega);
      float re = 1.f;
      float im = 0.f;
      float a1Re = 0.f;
      float a1Im = 0.f;
      float a2Re = 0.f;
      float a2Im = 0.f;
      for (int k = 0; k < n; ++k) {
        const float v = wVals[k];
        a1Re += v * re;
        a1Im += v * im;
        a2Re += v * (2.f * re * re - 1.f);
        a2Im += v * (2.f * re * im);
        const float nRe = re * cw - im * sw;
        const float nIm = re * sw + im * cw;
        re = nRe;
        im = nIm;
      }
      const float f1 = fminf(1.f, sqrtf(a1Re * a1Re + a1Im * a1Im) * invWinSum);
      const float f2 = fminf(1.f, sqrtf(a2Re * a2Re + a2Im * a2Im) * invWinSum);
      scanFourier[idx] = f1;
      scanFourier2[idx] = f2;

      // Multi-harmonic autocorrelation (2x reinforces 4/4, 3x reinforces 3/4 & 6/8).
      const float lag = 60.f * scanHopRate / bpm;
      const float a1 = fmaxf(0.f, interpAcf(lag));
      const float a2 = fmaxf(0.f, interpAcf(lag * 2.f));
      const float a3 = fmaxf(0.f, interpAcf(lag * 3.f));
      float combA = a1;
      if (a1 > 0.f) {
        combA += 0.45f * fminf(a2, a1 * 1.25f) + 0.25f * fminf(a3, a1 * 1.25f);
      }

      // Gentle perceptual prior centered at 104 BPM (wide sigma = 0.72 octaves).
      const float octDiff = log2f(bpm / 104.f);
      const float prior = expf(-0.5f * (octDiff / 0.72f) * (octDiff / 0.72f));
      // Blend 2nd-harmonic coherence when fundamental periodicity is confirmed so
      // strong off-beat sidechain/hi-hats cannot cancel true tempo coherence.
      const float fEff = f1 + 0.35f * f2 * (a1 > 0.12f ? 1.f : 0.2f);
      scanHybrid[idx] = fEff * combA * prior;
    }
  } else {
    for (int idx = startBin; idx < endBin; ++idx) {
      scanFourier[idx] = 0.f;
      scanFourier2[idx] = 0.f;
      scanHybrid[idx] = 0.f;
    }
  }

  ++scanPhase;
  if (scanPhase >= 4) {
    scanPhase = 0;
    finishTempogramScan(avgHopDt * 4.f);
  }
}

void AudioFrameTracker::finishTempogramScan(float dtScan) {
  // Lobe-level octave resolver: if the strongest scan peak is >= 120 BPM while its
  // half-tempo shows a clear alternating strong-weak accent (F_half > 0.14) AND
  // stronger autocorrelation (acf(2*L) > 1.04 * acf(L)), suppress the entire double-time
  // lobe (+/-5 BPM) and credit its 2nd-harmonic Fourier energy to the true half-tempo.
  int rawPeakIdx = 0;
  for (int i = 1; i < kTempoBins; ++i) {
    if (scanHybrid[i] > scanHybrid[rawPeakIdx]) rawPeakIdx = i;
  }
  const int peakBpm = kMinBpm + rawPeakIdx;
  if (peakBpm >= kMinBpm * 2 && scanHybrid[rawPeakIdx] > 1e-5f) {
    const int centerHalf = (peakBpm / 2) - kMinBpm;
    int bestHalfIdx = centerHalf;
    for (int d = -1; d <= 1; ++d) {
      const int hi = centerHalf + d;
      if (hi >= 0 && hi < kTempoBins && scanFourier[hi] > scanFourier[bestHalfIdx]) {
        bestHalfIdx = hi;
      }
    }
    const float fHalf = scanFourier[bestHalfIdx];
    const float lagPeak = 60.f * scanHopRate / float(peakBpm);
    const float aPeak = fmaxf(0.f, interpAcf(lagPeak));
    const float aHalf = fmaxf(0.f, interpAcf(lagPeak * 2.f));
    if (fHalf > 0.14f && aHalf > aPeak * 1.04f) {
      for (int d = -2; d <= 2; ++d) {
        const int hi = bestHalfIdx + d;
        const int di = rawPeakIdx + d * 2;
        if (hi < 0 || hi >= kTempoBins) continue;
        const float f2 = (di >= 0 && di < kTempoBins) ? scanFourier[di] : scanFourier[rawPeakIdx];
        const float hb = float(kMinBpm + hi);
        const float hl = 60.f * scanHopRate / hb;
        const float ha1 = fmaxf(0.f, interpAcf(hl));
        const float ha2 = fmaxf(0.f, interpAcf(hl * 2.f));
        const float ha3 = fmaxf(0.f, interpAcf(hl * 3.f));
        const float hCombA = ha1 + (ha1 > 0.f ? (0.45f * fminf(ha2, ha1 * 1.25f) +
                                                 0.25f * fminf(ha3, ha1 * 1.25f))
                                              : 0.f);
        const float hOct = log2f(hb / 104.f);
        const float hPrior = expf(-0.5f * (hOct / 0.72f) * (hOct / 0.72f));
        const float boosted = (scanFourier[hi] + 0.65f * f2) * hCombA * hPrior;
        if (boosted > scanHybrid[hi]) scanHybrid[hi] = boosted;
      }
      for (int d = -5; d <= 5; ++d) {
        const int di = rawPeakIdx + d;
        if (di >= 0 && di < kTempoBins) scanHybrid[di] *= 0.18f;
      }
    }
  }

  // Measure peak contrast against the non-harmonic floor so rhythmic songs with strong
  // 0.5x/2x/1.5x harmonic lobes (like four-on-the-floor EDM with 2&4 claps) don't penalize
  // their own lock confidence, while unpitched noise/speech still scores low.
  auto nonHarmonicMean = [&](const float* arr, int centerIdx) -> float {
    const float pBpm = float(kMinBpm + centerIdx);
    float bgSum = 0.f;
    int bgCount = 0;
    for (int i = 0; i < kTempoBins; ++i) {
      const float b = float(kMinBpm + i);
      if (fabsf(b - pBpm) <= 6.f) continue;
      if (fabsf(b - pBpm * 0.5f) <= 4.f) continue;
      if (fabsf(b - pBpm * 2.0f) <= 6.f) continue;
      if (fabsf(b - pBpm * 1.5f) <= 5.f) continue;
      if (fabsf(b - pBpm * (2.f / 3.f)) <= 4.f) continue;
      if (fabsf(b - pBpm * (4.f / 3.f)) <= 5.f) continue;
      bgSum += arr[i];
      ++bgCount;
    }
    return bgCount > 0 ? (bgSum / float(bgCount)) : 0.f;
  };

  int peakIdx = 0;
  float peak = scanHybrid[0];
  for (int i = 1; i < kTempoBins; ++i) {
    if (scanHybrid[i] > peak) {
      peak = scanHybrid[i];
      peakIdx = i;
    }
  }
  const float scanBg = fmaxf(nonHarmonicMean(scanHybrid, peakIdx), 1e-6f);
  const float peakRatio = peak / scanBg;
  const float bestLag = 60.f * scanHopRate / float(kMinBpm + peakIdx);
  const float bestAcf = fmaxf(0.f, interpAcf(bestLag));
  const float bestAcf2 = fmaxf(0.f, interpAcf(bestLag * 2.f));
  const float periodicStrength = fmaxf(bestAcf, bestAcf2 * 0.85f);
  const float bestFourier = fmaxf(scanFourier[peakIdx], 0.72f * scanFourier2[peakIdx]);

  lastPeakRatio = peakRatio;
  lastAcf = periodicStrength;
  lastFourier = bestFourier;

  const float snrConf = Animation::clamp01((peakRatio - 4.5f) / 14.0f);
  const float acfConf = Animation::clamp01((periodicStrength - 0.16f) / 0.34f);
  const float fConf = Animation::clamp01((bestFourier - 0.11f) / 0.24f);
  const float absGate = Animation::clamp01((periodicStrength - 0.16f) / 0.12f) *
                        Animation::clamp01((bestFourier - 0.11f) / 0.08f);
  const float scanConf = Animation::clamp01(
      snrConf * absGate * (0.35f + 0.65f * (0.55f * acfConf + 0.45f * fConf)));

  // An early candidate can be a subdivision. Only give a trusted clock
  // extra inertia and hysteresis through drum fills and vocal breaks.
  const float tau = tracking ? 3.0f : 1.4f;
  const float alpha = Animation::smoothingTimeConstant(dtScan, tau);
  for (int i = 0; i < kTempoBins; ++i) {
    const float norm = (peak > 1e-6f) ? (scanHybrid[i] / peak) * scanConf : 0.f;
    tempoBelief[i] = Animation::approach(tempoBelief[i], norm, alpha);
  }

  // Find winning 1-BPM bin with gentle +/-2 BPM hysteresis around the current lock.
  int bestIdx = 0;
  float bestHyst = -1.f;
  for (int i = 0; i < kTempoBins; ++i) {
    float score = tempoBelief[i];
    if (tracking && fabsf(float(kMinBpm + i) - smoothBpm) <= 2.5f) {
      score *= 1.14f;
    }
    if (score > bestHyst) {
      bestHyst = score;
      bestIdx = i;
    }
  }
  const float beliefBg = fmaxf(nonHarmonicMean(tempoBelief, bestIdx), 1e-6f);
  const float rawBest = tempoBelief[bestIdx];
  const float beliefSnr = Animation::clamp01((rawBest / beliefBg - 2.4f) / 7.5f);
  const float beliefConf = Animation::clamp01(rawBest * (0.25f + 0.75f * beliefSnr));

  if (tempoLocked) {
    tempoConfidence = fmaxf(tempoConfidence, 0.85f);
    return;
  }

  tempoConfidence = Animation::approach(tempoConfidence, beliefConf, 0.28f);
  if (beliefConf <= 0.15f) return;

  // Equally spaced eighth notes cancel each other in a beat-phase average.
  // Keep reliable kick drums in charge. Otherwise, align to a dominant
  // subdivision without changing BPM or emitting extra ticks.
  const float second = scanFourier2[bestIdx];
  const bool eighths = bassWeight < (followEighths ? 0.8f : 0.5f) &&
                       second > (followEighths ? 0.25f : 0.40f) &&
                       second > scanFourier[bestIdx] * (followEighths ? 1.1f : 1.5f);
  if (eighths != followEighths) {
    followEighths = eighths;
    phaseCos = phaseSin = 0.f;
  }

  // Parabolic interpolation on un-hysteresed belief bins for ~0.1 BPM precision.
  float exactBpm = float(kMinBpm + bestIdx);
  if (bestIdx > 0 && bestIdx + 1 < kTempoBins) {
    const float yL = tempoBelief[bestIdx - 1];
    const float yC = tempoBelief[bestIdx];
    const float yR = tempoBelief[bestIdx + 1];
    const float denom = yL - 2.f * yC + yR;
    if (denom < -1e-6f) {
      const float delta = fmaxf(-0.5f, fminf(0.5f, 0.5f * (yL - yR) / denom));
      exactBpm += delta;
    }
  }

  if (!tracking || smoothBpm <= 0.f) {
    if (beliefConf > 0.20f) smoothBpm = exactBpm;
  } else {
    const float diff = fabsf(exactBpm - smoothBpm);
    // If a new song tempo overcame the 4s belief hysteresis, snap promptly;
    // otherwise track gradual tempo drift smoothly.
    const float slewTau = diff > 7.f ? 0.35f : (1.6f - 0.7f * tempoConfidence);
    smoothBpm = Animation::approach(
        smoothBpm, exactBpm, Animation::smoothingTimeConstant(dtScan, slewTau));
  }
}

void AudioFrameTracker::resetMeter() {
  for (float& peak : accents) peak = 0.f;
  lastSlot = candidate = -1;
  repeats = pendingOrigin = origin = 0;
  aligned = false;
}

void AudioFrameTracker::trackMeter(const float* bands, float phase) {
  // Use raw bass peaks, before EQ normalization/decay. Group early and late
  // attacks around the nearest quarter note and ignore the offbeat.
  const int slot = (clockBeat - 1 + (phase >= 0.5f ? 1 : 0)) % 4;
  if (slot == 0 && lastSlot == 3) {
    int best = 0;
    float runnerUp = 0.f;
    int populated = 0;
    for (int i = 0; i < 4; ++i) {
      if (accents[i] > accents[best]) best = i;
      if (accents[i] > 0.f) ++populated;
    }
    for (int i = 0; i < 4; ++i) {
      if (i != best) runnerUp = fmaxf(runnerUp, accents[i]);
    }
    // Flat four-on-the-floor and alternating equal kicks are ambiguous.
    if (populated == 4 && accents[best] > 1.10f * runnerUp) {
      repeats = best == candidate ? repeats + 1 : 1;
      candidate = best;
      if (repeats >= (aligned ? 4 : 2)) {
        pendingOrigin = best;
        aligned = true;
      }
    } else {
      repeats = 0;
    }
    for (float& peak : accents) peak = 0.f;
  }
  lastSlot = slot;
  if (bands && (phase < 0.20f || phase > 0.80f)) {
    const float bass = bands[0] + bands[1] + bands[2] + bands[3];
    accents[slot] = fmaxf(accents[slot], bass);
  }
}

void AudioFrameTracker::publishClock(AudioFrame& frame, TempoUpdateResult& result,
                                     bool wrapped, bool silent) {
  if (!silent) heardSignal = true;
  if (silent && frame.silenceSeconds > kBeatHoldSeconds) heardSignal = false;
  // Separate signal gating from musical time. Acquire conservatively and
  // ride through weaker passages without switching modes every few frames.
  tracking = smoothBpm > 0.f && (tempoLocked || tempoConfidence >= (tracking ? 0.35f : 0.55f));
  const bool extendedRest = silent && frame.silenceSeconds > 1.2f;
  if (!tracking || extendedRest) resetMeter();
  if (!tempoLocked && extendedRest) tapped = false;
  if (wrapped) origin = pendingOrigin;
  frame.clockActive = tracking && heardSignal;
  frame.barAligned = aligned || tapped;
  frame.beatPhase = clockPhase;
  frame.beatNumber = uint8_t((clockBeat - 1 + 4 - origin) % 4 + 1);
  frame.nextBeat = uint8_t((clockBeat + 4 - pendingOrigin) % 4 + 1);
  frame.measurePhase = (frame.beatNumber - 1 + clockPhase) * 0.25f;
  frame.tempoLocked = tempoLocked;
  if (wrapped && frame.clockActive) {
    result.beatTick = true;
    result.downbeatTick = frame.barAligned && frame.beatNumber == 1;
  }
}

TempoUpdateResult AudioFrameTracker::updateTempo(AudioFrame& frame, bool beatOrKickHit,
                                                 bool silent, float dtSeconds,
                                                 const float* rawBands,
                                                 const float* prevHalfBands) {
  static_assert((kNoveltyLen & (kNoveltyLen - 1)) == 0, "kNoveltyLen must be power of two");
  constexpr int kNoveltyMask = kNoveltyLen - 1;
  TempoUpdateResult result{};
  const float dt = fminf(0.12f, fmaxf(0.004f, dtSeconds));
  avgHopDt = Animation::approach(avgHopDt, dt, Animation::smoothingTimeConstant(dt, 1.0f));
  const float hopRate = 1.f / fmaxf(0.010f, avgHopDt);

  bool wrapped = false;
  if (tapBeatPending) {
    tapBeatPending = false;
    result.beatTick = true;
  }
  if (tapDownbeatPending) {
    tapDownbeatPending = false;
    result.downbeatTick = true;
  }

  if (silent) {
    noveltyMean *= Animation::decayFactor(dt, 4.f);
    prevNovelty = 0.f;
    if (!tempoLocked && frame.silenceSeconds >= 1.2f) {
      tempoConfidence *= Animation::decayFactor(dt, 1.5f);
    }
    phaseCos *= Animation::decayFactor(dt, 1.2f);
    phaseSin *= Animation::decayFactor(dt, 1.2f);
    if (smoothBpm > 0.f && (tempoLocked || frame.silenceSeconds < 1.2f)) {
      const float beatPeriod = 60.f / smoothBpm;
      clockPhase += dt / beatPeriod;
      if (clockPhase >= 1.f) {
        clockPhase = fmodf(clockPhase, 1.f);
        clockBeat = uint8_t((clockBeat % 4) + 1);
        wrapped = true;
      }
    }
    if (frame.silenceSeconds > 3.5f) {
      fluxReady = false;
      bassCoherence = bassWeight = 1.f;
      noveltyCount = 0;
      scanPhase = 0;
      for (float& s : bandScale) s = 0.f;
      for (float& n : novelty) n = 0.f;
      for (float& l : prevLog) l = 0.f;
      for (float& l : prevLog2) l = 0.f;
      followEighths = false;
      phaseCos = 0.f;
      phaseSin = 0.f;
      lastPeakRatio = 0.f;
      lastAcf = 0.f;
      lastFourier = 0.f;
      if (!tempoLocked) {
        clockPhase = 0.f;
        clockBeat = 1;
        smoothBpm = 0.f;
        tempoConfidence = 0.f;
        for (float& b : tempoBelief) b = 0.f;
      }
    } else if (noveltyCount > 0) {
      // Keep the 8.2s novelty time axis uniformly spaced during brief musical rests.
      novelty[noveltyHead] = 0.f;
      noveltyHead = (noveltyHead + 1) & kNoveltyMask;
      if (noveltyCount < kNoveltyLen) ++noveltyCount;
      if (noveltyCount >= 96 && !tempoLocked && frame.silenceSeconds < 1.2f) {
        runTempogramStep(hopRate, dt);
      }
    }
    frame.bpm = (tempoLocked || frame.silenceSeconds < 1.2f || tempoConfidence > 0.05f)
                    ? smoothBpm
                    : 0.f;
    frame.beatConfidence = tempoConfidence;
    frame.tempoPeakRatio = tempoLocked ? 0.f : lastPeakRatio;
    frame.tempoAcf = tempoLocked ? 0.f : lastAcf;
    frame.tempoFourier = tempoLocked ? 0.f : lastFourier;
    if (tracking && !tapped) trackMeter(nullptr, clockPhase);
    publishClock(frame, result, wrapped, true);
    return result;
  }

  // 1. Genre-agnostic Raw-FFT Per-Band Whitened SuperFlux (50% overlap when prevHalfBands supplied).
  const float* src = rawBands ? rawBands : frame.bands;
  float flux = 0.f;
  float bassFlux = 0.f;
  if (prevHalfBands && rawBands) {
    float sf1 = 0.f;
    float bf1 = 0.f;
    float sf2 = 0.f;
    float bf2 = 0.f;
    stepSpectralFlux(prevHalfBands, dt * 0.5f, sf1, bf1);
    stepSpectralFlux(rawBands, dt * 0.5f, sf2, bf2);
    flux = (sf1 + sf2) * 0.65f;
    bassFlux = (bf1 + bf2) * 0.65f;
  } else {
    stepSpectralFlux(src, dt, flux, bassFlux);
  }

  noveltyMean = Animation::approach(noveltyMean, flux, Animation::smoothingTimeConstant(dt, 0.70f));
  const float rawNov = fmaxf(0.f, flux - 0.85f * noveltyMean);
  // Soft compression prevents a single clap or mic knock from swamping 8s of rhythm.
  const float nov = rawNov / (1.f + 0.15f * rawNov);

  novelty[noveltyHead] = nov;
  noveltyHead = (noveltyHead + 1) & kNoveltyMask;
  if (noveltyCount < kNoveltyLen) ++noveltyCount;

  // 2. Hybrid Fourier Tempogram x Zero-Mean Multi-Harmonic Autocorrelation (spread over 4 hops).
  if (noveltyCount >= 96 && !tempoLocked) {
    runTempogramStep(hopRate, dt);
  }

  // 3. Keep the internal PLL moving while acquiring tempo. publishClock gates its output.
  constexpr float kTwoPi = 6.283185307f;
  const float activeBpm = smoothBpm > 0.f ? smoothBpm : 104.f;
  const float beatPeriod = 60.f / activeBpm;
  const float nominalStep = dt / beatPeriod;

  const float vecDecay = Animation::decayFactor(dt, 0.75f);
  phaseCos *= vecDecay;
  phaseSin *= vecDecay;
  const float onsetPeak = nov > prevNovelty ? (nov - prevNovelty * 0.45f) : 0.f;
  prevNovelty = nov;

  float phaseCorr = 0.f;
  if (!tempoLocked) {
    // For strong subdivisions follow the same onsets that established the
    // tempo. Otherwise let detector kicks and bass help anchor beat one.
    const float phaseScale = followEighths ? 2.f * kTwoPi : kTwoPi;
    const float weight = followEighths ? onsetPeak :
                         onsetPeak * (0.45f + 1.25f * frame.bass) +
                         bassFlux * 0.35f +
                         (beatOrKickHit ? (0.35f + 1.1f * frame.bass) : 0.f);
    if (weight > 0.06f) {
      const float theta = clockPhase * phaseScale;
      phaseCos += weight * cosf(theta);
      phaseSin += weight * sinf(theta);
    }

    const float vecMag = sqrtf(phaseCos * phaseCos + phaseSin * phaseSin);
    if (vecMag > 0.30f) {
      const float err = atan2f(phaseSin, phaseCos) / phaseScale;
      const float maxCorr = nominalStep * 0.30f;
      phaseCorr = fmaxf(-maxCorr, fminf(maxCorr, -err * dt * 1.15f));
      const float rot = phaseCorr * phaseScale;
      const float c = cosf(rot);
      const float s = sinf(rot);
      const float nextCos = phaseCos * c - phaseSin * s;
      const float nextSin = phaseCos * s + phaseSin * c;
      phaseCos = nextCos;
      phaseSin = nextSin;
    }
  } else {
    // Lock BPM holds the rate but can trim slow drift from close drum hits.
    // Explicit taps own phase absolutely. Ignore syncopation on either side.
    const float error = clockPhase > 0.5f ? clockPhase - 1.f : clockPhase;
    if (!tapped && beatOrKickHit && fabsf(error) < 0.14f) {
      phaseCorr = -error * 0.12f;
    }
    phaseCos = 0.f;
    phaseSin = 0.f;
  }

  clockPhase += nominalStep + phaseCorr;
  if (clockPhase >= 1.f) {
    clockPhase -= 1.f;
    if (clockPhase >= 1.f) clockPhase = fmodf(clockPhase, 1.f);
    clockBeat = uint8_t((clockBeat % 4) + 1);
    wrapped = true;
  } else if (clockPhase < 0.f) {
    clockPhase = 0.f;
  }

  frame.bpm = smoothBpm;
  frame.beatConfidence = tempoConfidence;
  frame.tempoPeakRatio = lastPeakRatio;
  frame.tempoAcf = lastAcf;
  frame.tempoFourier = lastFourier;
  if (tracking && !tapped) {
    if (prevHalfBands) trackMeter(prevHalfBands, clockPhase);
    trackMeter(src, clockPhase);
  }
  publishClock(frame, result, wrapped, false);
  return result;
}

void AudioFrameTracker::update(AudioFrame& frame, float rawRms, float eqVolume,
                               bool silent, float smoothing, float dtSeconds) {
  const float dt = fminf(0.2f, fmaxf(0.001f, dtSeconds));
  const float smooth = Animation::clamp01(smoothing);
  const float releaseTau = 0.04f + 0.48f * smooth;
  const float rmsTau = rawRms > frame.smoothRms ? 0.03f : releaseTau;
  frame.rms = rawRms;
  frame.smoothRms = Animation::approach(
      frame.smoothRms, rawRms, Animation::smoothingTimeConstant(dt, rmsTau));

  const float targetLevel = silent ? 0.f : Animation::clamp01(eqVolume);
  const float levelTau = targetLevel > frame.level ? 0.02f : releaseTau;
  frame.level = Animation::approach(
      frame.level, targetLevel, Animation::smoothingTimeConstant(dt, levelTau));
  if (frame.level < 0.001f && silent) frame.level = 0.f;

  const float fallRate = 0.45f + (1.f - smooth) * 0.70f;
  if (frame.level >= frame.peakLevel) {
    frame.peakLevel = frame.level;
    levelHold = 0.22f;
  } else if (levelHold > 0.f) {
    levelHold = fmaxf(0.f, levelHold - dt);
  } else {
    frame.peakLevel = fmaxf(frame.level, frame.peakLevel - dt * fallRate);
  }

  if (silent) {
    frame.silenceSeconds = fminf(3600.f, frame.silenceSeconds + dt);
  } else {
    frame.silenceSeconds = 0.f;
  }

  for (int b = 0; b < FFT_BANDS; ++b) {
    const float v = Animation::clamp01(frame.bands[b]);
    frame.bands[b] = v;
    if (v >= frame.bandPeaks[b]) {
      frame.bandPeaks[b] = v;
      bandHold[b] = 0.20f;
    } else if (bandHold[b] > 0.f) {
      bandHold[b] = fmaxf(0.f, bandHold[b] - dt);
    } else {
      frame.bandPeaks[b] = fmaxf(v, frame.bandPeaks[b] - dt * fallRate);
    }
  }
}

void AudioFrameTracker::decayIdle(AudioFrame& frame, float rawRms, float dtSeconds) {
  const float dt = fminf(0.2f, fmaxf(0.001f, dtSeconds));
  const float decay = Animation::decayFactor(dt, 6.f);
  frame.rms = rawRms;
  frame.smoothRms = Animation::approach(
      frame.smoothRms, rawRms, Animation::smoothingTimeConstant(dt, 0.08f));
  frame.level *= decay;
  frame.peakLevel *= decay;
  frame.bass *= decay;
  frame.mid *= decay;
  frame.treble *= decay;
  frame.vibeBass *= decay;
  frame.vibeMid *= decay;
  frame.vibeTreble *= decay;
  frame.buildupProgress *= decay;
  frame.dropImpact *= decay;
  frame.beatConfidence *= decay;
  frame.clockActive = frame.barAligned = false;
  tracking = heardSignal = false;
  resetMeter();
  frame.tempoPeakRatio = 0.f;
  frame.tempoAcf = 0.f;
  frame.tempoFourier = 0.f;
  frame.vocalConfidence *= decay;
  frame.vocalActive = false;
  frame.dynamicTrend *= decay;
  frame.transientStrength *= decay;
  frame.moodArousal *= decay;
  frame.moodValence *= decay;
  frame.bpm = tempoLocked ? smoothBpm : 0.f;
  frame.tempoLocked = tempoLocked;
  if (!tempoLocked) {
    smoothBpm = 0.f;
    tempoConfidence = 0.f;
    for (float& b : tempoBelief) b = 0.f;
  }
  fluxReady = false;
  bassCoherence = bassWeight = 1.f;
  lastPeakRatio = 0.f;
  lastAcf = 0.f;
  lastFourier = 0.f;
  noveltyCount = 0;
  scanPhase = 0;
  for (float& s : bandScale) s = 0.f;
  for (float& l : prevLog) l = 0.f;
  for (float& l : prevLog2) l = 0.f;
  clockPhase = 0.f;
  followEighths = false;
  phaseCos = 0.f;
  phaseSin = 0.f;
  clockBeat = 1;
  frame.silenceSeconds = fminf(3600.f, frame.silenceSeconds + dt);
  for (int b = 0; b < FFT_BANDS; ++b) {
    frame.bands[b] *= decay;
    frame.bandPeaks[b] *= decay;
  }
  frame.silent = true;
}
