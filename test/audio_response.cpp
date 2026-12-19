// Host regression test. Compile with src/audioAnalysis.cpp.
#include "audioAnalysis.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <vector>

static int32_t samples[SAMPLES];
static int16_t pcm[SAMPLES];

int main() {
  {
    AudioTrend trend;
    for (int i = 0; i < 200; ++i) assert(trend.update(100.f) == 0.f);
    for (int i = 0; i < 42; ++i) trend.update(300.f);
    assert(trend.update(300.f) > .9f);
    for (int i = 0; i < 86; ++i) trend.update(300.f);
    for (int i = 0; i < 42; ++i) trend.update(100.f);
    assert(trend.update(100.f) < -.9f);
  }

  // The analysis filter spans DMA blocks. Check settled amplitude across
  // multiple blocks, then reset to simulate a capture discontinuity.
  {
    MicHighPass filter;
    auto response = [&](int hz) {
      filter.reset();
      double power = 0;
      for (int i = 0; i < 36; ++i) {
        for (int j = 0; j < SAMPLES; ++j) {
          const double t = double(i * SAMPLES + j) / SAMPLE_RATE;
          samples[j] = int32_t(10000 * std::cos(6.28318530718 * hz * t)) * 256;
        }
        filter.process(samples, SAMPLES);
        if (i >= 5) {
          for (auto word : samples) {
            const double v = (word >> 8) / 10000.;
            power += v * v;
          }
        }
      }
      return std::sqrt(2 * power / (31 * SAMPLES));
    };
    assert(response(0) < 0.001);
    assert(response(8) < 0.05);
    assert(std::abs(response(40) - 0.707) < 0.01);
    assert(response(80) > 0.96);
    filter.reset();
    int32_t zero = 0;
    filter.process(&zero, 1);
    assert(zero == 0);
  }

  // DC offset removal, headroom scaling, and int16 clamping.
  const int32_t biased[] = {10000 * 256, 11500 * 256, 10000 * 256, 8500 * 256};
  auto prep = prepareDetectorSamples(biased, pcm, 4, 0.f, 1500.f);
  assert(!prep.silent);
  assert(std::abs(prep.rms - 1060.66f) < 1.f);
  assert(pcm[0] == 0 && pcm[1] == 4096 && pcm[2] == 0 && pcm[3] == -4096);

  prep = prepareDetectorSamples(biased, pcm, 4, 0.f, 1.f);
  assert(!prep.silent && pcm[1] == 32767 && pcm[3] == -32768);

  // Constant DC signal or below-floor signal gates cleanly to silence.
  std::fill_n(samples, SAMPLES, 12000 * 256);
  prep = prepareDetectorSamples(samples, pcm, SAMPLES, 80.f, 1500.f);
  assert(prep.silent && prep.rms == 0.f);
  for (int16_t s : pcm) assert(s == 0);

  for (int i = 0; i < SAMPLES; ++i) {
    double wave = std::sin(6.283185307179586 * 4 * i / SAMPLES);
    samples[i] = int32_t(12000 + 50 * wave) * 256;
  }
  prep = prepareDetectorSamples(samples, pcm, SAMPLES, 80.f, 1500.f);
  assert(prep.silent && prep.rms > 30.f && prep.rms < 40.f);
  for (int16_t s : pcm) assert(s == 0);

  // Above-floor tone passes smoothly with noise-floor attenuation and headroom.
  for (int i = 0; i < SAMPLES; ++i) {
    double wave = std::sin(6.283185307179586 * 8 * i / SAMPLES);
    samples[i] = int32_t(12000 + 2000 * wave) * 256;
  }
  prep = prepareDetectorSamples(samples, pcm, SAMPLES, 80.f, 1500.f);
  assert(!prep.silent && std::abs(prep.rms - 1414.2f) < 2.f);
  int16_t maxAbs = 0;
  for (int16_t s : pcm) maxAbs = std::max<int16_t>(maxAbs, std::abs(s));
  assert(maxAbs > 4500 && maxAbs < 6000);

  // Envelope smoothing and gravity-falling peak holds.
  AudioFrame frame{};
  AudioFrameTracker tracker;
  for (int b = 0; b < FFT_BANDS; ++b) frame.bands[b] = b == 2 ? 0.9f : 0.2f;
  for (int n = 0; n < 10; ++n) {
    tracker.update(frame, 1400.f, 0.85f, false, 0.7f, 0.016f);
  }
  assert(frame.smoothRms > 1000.f);
  assert(frame.level > 0.75f && frame.peakLevel >= frame.level);
  assert(frame.bandPeaks[2] > 0.89f);

  // During silence, level decays while peak holds briefly then falls smoothly.
  for (int b = 0; b < FFT_BANDS; ++b) frame.bands[b] = 0.f;
  const float peakBefore = frame.peakLevel;
  tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.05f);
  assert(frame.peakLevel == peakBefore);  // Still within hold window.
  for (int n = 0; n < 160; ++n) {
    tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.016f);
  }
  assert(frame.level < 0.02f && frame.peakLevel < 0.05f && frame.bandPeaks[2] < 0.05f);

  // Idle decay keeps raw RMS updated while clearing visual envelopes.
  frame.level = 0.8f;
  frame.bands[0] = 0.7f;
  for (int n = 0; n < 80; ++n) tracker.decayIdle(frame, 250.f, 0.016f);
  assert(frame.rms == 250.f && frame.level < 0.01f && frame.bands[0] < 0.01f);

  // Double-time and half-time BPM harmonics fold into [60, 160] BPM.
  assert(std::abs(normalizeTempoBpm(200.f) - 100.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(176.f) - 88.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(120.f) - 120.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(45.f) - 90.f) < 0.01f);
  assert(normalizeTempoBpm(0.f) == 0.f);

  // Raw-FFT SuperFlux + 8.2s Hybrid Fourier-Autocorrelation Tempogram + monotonic PLL
  // locks within +/-1.5 BPM across diverse genres (Hip-Hop, Acoustic Ballad, 3/4 Waltz,
  // Rock with 1-bar fill, EDM with breakdown, Fast Rock) while advancing 1->2->3->4->1.
  struct GenreCase {
    float bpm;
    int meter;
    bool acousticMid;
    float subAmp;
    bool midFill;
    float phaseOff;
  };
  const GenreCase genres[] = {
      {68.f, 4, false, 0.30f, false, 0.00f},   // Slow Hip-Hop / R&B
      {74.f, 4, true, 0.35f, false, 0.00f},    // Acoustic Ballad (no sub-bass + vibrato)
      {90.f, 3, true, 0.20f, false, 0.00f},    // 3/4 Waltz
      {108.f, 4, false, 0.35f, true, 0.26f},   // Rock + 1-bar fill, started out of phase
      {128.f, 4, false, 0.25f, true, 0.00f},   // EDM + breakdown
      {148.f, 4, false, 0.25f, false, 0.00f},  // Fast Rock / Pop
  };
  const float dt = 0.032f;  // 1024 samples @ 32 kHz
  for (const auto& c : genres) {
    tracker.reset();
    AudioFrame song{};
    const float period = 60.f / c.bpm;
    uint8_t expectedBeat = 2;
    int beatTransitions = 0;
    float previousPhase = 0;
    int trustedBeats = 0;
    int alignedKicks = 0;
    int lateKicks = 0;
    for (int hop = 0; hop < 460; ++hop) {
      const float t = hop * dt + c.phaseOff;
      const float beatPos = std::fmod(t, period) / period;
      const int beatIdx = int(std::floor(t / period)) % c.meter;
      const bool inBreak = c.midFill && (hop >= 280 && hop < 330);
      const float beatPulse = inBreak ? (0.25f + 0.15f * std::sin(t * 25.f))
                                      : (beatPos < 0.12f ? 1.f : std::exp(-beatPos * 10.f));
      const float eighthPos = std::fmod(t + period * 0.5f, period) / period;
      const float eighthPulse = inBreak ? 0.2f : (eighthPos < 0.09f ? c.subAmp : 0.f);
      const float accent = beatIdx == 0 ? 1.0f : (c.meter == 3 ? 0.60f : 0.78f);

      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        if (c.acousticMid) {
          const float vib = 0.12f * (1.f + std::sin(t * 36.f + b));
          if (b < 3) raw[b] = 5.f;
          else if (b < 11) raw[b] = 5.f + 120.f * (beatPulse * accent + eighthPulse * 0.45f) + 15.f * vib;
          else raw[b] = 5.f + 80.f * eighthPulse + 10.f * vib;
        } else {
          if (b < 4) raw[b] = 8.f + 180.f * beatPulse * accent;
          else if (b < 10) raw[b] = 6.f + 110.f * (beatPulse * 0.65f + eighthPulse * 0.40f);
          else raw[b] = 4.f + 90.f * eighthPulse;
        }
        // Heavily smoothed visual bands confirm SuperFlux ignores visual decay.
        song.bands[b] = song.bands[b] * 0.92f + std::min(1.f, raw[b] / 180.f) * 0.08f;
      }
      song.bass = song.bands[1];
      const bool kickHit = !inBreak && !c.acousticMid && beatPos < 0.06f;
      const TempoUpdateResult res = tracker.updateTempo(song, kickHit, false, dt, raw);
      // The internal phase keeps running during acquisition. Only an
      // established clock should expose ticks to the show.
      if (song.beatPhase < previousPhase) {
        ++beatTransitions;
        assert(song.beatNumber == expectedBeat);
        assert(res.beatTick == song.clockActive);
      } else {
        assert(!res.beatTick);
      }
      previousPhase = song.beatPhase;
      expectedBeat = song.nextBeat;
      if (!song.barAligned) {
        assert(song.nextBeat == song.beatNumber % 4 + 1);
        assert(!res.downbeatTick);
      }
      if (res.beatTick) ++trustedBeats;
      if (res.downbeatTick) {
        assert(song.beatNumber == 1);
        assert(song.barAligned && res.beatTick);
      }
      if (hop > 350 && !inBreak && beatPos < 0.06f) {
        ++lateKicks;
        const float err = song.beatPhase >= 0.5f ? (1.f - song.beatPhase) : song.beatPhase;
        if (err < 0.20f) ++alignedKicks;
      }
      assert(song.beatNumber >= 1 && song.beatNumber <= 4);
      assert(song.beatPhase >= 0.f && song.beatPhase < 1.f);
    }
    assert(beatTransitions >= 14);
    assert(trustedBeats >= 4);
    assert(lateKicks > 0 && alignedKicks * 2 >= lateKicks);
    assert(song.beatConfidence > 0.50f);
    assert(std::abs(song.bpm - c.bpm) < 1.5f);
  }

  // Zero-silence song change (132 BPM -> 84 BPM) smoothly overtakes belief hysteresis.
  tracker.reset();
  AudioFrame trans{};
  for (int hop = 0; hop < 700; ++hop) {
    const float target = hop < 300 ? 132.f : 84.f;
    const float period = 60.f / target;
    const float t = hop * dt;
    const float beatPos = std::fmod(t, period) / period;
    const float pulse = beatPos < 0.12f ? 1.f : std::exp(-beatPos * 10.f);
    float raw[FFT_BANDS];
    for (int b = 0; b < FFT_BANDS; ++b) {
      raw[b] = b < 6 ? 6.f + 160.f * pulse : 5.f + 40.f * pulse;
      trans.bands[b] = std::min(1.f, raw[b] / 160.f);
    }
    trans.bass = trans.bands[1];
    tracker.updateTempo(trans, beatPos < 0.06f, false, dt, raw);
    if (hop == 299) assert(std::abs(trans.bpm - 132.f) < 2.0f);
  }
  assert(std::abs(trans.bpm - 84.f) < 2.0f);

  // Manual Tap Tempo (natural 1->2->3->4->1 progression across intervening hops, immediate pulse,
  // PLL immunity when locked), 1/2x, 2x, and Lock / Auto behavior.
  tracker.reset();
  AudioFrame tapped{};
  uint32_t tapMs = 1000;
  tracker.tapTempo(tapMs);
  TempoUpdateResult tr = tracker.updateTempo(tapped, false, false, dt);
  assert(tr.beatTick && tr.downbeatTick && tapped.beatNumber == 1);

  // Reproduces Codex PR #33 review finding: run 50 intervening 10 ms updates (500 ms total)
  // and also slightly late 515 ms intervals so clockBeat already wraps via updateTempo()
  // before tapTempo() fires; beat sequence must stay strictly 1 -> 2 -> 3 -> 4 -> 1.
  const int tapGapsMs[4] = {500, 500, 515, 490};
  const uint8_t expectedTapBeats[4] = {2, 3, 4, 1};
  for (int ti = 0; ti < 4; ++ti) {
    const int stepMs = 10;
    for (int elapsed = stepMs; elapsed <= tapGapsMs[ti]; elapsed += stepMs) {
      tracker.updateTempo(tapped, false, false, 0.010f);
    }
    tapMs += uint32_t(tapGapsMs[ti]);
    tracker.tapTempo(tapMs);
    tr = tracker.updateTempo(tapped, false, false, 0.010f);
    assert(tr.beatTick);
    assert(tapped.tempoLocked);
    assert(tapped.beatNumber == expectedTapBeats[ti]);
    assert(tr.downbeatTick == (expectedTapBeats[ti] == 1));
  }
  assert(std::abs(tapped.bpm - 119.7f) < 1.2f);

  // Also test standard 476 ms (~126 BPM) taps with 15 intervening 32 ms hops.
  tracker.reset();
  tapped = AudioFrame{};
  tracker.tapTempo(1000);
  tr = tracker.updateTempo(tapped, false, false, dt);
  assert(tr.beatTick && tr.downbeatTick && tapped.beatNumber == 1);
  for (int ti = 0; ti < 4; ++ti) {
    for (int hop = 0; hop < 15; ++hop) tracker.updateTempo(tapped, false, false, dt);
    tracker.tapTempo(uint32_t(1000 + (ti + 1) * 476));
    tr = tracker.updateTempo(tapped, false, false, dt);
    assert(tr.beatTick && tapped.beatNumber == uint8_t((ti + 1) % 4 + 1));
    assert(tr.downbeatTick == (tapped.beatNumber == 1));
  }
  assert(tapped.tempoLocked && std::abs(tapped.bpm - 126.05f) < 0.6f);

  // When manually locked, heavy off-beat syncopated audio onsets must NOT drag phase off the crystal clock.
  const float lockedBpm = tapped.bpm;
  const float lockedPeriod = 60.f / lockedBpm;
  float elapsedLocked = 0.f;
  for (int hop = 0; hop < 125; ++hop) {  // 4.0 seconds
    elapsedLocked += dt;
    const float expectedPhase = std::fmod(elapsedLocked + dt, lockedPeriod) / lockedPeriod;
    const bool offbeatSpike = std::fabs(expectedPhase - 0.5f) < 0.08f;
    float raw[FFT_BANDS];
    for (int b = 0; b < FFT_BANDS; ++b) raw[b] = offbeatSpike ? 220.f : 10.f;
    tapped.bass = offbeatSpike ? 0.95f : 0.10f;
    tracker.updateTempo(tapped, offbeatSpike, false, dt, raw);
  }
  const float expectedFinalPhase = std::fmod(elapsedLocked + dt, lockedPeriod) / lockedPeriod;
  float phaseDiff = std::fabs(tapped.beatPhase - expectedFinalPhase);
  if (phaseDiff > 0.5f) phaseDiff = 1.f - phaseDiff;
  assert(phaseDiff < 0.03f);

  // Single tap after >2.2s pause snaps Beat 1 without changing locked BPM.
  tracker.tapTempo(9000);
  tr = tracker.updateTempo(tapped, false, false, dt);
  assert(tr.beatTick && tr.downbeatTick && tapped.beatNumber == 1 &&
         std::abs(tapped.bpm - lockedBpm) < 0.1f);

  tracker.scaleTempo(0.5f);
  tracker.updateTempo(tapped, false, false, dt);
  assert(std::abs(tapped.bpm - lockedBpm * 0.5f) < 0.5f);
  tracker.scaleTempo(2.f);
  tracker.updateTempo(tapped, false, false, dt);
  assert(std::abs(tapped.bpm - lockedBpm) < 0.5f);
  tracker.setTempoLocked(false);
  tracker.updateTempo(tapped, false, false, dt);
  assert(!tapped.tempoLocked);

  // No fallback BPM can be locked, even by a stale UI command.
  tracker.reset();
  tracker.setTempoLocked(true);
  tracker.scaleTempo(2.f);
  assert(!tracker.isTempoLocked());

  // An explicit grid outlives the noise gate, but must stop emitting cues
  // once the rest exceeds the hold. A steady bass level has no bar origin.
  tracker.tapTempo(1000);
  tracker.tapTempo(1500);
  tracker.scaleTempo(1.f);
  AudioFrame rests{};
  for (int hop = 0; hop < 500; ++hop) {
    for (float& band : rests.bands) band = 0.5f;
    tracker.updateTempo(rests, false, false, dt);
    assert(!rests.barAligned);
  }
  for (int hop = 0; hop < 100; ++hop) {
    tracker.update(rests, 0.f, 0.f, true, 0.7f, dt);
    const auto clock = tracker.updateTempo(rests, false, true, dt);
    assert(rests.tempoLocked && rests.bpm == 120.f);
    assert(rests.clockActive == (rests.silenceSeconds <= kBeatHoldSeconds));
    if (!rests.clockActive) assert(!clock.beatTick && !clock.downbeatTick);
  }

  // Dense four-on-the-floor EDM (Levels-style: 126 BPM kick + 2&4 claps + off-beat sidechain +
  // syncopated dotted-eighth synth riff + loud floor) locks accurately at 126 BPM with high confidence.
  {
    tracker.reset();
    AudioFrame edm{};
    const float bpm = 126.f;
    const float period = 60.f / bpm;
    for (int hop = 0; hop < 550; ++hop) {
      const float t = hop * dt;
      const float beatPos = std::fmod(t, period) / period;
      const int beatIdx = int(std::floor(t / period)) % 4;
      const float eighthPos = std::fmod(t + period * 0.5f, period) / period;
      const float sixteenthPos = std::fmod(t, period * 0.25f) / (period * 0.25f);
      const int step16 = int(std::floor(t / (period * 0.25f))) % 16;
      const float kick = beatPos < 0.14f ? 1.f : std::exp(-beatPos * 7.f);
      const float clap = (beatIdx == 1 || beatIdx == 3) ? (beatPos < 0.14f ? 1.f : std::exp(-beatPos * 9.f)) : 0.f;
      const float sidechain = 0.15f + 0.85f * std::pow(std::sin(3.1415926f * beatPos), 1.5f);
      const bool synthStep = (step16 == 0 || step16 == 3 || step16 == 6 ||
                              step16 == 8 || step16 == 11 || step16 == 14);
      const float synth = synthStep ? std::exp(-sixteenthPos * 4.f) : 0.f;
      const float hat = eighthPos < 0.10f ? 0.8f : 0.f;
      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        if (b < 4) raw[b] = 55.f + 120.f * kick + 70.f * sidechain;
        else if (b < 11) raw[b] = 55.f + 95.f * synth + 90.f * clap + 55.f * sidechain;
        else raw[b] = 35.f + 85.f * hat + 75.f * clap + 50.f * synth;
        edm.bands[b] = std::min(1.f, raw[b] / 220.f);
      }
      edm.bass = edm.bands[1];
      tracker.updateTempo(edm, beatPos < 0.08f, false, dt, raw);
    }
    assert(std::abs(edm.bpm - 126.f) < 1.5f);
    assert(edm.beatConfidence >= 0.75f);
  }

  // Real-world degraded room-mic EDM (1/f^1.5 pink spectral tilt, empty bin 1 matching
  // FastLED 32kHz/1024 LOG_REBIN, small-speaker 0.15x bass roll-off, Rayleigh bin variance,
  // and heavy continuous background flux) still locks at 126 BPM with >= 65% confidence.
  {
    tracker.reset();
    AudioFrame roomEdm{};
    const float bpm = 126.f;
    const float period = 60.f / bpm;
    uint32_t rng = 0x9E3779B9u;
    auto rand01 = [&]() -> float {
      rng = rng * 1664525u + 1013904223u;
      return float(rng >> 8) / 16777216.f;
    };
    for (int hop = 0; hop < 650; ++hop) {
      const float t = hop * dt;
      const float beatPos = std::fmod(t, period) / period;
      const int beatIdx = int(std::floor(t / period)) % 4;
      const float sixteenthPos = std::fmod(t, period * 0.25f) / (period * 0.25f);
      const int step16 = int(std::floor(t / (period * 0.25f))) % 16;
      const float kick = beatPos < 0.14f ? 1.f : std::exp(-beatPos * 7.f);
      const float clap = (beatIdx == 1 || beatIdx == 3) ? std::exp(-beatPos * 10.f) : 0.f;
      const bool synthStep = (step16 == 0 || step16 == 3 || step16 == 6 ||
                              step16 == 8 || step16 == 11 || step16 == 14);
      const float synth = synthStep ? std::exp(-sixteenthPos * 3.5f) : 0.f;
      const float hat = (std::fmod(t + period * 0.5f, period) / period < 0.12f) ? 0.7f : 0.f;
      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        if (b == 1) {
          raw[b] = 0.f;
          roomEdm.bands[b] = 0.f;
          continue;
        }
        const float tilt = std::pow(1.f / (1.f + b * 0.65f), 1.5f);
        const float base = (35.f + 0.90f * 90.f * rand01()) * tilt;
        float sig = 0.f;
        if (b < 4) sig = 0.15f * 110.f * kick * tilt;
        else if (b < 11) sig = (75.f * synth + 65.f * clap + 45.f * kick) * tilt;
        else sig = (60.f * hat + 55.f * clap + 40.f * synth) * tilt;
        const float rayleigh = 0.55f + 0.90f * rand01();
        raw[b] = (base + sig) * rayleigh;
        roomEdm.bands[b] = std::min(1.f, raw[b] / 150.f);
      }
      roomEdm.bass = roomEdm.bands[0];
      tracker.updateTempo(roomEdm, false, false, dt, raw);
    }
    assert(std::abs(roomEdm.bpm - 126.f) < 1.5f);
    assert(roomEdm.beatConfidence >= 0.65f);
  }

  // Random unpitched noise (<15%) and random mid-band speech bursts (<30%) must NOT lock high.
  {
    tracker.reset();
    AudioFrame noise{};
    uint32_t rng = 0x12345678u;
    for (int hop = 0; hop < 420; ++hop) {
      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        rng = rng * 1664525u + 1013904223u;
        raw[b] = 20.f + float((rng >> 16) & 0xFFu) * 0.6f;
        noise.bands[b] = raw[b] / 255.f;
      }
      noise.bass = noise.bands[1];
      tracker.updateTempo(noise, false, false, dt, raw);
    }
    assert(noise.beatConfidence < 0.15f);

    tracker.reset();
    AudioFrame speech{};
    float maxSpeechConf = 0.f;
    for (int hop = 0; hop < 550; ++hop) {
      rng = rng * 1664525u + 1013904223u;
      const float u0 = float(rng >> 8) / 16777216.f;
      const float burst = u0 < 0.18f ? (0.5f + u0) : 0.f;
      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        rng = rng * 1664525u + 1013904223u;
        const float u = float(rng >> 8) / 16777216.f;
        const float tilt = 1.f / (1.f + b * 0.65f);
        const float base = (35.f + 36.f * u) * tilt;
        const float sig = (b >= 4 && b < 11) ? (90.f * burst * tilt) : 0.f;
        raw[b] = (base + sig) * (0.55f + 0.90f * u);
        speech.bands[b] = std::min(1.f, raw[b] / 150.f);
      }
      speech.bass = speech.bands[0];
      tracker.updateTempo(speech, false, false, dt, raw);
      if (hop > 200 && speech.beatConfidence > maxSpeechConf) {
        maxSpeechConf = speech.beatConfidence;
      }
    }
    assert(maxSpeechConf < 0.30f);
  }

  // AudioAutoGain: quiet room -> loud EDM (clipping guard) -> quiet breakdown -> steady fan -> quiet again,
  // plus booting into loud music with a stale high manualFloor & kick transient dynamics preservation.
  {
    const RawAudioStats rs = measureRawAudioStats(biased, 4);
    assert(std::abs(rs.rms - 1060.66f) < 1.f && std::abs(rs.peakAbs - 1500.f) < 1.f);

    // Empty startup blocks, then an uneven room floor and a real onset.
    {
      AudioAutoGain startup;
      for (int i = 0; i < 12; ++i) assert(startup.update(0, 0, dt, true, 80, 1500).silent);
      for (float level : {460.f, 510.f, 640.f, 780.f, 550.f, 660.f, 610.f, 720.f}) {
        assert(startup.update(level, 3 * level, dt, true, 80, 1500).silent);
      }
      assert(!startup.update(1600, 4000, dt, true, 80, 1500).silent);
      startup.reset();
      assert(!startup.update(480, 1400, dt, true, 80, 1500, true).silent);
    }

    // Booting directly into 4000 RMS music with stale manualFloor = 800 still caps floorEst <= 120
    // so music is not silenced, and kick peaks (5x RMS) don't spike reference unnecessarily while
    // true clipping peaks (12x RMS) are clamped safely below int16 max (32767).
    {
      AudioAutoGain bootAg;
      AutoGainResult r0 = bootAg.update(4000.f, 8000.f, dt, true, 800.f, 1500.f);
      assert(!r0.silent && r0.floor < 220.f);

      AudioAutoGain kickAg;
      for (int i = 0; i < 60; ++i) kickAg.update(1000.f, 2000.f, dt, true, 80.f, 1500.f);
      const AutoGainResult baseRes = kickAg.update(1000.f, 2000.f, dt, true, 80.f, 1500.f);
      const AutoGainResult kickRes = kickAg.update(1000.f, 5000.f, dt, true, 80.f, 1500.f);
      assert(std::abs(kickRes.reference - baseRes.reference) < 20.f);  // 5x kick peak preserved!
      const AutoGainResult clipRes = kickAg.update(1000.f, 12000.f, dt, true, 80.f, 1500.f);
      assert(clipRes.reference > baseRes.reference);
      assert(12000.f * (4096.f / clipRes.reference) < 32767.f);
    }

    AudioAutoGain ag;
    AutoGainResult st{};
    // 1. Quiet room (~45 RMS) -> gates silent.
    for (int i = 0; i < 60; ++i) st = ag.update(45.f, 70.f, dt, true, 80.f, 1500.f);
    assert(st.silent && st.floor > 65.f && st.floor < 100.f);

    // 2. Sudden loud EDM (4500 RMS, 16000 peak, modulated 2200..6500) -> opens immediately, prevents clipping,
    //    and does NOT let noise floor creep up during rhythmic music.
    for (int i = 0; i < 300; ++i) {
      const bool beat = (i % 15) < 4;
      const float r = beat ? 6200.f : 2200.f;
      const float p = beat ? 16500.f : 5000.f;
      st = ag.update(r, p, dt, true, 80.f, 1500.f);
      assert(!st.silent);
      assert(p * (4096.f / st.reference) <= 31500.f);  // Clamped safely below int16 max (32767)!
    }
    assert(st.floor < 140.f);  // Floor stayed anchored low during loud music!
    const float loudRef = st.reference;

    // 3. Quiet vocal breakdown (260 RMS) immediately after loud EDM -> stays active!
    st = ag.update(260.f, 520.f, dt, true, 80.f, 1500.f);
    assert(!st.silent);

    // 4. Silence freezes reference level (no gain pumping in silence).
    for (int i = 0; i < 120; ++i) st = ag.update(45.f, 70.f, dt, true, 80.f, 1500.f);
    assert(st.silent);
    assert(st.reference >= loudRef * 0.85f);

    // 5. Steady HVAC/fan turns on (190 RMS, flat low-modulation) -> floor adapts up and silences fan.
    for (int i = 0; i < 900; ++i) {  // ~29 seconds of steady fan
      const float r = 190.f + (i % 2 == 0 ? 8.f : -8.f);
      st = ag.update(r, r * 1.4f, dt, true, 80.f, 1500.f);
    }
    assert(st.silent && st.floor > 195.f);

    // 6. Fan turns off -> floor quickly drops back down.
    for (int i = 0; i < 90; ++i) st = ag.update(45.f, 70.f, dt, true, 80.f, 1500.f);
    assert(st.silent && st.floor < 105.f);

    // 7. Disabling Auto Gain immediately uses manual floor/reference.
    st = ag.update(120.f, 200.f, dt, false, 80.f, 1500.f);
    assert(!st.autoActive && !st.silent && st.floor == 80.f && st.reference == 1500.f);
  }

  // Silence duration accumulates while quiet and resets immediately when audio returns.
  frame.silenceSeconds = 0.f;
  for (int n = 0; n < 50; ++n) tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.1f);
  assert(frame.silenceSeconds > 4.9f);
  tracker.update(frame, 1200.f, 0.7f, false, 0.7f, 0.016f);
  assert(frame.silenceSeconds == 0.f);

  // End-to-end 32 kHz time-domain 24-bit I2S pipeline tests using TempoSpectrumAnalyzer,
  // AudioAutoGain, and AudioFrameTracker with 50%-overlapped Hann SuperFlux.
  {
    static TempoSpectrumAnalyzer tdSpec;
    static AudioAutoGain tdAg;
    static AudioFrameTracker tdTracker;
    constexpr float kTwoPi = 6.28318530718f;
    uint32_t rng = 77u;
    auto rand01 = [&]() -> float {
      rng = rng * 1664525u + 1013904223u;
      return float(rng >> 8) / 16777216.f;
    };
    auto randn = [&]() -> float {
      const float u1 = std::max(1e-6f, rand01());
      const float u2 = rand01();
      return std::sqrt(-2.f * std::log(u1)) * std::cos(kTwoPi * u2);
    };
    auto addReverb = [&](const std::vector<float>& dry, float mix) -> std::vector<float> {
      const int d[4] = {int(0.029f * SAMPLE_RATE), int(0.043f * SAMPLE_RATE),
                        int(0.067f * SAMPLE_RATE), int(0.097f * SAMPLE_RATE)};
      const float g[4] = {0.55f, 0.52f, 0.48f, 0.45f};
      std::vector<float> rb[4];
      int idx[4] = {0, 0, 0, 0};
      for (int j = 0; j < 4; ++j) rb[j].assign(d[j], 0.f);
      std::vector<float> out(dry.size());
      for (size_t n = 0; n < dry.size(); ++n) {
        const float x = dry[n];
        const float wet = 0.25f * (rb[0][idx[0]] + rb[1][idx[1]] + rb[2][idx[2]] + rb[3][idx[3]]);
        for (int j = 0; j < 4; ++j) {
          rb[j][idx[j]] = x + rb[j][idx[j]] * g[j];
          idx[j] = (idx[j] + 1) % d[j];
        }
        out[n] = (1.f - mix * 0.5f) * x + mix * wet;
      }
      return out;
    };
    auto hpf = [&](const std::vector<float>& in, float fc) -> std::vector<float> {
      const float rc = 1.f / (kTwoPi * fc);
      const float a = rc / (rc + 1.f / float(SAMPLE_RATE));
      std::vector<float> out(in.size());
      float px = 0.f;
      float py = 0.f;
      for (size_t n = 0; n < in.size(); ++n) {
        const float y = a * (py + in[n] - px);
        px = in[n];
        py = y;
        out[n] = y;
      }
      return out;
    };

    struct TdSummary {
      AudioFrame frame;
      int ticks = 0;
      int gapTicks = 0;
      float maxFloor = 0.f;
      float finalFloor = 0.f;
      float maxLateConf = 0.f;
      bool silentAt29s = false;
      bool finalSilent = false;
    };
    auto runStream = [&](const std::vector<float>& buf) -> TdSummary {
      tdSpec.reset();
      tdAg.reset();
      tdTracker.reset();
      TdSummary out{};
      const int nhops = int(buf.size()) / SAMPLES;
      int32_t words[SAMPLES];
      for (int hop = 0; hop < nhops; ++hop) {
        for (int i = 0; i < SAMPLES; ++i) {
          words[i] = int32_t(std::round(buf[hop * SAMPLES + i])) * 256;
        }
        const RawAudioStats rs = measureRawAudioStats(words, SAMPLES);
        const TempoSpectrumResult spec = tdSpec.analyze(words, SAMPLES, dt);
        const bool musicActive = spec.valid && (spec.bandMod > 0.14f || out.frame.beatConfidence > 0.15f);
        const AutoGainResult ag = tdAg.update(rs.rms, rs.peakAbs, dt, true, 80.f, 1500.f, musicActive);
        out.maxFloor = std::max(out.maxFloor, ag.floor);
        out.finalFloor = ag.floor;
        out.finalSilent = ag.silent;
        if (hop == int(29.f / dt)) out.silentAt29s = ag.silent;

        tdTracker.update(out.frame, rs.rms, ag.silent ? 0.f : 0.6f, ag.silent, 0.7f, dt);
        const auto clock = tdTracker.updateTempo(
            out.frame, false, ag.silent, dt, spec.valid ? spec.curBands : nullptr,
            spec.valid ? spec.prevHalfBands : nullptr);
        if (hop > 375 && clock.beatTick) {
          ++out.ticks;
          if (ag.silent) ++out.gapTicks;
        }
        if (hop > 250) {
          out.maxLateConf = std::max(out.maxLateConf, out.frame.beatConfidence);
        }
      }
      return out;
    };

    // 1. Pure 440 Hz tone + broadband coverage across all 16 bands (no dead bin 1).
    {
      tdSpec.reset();
      int32_t toneWords[SAMPLES];
      for (int i = 0; i < SAMPLES; ++i) {
        toneWords[i] = int32_t(std::round(1200.f * std::sin(kTwoPi * 440.f * float(i) / SAMPLE_RATE))) * 256;
      }
      const TempoSpectrumResult tone = tdSpec.analyze(toneWords, SAMPLES, dt);
      assert(tone.valid);
      assert(std::abs(tone.dominantFreqHz - 440.f) < 8.f);

      tdSpec.reset();
      for (int i = 0; i < SAMPLES; ++i) {
        toneWords[i] = int32_t(std::round(randn() * 1000.f)) * 256;
      }
      const TempoSpectrumResult broad = tdSpec.analyze(toneWords, SAMPLES, dt);
      assert(broad.valid);
      for (int b = 0; b < FFT_BANDS; ++b) {
        assert(broad.curBands[b] > 0.f);
      }
    }

    // 2. Brickwall-compressed reverb EDM (Levels-style 126 BPM, tanh(2.5x) + reverb + room noise).
    {
      rng = 77u;
      const int ns = int(26.f * SAMPLE_RATE);
      const float p = 60.f / 126.f;
      const float riff[16] = {329.6f, 329.6f, 329.6f, 293.7f, 246.9f, 246.9f, 277.2f, 329.6f,
                              329.6f, 329.6f, 440.f,  415.3f, 329.6f, 277.2f, 246.9f, 277.2f};
      const float pf[3] = {164.8f, 207.7f, 246.9f};
      float pp[3] = {0.f, 0.f, 0.f};
      float sp = 0.f, sp2 = 0.f, bp = 0.f;
      std::vector<float> dry(ns, 0.f);
      for (int n = 0; n < ns; ++n) {
        const float t = float(n) / SAMPLE_RATE;
        const float bt = std::fmod(t, p);
        const int bi = int(t / p) % 4;
        const int s16 = int(t / (p * 0.25f)) % 16;
        const float st = std::fmod(t, p * 0.25f);
        const float kick = bt < 0.16f ? 1.15f * std::exp(-bt * 22.f) *
                                            std::sin(kTwoPi * (55.f * bt + 2.75f * (1.f - std::exp(-bt * 40.f))))
                                      : 0.f;
        const float clap = ((bi == 1 || bi == 3) && bt < 0.12f)
                               ? 0.55f * std::exp(-bt * 28.f) * (rand01() * 2.f - 1.f)
                               : 0.f;
        const float sc = 0.25f + 0.75f * std::min(1.f, bt / (p * 0.35f));
        float pad = 0.f;
        for (int j = 0; j < 3; ++j) {
          pp[j] = std::fmod(pp[j] + pf[j] / SAMPLE_RATE, 1.f);
          pad += (2.f * pp[j] - 1.f) * 0.16f;
        }
        bp = std::fmod(bp + 82.4f / SAMPLE_RATE, 1.f);
        const float bass = (2.f * bp - 1.f) * 0.30f * sc;
        const float fl = riff[s16];
        sp = std::fmod(sp + fl / SAMPLE_RATE, 1.f);
        sp2 = std::fmod(sp2 + fl * 1.006f / SAMPLE_RATE, 1.f);
        const bool sa = (s16 == 0 || s16 == 2 || s16 == 3 || s16 == 5 || s16 == 6 ||
                         s16 == 8 || s16 == 10 || s16 == 11 || s16 == 13 || s16 == 14);
        const float lead = 0.38f * (sa ? std::exp(-st * 14.f) : 0.15f) *
                           ((2.f * sp - 1.f) + (2.f * sp2 - 1.f)) * 0.5f;
        const float ht = std::fmod(t + p * 0.5f, p);
        const float hat = ht < 0.05f ? 0.24f * std::exp(-ht * 60.f) * (rand01() * 2.f - 1.f) : 0.f;
        dry[n] = std::tanh((kick + clap + pad * sc + bass + lead + hat) * 2.5f);
      }
      std::vector<float> sig = addReverb(dry, 0.60f);
      for (float& s : sig) s = s * 2000.f + randn() * 110.f;
      const TdSummary res = runStream(sig);
      assert(res.maxFloor < 220.f);
      assert(std::abs(res.frame.bpm - 126.f) < 1.5f);
      // 12..26 s contains 29 beats, including beats crossing the noise gate.
      assert(res.ticks == 29);
      assert(res.frame.beatConfidence >= 0.80f);
    }

    // 3. Off-beat-heavy EDM (equal-loudness offbeat swell/hi-hat cancelling fundamental Fourier).
    {
      rng = 77u;
      const int ns = int(26.f * SAMPLE_RATE);
      const float p = 60.f / 126.f;
      std::vector<float> dry(ns, 0.f);
      for (int n = 0; n < ns; ++n) {
        const float t = float(n) / SAMPLE_RATE;
        const float bt = std::fmod(t, p);
        const float ht = std::fmod(t + p * 0.5f, p);
        const int bi = int(t / p) % 4;
        const float kick = bt < 0.15f ? 0.85f * std::exp(-bt * 22.f) *
                                            std::sin(kTwoPi * (60.f * bt + 2.5f * (1.f - std::exp(-bt * 40.f))))
                                      : 0.f;
        const float off = ht < 0.15f ? (0.75f * std::exp(-ht * 16.f) * std::sin(kTwoPi * 220.f * t) +
                                        0.55f * std::exp(-ht * 35.f) * (rand01() * 2.f - 1.f))
                                     : 0.f;
        const float clap = ((bi == 1 || bi == 3) && bt < 0.10f)
                               ? 0.45f * std::exp(-bt * 28.f) * (rand01() * 2.f - 1.f)
                               : 0.f;
        dry[n] = std::tanh((kick + off + clap) * 1.3f);
      }
      std::vector<float> sig = hpf(addReverb(dry, 0.50f), 150.f);
      for (float& s : sig) s = s * 2000.f + randn() * 150.f;
      const TdSummary res = runStream(sig);
      assert(std::abs(res.frame.bpm - 126.f) < 1.5f);
      // 12..26 s contains 29 beats, including beats crossing the noise gate.
      assert(res.gapTicks > 0);
      assert(res.ticks == 29);
      assert(res.frame.beatConfidence >= 0.80f);
    }

    // 4. Sparse 3/4 waltz (92 BPM dipping below noise floor between beats).
    {
      rng = 77u;
      const int ns = int(26.f * SAMPLE_RATE);
      const float p = 60.f / 92.f;
      std::vector<float> dry(ns, 0.f);
      for (int n = 0; n < ns; ++n) {
        const float t = float(n) / SAMPLE_RATE;
        const float bt = std::fmod(t, p);
        const int bi = int(t / p) % 3;
        dry[n] = (bi == 0)
                     ? 0.9f * std::exp(-bt * 14.f) * std::sin(kTwoPi * 98.f * t)
                     : 0.55f * std::exp(-bt * 16.f) * 0.6f *
                           (std::sin(kTwoPi * 293.7f * t) + std::sin(kTwoPi * 370.f * t));
      }
      std::vector<float> sig = addReverb(dry, 0.45f);
      for (float& s : sig) s = s * 1600.f + randn() * 80.f;
      const TdSummary res = runStream(sig);
      assert(std::abs(res.frame.bpm - 92.f) < 1.5f);
      assert(res.frame.beatConfidence >= 0.80f);
    }

    // 5. Steady pink HVAC fan turning on (45 -> ~230 RMS) and off (-> 45 RMS).
    {
      rng = 77u;
      const int ns = int(36.f * SAMPLE_RATE);
      std::vector<float> sig(ns, 0.f);
      float y = 0.f;
      for (int n = 0; n < ns; ++n) {
        const float t = float(n) / SAMPLE_RATE;
        y = 0.92f * y + randn();
        sig[n] = (t >= 4.f && t < 30.f) ? (y * 90.f) : (randn() * 45.f);
      }
      const TdSummary res = runStream(sig);
      assert(res.silentAt29s);
      assert(res.finalSilent && res.finalFloor < 105.f);
    }

    // 6. Irregular time-domain speech (<25%) and random white noise (<15%) stay unlocked.
    {
      rng = 77u;
      const int ns = int(26.f * SAMPLE_RATE);
      std::vector<float> speech(ns, 0.f);
      float nextT = 0.1f, syllEnd = 0.f, f0 = 150.f, ph = 0.f;
      for (int n = 0; n < ns; ++n) {
        const float t = float(n) / SAMPLE_RATE;
        if (t >= nextT) {
          syllEnd = t + 0.07f + 0.11f * rand01();
          nextT = syllEnd + 0.05f + 0.40f * rand01();
          f0 = 110.f + 130.f * rand01();
        }
        if (t < syllEnd) {
          ph = std::fmod(ph + f0 / SAMPLE_RATE, 1.f);
          const float env = std::sin(3.14159f * std::min(1.f, (syllEnd - t) / 0.18f));
          speech[n] = env * ((2.f * ph - 1.f) * 0.4f +
                             std::sin(kTwoPi * f0 * 3.2f * t) * 0.3f + randn() * 0.12f);
        }
        speech[n] = speech[n] * 1500.f + randn() * 80.f;
      }
      const TdSummary spRes = runStream(speech);
      assert(spRes.maxLateConf < 0.25f);

      std::vector<float> white(ns, 0.f);
      for (float& s : white) s = randn() * 800.f;
      const TdSummary wnRes = runStream(white);
      assert(wnRes.frame.beatConfidence < 0.15f);
    }
  }
}
