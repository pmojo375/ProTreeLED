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

float normalizeTempoBpm(float bpm) {
  if (!(bpm > 20.f) || bpm > 600.f) return 0.f;
  while (bpm > 156.f) bpm *= 0.5f;
  while (bpm < 65.f) bpm *= 2.f;
  return bpm;
}

void AudioFrameTracker::reset() {
  levelHold = 0;
  for (float& h : bandHold) h = 0;
  for (float& b : prevBands) b = 0;
  for (float& n : novelty) n = 0;
  noveltyHead = 0;
  noveltyCount = 0;
  acfCountdown = 0;
  noveltyMean = 0;
  prevNovelty = 0;
  for (float& b : rawBpmHistory) b = 0;
  rawBpmHead = 0;
  rawBpmCount = 0;
  smoothBpm = 0;
  tempoConfidence = 0;
  clockPhase = 0;
  phaseCos = 0;
  phaseSin = 0;
  clockBeat = 1;
}

TempoUpdateResult AudioFrameTracker::updateTempo(AudioFrame& frame, bool beatOrKickHit,
                                                 bool silent, float dtSeconds) {
  TempoUpdateResult result{};
  const float dt = fminf(0.1f, fmaxf(0.004f, dtSeconds));
  const float hopRate = 1.f / dt;

  if (silent) {
    noveltyMean *= Animation::decayFactor(dt, 4.f);
    prevNovelty = 0.f;
    tempoConfidence *= Animation::decayFactor(dt, 1.2f);
    phaseCos *= Animation::decayFactor(dt, 1.2f);
    phaseSin *= Animation::decayFactor(dt, 1.2f);
    if (frame.silenceSeconds > 4.f) {
      smoothBpm = 0.f;
      noveltyCount = 0;
      rawBpmCount = 0;
      clockPhase = 0.f;
      phaseCos = 0.f;
      phaseSin = 0.f;
      clockBeat = 1;
      for (float& n : novelty) n = 0.f;
    }
    frame.bpm = 0.f;
    frame.beatConfidence = 0.f;
    return result;
  }

  // 1. Positive weighted low/mid spectral-flux novelty curve (emphasizes kick/bass/snare).
  float flux = 0.f;
  for (int b = 0; b < 12; ++b) {
    const float v = Animation::clamp01(frame.bands[b]);
    const float diff = v - prevBands[b];
    prevBands[b] = v;
    if (diff > 0.f) {
      const float weight = b < 5 ? 1.8f : (b < 9 ? 1.0f : 0.4f);
      flux += diff * weight;
    }
  }
  noveltyMean = Animation::approach(noveltyMean, flux, Animation::smoothingTimeConstant(dt, 0.85f));
  const float nov = fmaxf(0.f, flux - 0.55f * noveltyMean);

  novelty[noveltyHead] = nov;
  noveltyHead = (noveltyHead + 1) % kNoveltyLen;
  if (noveltyCount < kNoveltyLen) ++noveltyCount;

  // 2. Every 4 hops (~8 Hz), run harmonic-reinforced autocorrelation across 4.1 seconds.
  if (noveltyCount >= 88 && acfCountdown <= 0) {
    acfCountdown = 4;
    float acf[kMaxAcfLag + 1] = {};
    const int n = noveltyCount;
    static_assert((kNoveltyLen & (kNoveltyLen - 1)) == 0, "kNoveltyLen must be power of two");
    constexpr int kNoveltyMask = kNoveltyLen - 1;
    for (int lag = kMinLag; lag <= kMaxAcfLag; ++lag) {
      if (lag >= n - 8) break;
      float sum = 0.f;
      const int pairs = n - lag;
      for (int k = 0; k < pairs; ++k) {
        const int i0 = (noveltyHead - 1 - k) & kNoveltyMask;
        const int i1 = (noveltyHead - 1 - k - lag) & kNoveltyMask;
        sum += novelty[i0] * novelty[i1];
      }
      acf[lag] = sum / float(pairs);
    }

    // Score each candidate beat lag with 2x harmonic reinforcement + Ellis perceptual prior (~108 BPM).
    float combs[kMaxLag + 1] = {};
    float bestScore = 0.f;
    float scoreSum = 0.f;
    int bestLag = 0;
    int scoreCount = 0;
    for (int lag = kMinLag; lag <= kMaxLag; ++lag) {
      float comb = acf[lag];
      if (lag * 2 <= kMaxAcfLag && acf[lag] > 0.f) {
        comb += 0.58f * fminf(acf[lag * 2], acf[lag] * 1.5f);
      }
      combs[lag] = comb;
      const float candBpm = 60.f * hopRate / float(lag);
      const float octDiff = log2f(fmaxf(20.f, candBpm) / 108.f);
      const float prior = expf(-0.5f * (octDiff / 0.58f) * (octDiff / 0.58f));
      const float s = comb * prior;
      scoreSum += s;
      ++scoreCount;
      if (s > bestScore) {
        bestScore = s;
        bestLag = lag;
      }
    }

    const float meanScore = scoreCount > 0 ? (scoreSum / float(scoreCount)) : 0.f;
    if (bestLag > 0 && bestScore > 1e-5f && meanScore > 1e-6f) {
      // Parabolic interpolation on raw comb peak (without prior slope bias) for sub-BPM precision.
      float exactLag = float(bestLag);
      if (bestLag > kMinLag && bestLag < kMaxLag) {
        const float yL = combs[bestLag - 1];
        const float yC = combs[bestLag];
        const float yR = combs[bestLag + 1];
        const float denom = yL - 2.f * yC + yR;
        if (denom < -1e-7f) {
          const float delta = fmaxf(-0.5f, fminf(0.5f, 0.5f * (yL - yR) / denom));
          exactLag += delta;
        }
      }
      const float estBpm = normalizeTempoBpm(60.f * hopRate / exactLag);
      const float ratio = bestScore / meanScore;
      const float conf = Animation::clamp01((ratio - 1.12f) / 1.45f);
      tempoConfidence = Animation::approach(tempoConfidence, conf, 0.30f);

      if (estBpm > 0.f && conf > 0.14f) {
        rawBpmHistory[rawBpmHead] = estBpm;
        rawBpmHead = (rawBpmHead + 1) % 5;
        if (rawBpmCount < 5) ++rawBpmCount;

        // 5-sample median rejects single-frame tempo glitches.
        float sorted[5];
        for (int i = 0; i < rawBpmCount; ++i) sorted[i] = rawBpmHistory[i];
        for (int i = 0; i < rawBpmCount; ++i) {
          for (int j = i + 1; j < rawBpmCount; ++j) {
            if (sorted[j] < sorted[i]) {
              const float tmp = sorted[i]; sorted[i] = sorted[j]; sorted[j] = tmp;
            }
          }
        }
        const float medBpm = sorted[rawBpmCount / 2];
        const float spread = sorted[rawBpmCount - 1] - sorted[0];
        if (smoothBpm <= 0.f) {
          if (rawBpmCount >= 3) smoothBpm = medBpm;
        } else {
          // Track gentle drift smoothly, but adapt promptly when all 5 readings agree on a new song tempo.
          const float diff = fabsf(medBpm - smoothBpm);
          const bool strongConsensus = rawBpmCount == 5 && spread < 6.f;
          const float tau = (strongConsensus && diff > 8.f)
                                ? 0.25f
                                : (diff > 10.f ? 2.2f : (1.7f - 0.8f * tempoConfidence));
          smoothBpm = Animation::approach(smoothBpm, medBpm, Animation::smoothingTimeConstant(dt * 4.f, tau));
        }
      }
    }
  } else {
    --acfCountdown;
  }

  // 3. Strictly monotonic 1 -> 2 -> 3 -> 4 circular-vector PLL beat clock.
  // Accumulating bass-weighted onset peaks on the unit circle ensures strong kicks
  // outweigh weaker offbeat eighth notes and smoothly guide phase without stuttering.
  constexpr float kTwoPi = 6.283185307f;
  const float activeBpm = smoothBpm > 0.f ? smoothBpm : 104.f;
  const float beatPeriod = 60.f / activeBpm;
  const float nominalStep = dt / beatPeriod;

  const float vecDecay = Animation::decayFactor(dt, 0.8f);
  phaseCos *= vecDecay;
  phaseSin *= vecDecay;
  const float onsetPeak = nov > prevNovelty ? (nov - prevNovelty * 0.5f) : 0.f;
  prevNovelty = nov;
  const float weight = onsetPeak * (0.25f + 1.5f * frame.bass) +
                       (beatOrKickHit ? (0.4f + 1.2f * frame.bass) : 0.f);
  if (weight > 0.05f) {
    const float theta = clockPhase * kTwoPi;
    phaseCos += weight * cosf(theta);
    phaseSin += weight * sinf(theta);
  }

  float phaseCorr = 0.f;
  const float vecMag = sqrtf(phaseCos * phaseCos + phaseSin * phaseSin);
  if (vecMag > 0.25f) {
    const float err = atan2f(phaseSin, phaseCos) / kTwoPi;  // -0.5 .. +0.5 beats
    // Proportional rate pull bounded to +/-30% of nominal tempo so beat never stalls/races.
    const float maxCorr = nominalStep * 0.30f;
    phaseCorr = fmaxf(-maxCorr, fminf(maxCorr, -err * dt * 1.15f));
    const float rot = phaseCorr * kTwoPi;
    const float c = cosf(rot);
    const float s = sinf(rot);
    const float nextCos = phaseCos * c - phaseSin * s;
    const float nextSin = phaseCos * s + phaseSin * c;
    phaseCos = nextCos;
    phaseSin = nextSin;
  }

  clockPhase += nominalStep + phaseCorr;
  if (clockPhase >= 1.f) {
    clockPhase -= 1.f;
    if (clockPhase >= 1.f) clockPhase = fmodf(clockPhase, 1.f);
    clockBeat = uint8_t((clockBeat % 4) + 1);
    result.beatTick = true;
    if (clockBeat == 1) result.downbeatTick = true;
  } else if (clockPhase < 0.f) {
    clockPhase = 0.f;
  }

  frame.bpm = smoothBpm;
  frame.beatConfidence = tempoConfidence;
  frame.beatPhase = clockPhase;
  frame.beatNumber = clockBeat;
  frame.measurePhase = ((clockBeat - 1) + clockPhase) * 0.25f;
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
  frame.vocalConfidence *= decay;
  frame.vocalActive = false;
  frame.dynamicTrend *= decay;
  frame.transientStrength *= decay;
  frame.moodArousal *= decay;
  frame.moodValence *= decay;
  frame.bpm = 0.f;
  smoothBpm = 0.f;
  tempoConfidence = 0.f;
  noveltyCount = 0;
  rawBpmCount = 0;
  clockPhase = 0.f;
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
