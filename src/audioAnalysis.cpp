#include "audioAnalysis.h"
#include "animationPrimitives.h"
#include <math.h>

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

void AudioAutoGain::reset() {
  initialized = false;
  gateOpen = false;
  warmupSec = 0.f;
  floorEst = 50.f;
  refEst = 1500.f;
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
                                     bool enabled, float manualFloor, float manualRef) {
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
    // Seed floor conservatively so booting while loud music is already playing doesn't
    // mistake the music for room noise, while quiet rooms lock immediately.
    floorEst = fmaxf(5.f, fminf(safeRms, 120.f));
    refEst = fmaxf(fmaxf(floorEst * 5.f, 250.f), safeRms * 1.15f);
    for (int i = 0; i < kSubWindows; ++i) {
      subMin[i] = floorEst;
      subMax[i] = floorEst;
    }
    subFilled = 0;
    subIdx = 0;
    curSubMin = safeRms;
    curSubMax = safeRms;
    subElapsed = 0.f;
    warmupSec = 0.f;
    gateOpen = false;
    initialized = true;
  }

  warmupSec = fminf(10.f, warmupSec + dt);

  // Sliding 6.0s minimum-statistics window (4 x 1.5s sub-windows) to distinguish
  // steady background noise (AC/fan) from dynamically modulated music.
  if (safeRms < curSubMin) curSubMin = safeRms;
  if (safeRms > curSubMax) curSubMax = safeRms;
  subElapsed += dt;
  if (subElapsed >= 1.5f) {
    subMin[subIdx] = curSubMin;
    subMax[subIdx] = curSubMax;
    subIdx = (subIdx + 1) % kSubWindows;
    if (subFilled < kSubWindows) ++subFilled;
    curSubMin = safeRms;
    curSubMax = safeRms;
    subElapsed = 0.f;
  }

  float winMin = curSubMin;
  for (int i = 0; i < subFilled; ++i) {
    if (subMin[i] < winMin) winMin = subMin[i];
  }
  const int prevIdx = (subIdx + kSubWindows - 1) % kSubWindows;
  const float recentMax = subFilled > 0 ? fmaxf(curSubMax, subMax[prevIdx]) : curSubMax;
  const float recentMin = subFilled > 0 ? fminf(curSubMin, subMin[prevIdx]) : curSubMin;
  const float modRatio = recentMax / fmaxf(1.f, recentMin);

  // Asymmetric floor tracking:
  // - Fast drop whenever room gets quieter (locks onto quiet room in ~1s).
  // - Slow, modulation-gated rise ONLY when audio is steady/flat (fan/AC), never during music.
  if (safeRms < floorEst) {
    const float downTau = warmupSec < 2.f ? 0.15f : 0.45f;
    floorEst = Animation::approach(floorEst, safeRms, Animation::smoothingTimeConstant(dt, downTau));
  } else if (warmupSec >= 2.f && subFilled >= 2 && modRatio < 1.85f && winMin > floorEst) {
    floorEst = Animation::approach(floorEst, winMin, Animation::smoothingTimeConstant(dt, 9.0f));
  }
  floorEst = fmaxf(5.f, fminf(200000.f, floorEst));

  // Margin (~+3.2 dB + small INMP441 thermal offset) keeps silence clean while opening on quiet songs.
  const float effectiveFloor = fmaxf(12.f, floorEst * 1.45f + 15.f);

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
  for (float& h : scanHybrid) h = 0;
  for (float& b : tempoBelief) b = 0;
  scanPhase = 0;
  avgHopDt = 0.032f;
  scanHopRate = 31.25f;
  smoothBpm = 0;
  tempoConfidence = 0;
  tempoLocked = false;
  tapCount = 0;
  tapBeat = 1;
  tapBeatPending = false;
  tapDownbeatPending = false;
  clockPhase = 0;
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
  // Align beat phase immediately onto the tap & queue an instant beat pulse on the tree.
  clockPhase = 0.f;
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
  if (!(factor > 0.f)) return;
  const float base = smoothBpm > 0.f ? smoothBpm : 104.f;
  const float scaled = fmaxf(50.f, fminf(200.f, base * factor));
  smoothBpm = scaled;
  tempoLocked = true;
  if (tempoConfidence < 0.75f) tempoConfidence = 0.75f;
  // Seed belief histogram around the scaled tempo so unlocking later stays smooth.
  for (int i = 0; i < kTempoBins; ++i) {
    const float dist = fabsf(float(kMinBpm + i) - scaled);
    tempoBelief[i] = expf(-0.5f * (dist / 2.5f) * (dist / 2.5f)) * 0.6f;
  }
}

void AudioFrameTracker::setTempoLocked(bool locked) {
  tempoLocked = locked;
  if (locked && smoothBpm <= 0.f) {
    smoothBpm = 104.f;
  }
  if (!locked) {
    tapCount = 0;
    tapBeat = 1;
  }
}

void AudioFrameTracker::finishTempogramScan(float dtScan) {
  auto interpAcf = [&](float lag) -> float {
    if (lag < 10.f || lag >= float(kMaxAcfLag)) return 0.f;
    const int lo = int(lag);
    const float frac = lag - float(lo);
    return acfBuf[lo] + (acfBuf[lo + 1] - acfBuf[lo]) * frac;
  };

  // Lobe-level octave resolver: if the strongest scan peak is >= 120 BPM while its
  // half-tempo shows a clear alternating strong-weak accent (F_half > 0.18) AND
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
  const float bestFourier = scanFourier[peakIdx];

  const float snrConf = Animation::clamp01((peakRatio - 3.5f) / 14.0f);
  const float acfConf = Animation::clamp01((periodicStrength - 0.12f) / 0.32f);
  const float fConf = Animation::clamp01((bestFourier - 0.09f) / 0.22f);
  const float absGate = Animation::clamp01((periodicStrength - 0.11f) / 0.09f) *
                        Animation::clamp01((bestFourier - 0.085f) / 0.065f);
  const float scanConf = Animation::clamp01(
      snrConf * absGate * (0.35f + 0.65f * (0.55f * acfConf + 0.45f * fConf)));

  // Leaky belief integration (~3.0s memory) rides smoothly through drum fills & vocal breaks.
  const float tau = smoothBpm <= 0.f ? 1.4f : 3.0f;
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
    if (smoothBpm > 0.f && fabsf(float(kMinBpm + i) - smoothBpm) <= 2.5f) {
      score *= 1.14f;
    }
    if (score > bestHyst) {
      bestHyst = score;
      bestIdx = i;
    }
  }
  const float beliefBg = fmaxf(nonHarmonicMean(tempoBelief, bestIdx), 1e-6f);
  const float rawBest = tempoBelief[bestIdx];
  const float beliefSnr = Animation::clamp01((rawBest / beliefBg - 2.2f) / 7.5f);
  const float beliefConf = Animation::clamp01(rawBest * (0.25f + 0.75f * beliefSnr));

  if (tempoLocked) {
    tempoConfidence = fmaxf(tempoConfidence, 0.85f);
    return;
  }

  tempoConfidence = Animation::approach(tempoConfidence, beliefConf, 0.28f);
  if (beliefConf <= 0.15f) return;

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

  if (smoothBpm <= 0.f) {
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

TempoUpdateResult AudioFrameTracker::updateTempo(AudioFrame& frame, bool beatOrKickHit,
                                                 bool silent, float dtSeconds,
                                                 const float* rawBands) {
  TempoUpdateResult result{};
  const float dt = fminf(0.12f, fmaxf(0.004f, dtSeconds));
  avgHopDt = Animation::approach(avgHopDt, dt, Animation::smoothingTimeConstant(dt, 1.0f));
  const float hopRate = 1.f / fmaxf(0.010f, avgHopDt);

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
    if (!tempoLocked) tempoConfidence *= Animation::decayFactor(dt, 1.2f);
    phaseCos *= Animation::decayFactor(dt, 1.2f);
    phaseSin *= Animation::decayFactor(dt, 1.2f);
    if (tempoLocked && smoothBpm > 0.f) {
      const float beatPeriod = 60.f / smoothBpm;
      clockPhase += dt / beatPeriod;
      if (clockPhase >= 1.f) {
        clockPhase = fmodf(clockPhase, 1.f);
        clockBeat = uint8_t((clockBeat % 4) + 1);
      }
    }
    if (frame.silenceSeconds > 3.5f) {
      noveltyCount = 0;
      scanPhase = 0;
      for (float& s : bandScale) s = 0.f;
      for (float& n : novelty) n = 0.f;
      for (float& l : prevLog) l = 0.f;
      for (float& l : prevLog2) l = 0.f;
      phaseCos = 0.f;
      phaseSin = 0.f;
      if (!tempoLocked) {
        clockPhase = 0.f;
        clockBeat = 1;
        smoothBpm = 0.f;
        for (float& b : tempoBelief) b = 0.f;
      }
    }
    frame.bpm = tempoLocked ? smoothBpm : 0.f;
    frame.beatConfidence = tempoLocked ? tempoConfidence : 0.f;
    frame.beatPhase = clockPhase;
    frame.beatNumber = clockBeat;
    frame.measurePhase = ((clockBeat - 1) + clockPhase) * 0.25f;
    frame.tempoLocked = tempoLocked;
    return result;
  }

  // 1. Genre-agnostic Raw-FFT Per-Band Whitened Spectral Flux (immune to 1/f tilt & cross-band muting).
  const float* src = rawBands ? rawBands : frame.bands;
  float frameMean = 0.f;
  int activeBins = 0;
  for (int b = 0; b < FFT_BANDS; ++b) {
    if (src[b] > 0.f) {
      frameMean += src[b];
      ++activeBins;
    }
  }
  frameMean = activeBins > 0 ? (frameMean / float(activeBins)) : 0.f;
  if (noveltyCount == 0 && frameMean > 1e-4f) {
    rawScale = frameMean;
    for (int b = 0; b < FFT_BANDS; ++b) {
      bandScale[b] = fmaxf(src[b], frameMean * 0.22f);
    }
  } else {
    const float scaleTau = frameMean > rawScale ? 2.5f : 4.5f;
    rawScale = fmaxf(1e-4f, Animation::approach(
        rawScale, fmaxf(1e-4f, frameMean), Animation::smoothingTimeConstant(dt, scaleTau)));
    const float bAlphaUp = Animation::smoothingTimeConstant(dt, 2.2f);
    const float bAlphaDn = Animation::smoothingTimeConstant(dt, 4.0f);
    for (int b = 0; b < FFT_BANDS; ++b) {
      const float v = fmaxf(0.f, src[b]);
      bandScale[b] = Animation::approach(bandScale[b], v, v > bandScale[b] ? bAlphaUp : bAlphaDn);
    }
  }

  float curLog[FFT_BANDS];
  const float minRef = fmaxf(1e-4f, rawScale * 0.22f);
  for (int b = 0; b < FFT_BANDS; ++b) {
    const float refScale = fmaxf(bandScale[b], minRef);
    curLog[b] = logf(1.f + 3.0f * fmaxf(0.f, src[b]) / refScale);
  }

  float flux = 0.f;
  float bassFlux = 0.f;
  if (noveltyCount > 0) {
    for (int b = 0; b < FFT_BANDS; ++b) {
      // Same-band reverb-tail comparison avoids louder low bands muting mid/treble onsets.
      const float ref = fmaxf(prevLog[b], prevLog2[b] * 0.88f);
      const float diff = curLog[b] - ref;
      if (diff > 0.f) {
        const float weight = b < 4 ? 1.75f : (b < 10 ? 1.10f : (b < 14 ? 0.45f : 0.15f));
        flux += diff * weight;
        if (b < 5) bassFlux += diff;
      }
    }
  }
  for (int b = 0; b < FFT_BANDS; ++b) {
    prevLog2[b] = prevLog[b];
    prevLog[b] = curLog[b];
  }

  noveltyMean = Animation::approach(noveltyMean, flux, Animation::smoothingTimeConstant(dt, 0.70f));
  const float rawNov = fmaxf(0.f, flux - 0.85f * noveltyMean);
  // Soft compression prevents a single clap or mic knock from swamping 8s of rhythm.
  const float nov = rawNov / (1.f + 0.15f * rawNov);

  static_assert((kNoveltyLen & (kNoveltyLen - 1)) == 0, "kNoveltyLen must be power of two");
  constexpr int kNoveltyMask = kNoveltyLen - 1;
  novelty[noveltyHead] = nov;
  noveltyHead = (noveltyHead + 1) & kNoveltyMask;
  if (noveltyCount < kNoveltyLen) ++noveltyCount;

  // 2. Hybrid Fourier Tempogram x Zero-Mean Multi-Harmonic Autocorrelation (spread over 4 hops).
  if (noveltyCount >= 96 && !tempoLocked) {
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

    auto interpAcf = [&](float lag) -> float {
      if (lag < 10.f || lag >= float(kMaxAcfLag)) return 0.f;
      const int lo = int(lag);
      const float frac = lag - float(lo);
      return acfBuf[lo] + (acfBuf[lo + 1] - acfBuf[lo]) * frac;
    };

    const int startBin = (scanPhase * kTempoBins) / 4;
    const int endBin = ((scanPhase + 1) * kTempoBins) / 4;
    if (acfBuf[0] > 1e-6f) {
      // Pre-compute windowed onset sum once for [0..1] Fourier normalization.
      float winSum = 0.f;
      const float winStep = kTwoPi / float(n > 1 ? n - 1 : 1);
      for (int k = 0; k < n; ++k) {
        const float w = 0.5f * (1.f - cosf(winStep * float(k)));
        winSum += novelty[(noveltyHead - 1 - k) & kNoveltyMask] * w;
      }
      const float invWinSum = winSum > 1e-5f ? (1.f / winSum) : 0.f;

      for (int idx = startBin; idx < endBin; ++idx) {
        const float bpm = float(kMinBpm + idx);
        // Fast complex-phasor recurrence (zero trig inside the inner sample loop).
        const float omega = kTwoPi * (bpm / 60.f) / scanHopRate;
        const float cw = cosf(omega);
        const float sw = sinf(omega);
        float re = 1.f;
        float im = 0.f;
        float accRe = 0.f;
        float accIm = 0.f;
        // Raised-cosine window via recurrence as well (keeps inner loop pure multiply-adds).
        const float wCw = cosf(winStep);
        const float wSw = sinf(winStep);
        float wRe = 1.f;
        float wIm = 0.f;
        for (int k = 0; k < n; ++k) {
          const float win = 0.5f * (1.f - wRe);
          const float v = novelty[(noveltyHead - 1 - k) & kNoveltyMask] * win;
          accRe += v * re;
          accIm += v * im;
          const float nRe = re * cw - im * sw;
          const float nIm = re * sw + im * cw;
          re = nRe;
          im = nIm;
          const float nwRe = wRe * wCw - wIm * wSw;
          const float nwIm = wRe * wSw + wIm * wCw;
          wRe = nwRe;
          wIm = nwIm;
        }
        const float fourier = fminf(1.f, sqrtf(accRe * accRe + accIm * accIm) * invWinSum);
        scanFourier[idx] = fourier;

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
        // Linear product preserves crisp peak-to-floor SNR without sqrt compression.
        scanHybrid[idx] = fourier * combA * prior;
      }
    } else {
      for (int idx = startBin; idx < endBin; ++idx) {
        scanFourier[idx] = 0.f;
        scanHybrid[idx] = 0.f;
      }
    }

    ++scanPhase;
    if (scanPhase >= 4) {
      scanPhase = 0;
      finishTempogramScan(avgHopDt * 4.f);
    }
  }

  // 3. Strictly monotonic 1 -> 2 -> 3 -> 4 circular-vector PLL beat clock.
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
    // Combine genre-agnostic SuperFlux peak + bass onset so both kick-driven and acoustic songs lock phase.
    const float weight = onsetPeak * (0.45f + 1.25f * frame.bass) +
                         bassFlux * 0.35f +
                         (beatOrKickHit ? (0.35f + 1.1f * frame.bass) : 0.f);
    if (weight > 0.06f) {
      const float theta = clockPhase * kTwoPi;
      phaseCos += weight * cosf(theta);
      phaseSin += weight * sinf(theta);
    }

    const float vecMag = sqrtf(phaseCos * phaseCos + phaseSin * phaseSin);
    if (vecMag > 0.30f) {
      const float err = atan2f(phaseSin, phaseCos) / kTwoPi;  // -0.5 .. +0.5 beats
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
  } else {
    // Manual Tap / Lock stays strictly crystal-clocked so off-beat synths or sidechain swells
    // can never drag a tapped beat out of phase.
    phaseCos = 0.f;
    phaseSin = 0.f;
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
  frame.tempoLocked = tempoLocked;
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
  frame.bpm = tempoLocked ? smoothBpm : 0.f;
  frame.tempoLocked = tempoLocked;
  if (!tempoLocked) {
    smoothBpm = 0.f;
    tempoConfidence = 0.f;
    for (float& b : tempoBelief) b = 0.f;
  }
  noveltyCount = 0;
  scanPhase = 0;
  for (float& s : bandScale) s = 0.f;
  for (float& l : prevLog) l = 0.f;
  for (float& l : prevLog2) l = 0.f;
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
