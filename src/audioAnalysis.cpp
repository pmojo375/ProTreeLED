#include "audioAnalysis.h"
#include "animationPrimitives.h"
#include <math.h>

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

void AudioFrameTracker::reset() {
  levelHold = 0;
  for (float& h : bandHold) h = 0;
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
  for (int b = 0; b < FFT_BANDS; ++b) {
    frame.bands[b] *= decay;
    frame.bandPeaks[b] *= decay;
  }
  frame.silent = true;
}
