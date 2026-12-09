// Host regression test. Compile with src/audioAnalysis.cpp.
#include "audioAnalysis.h"
#include <algorithm>
#include <cassert>
#include <cmath>

static int32_t samples[SAMPLES];
static int16_t pcm[SAMPLES];

int main() {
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
  const float dt = 0.032f;  // 512 samples @ 16 kHz
  for (const auto& c : genres) {
    tracker.reset();
    AudioFrame song{};
    const float period = 60.f / c.bpm;
    uint8_t prevBeat = 1;
    int beatTransitions = 0;
    int downbeats = 0;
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
      if (res.beatTick) {
        ++beatTransitions;
        assert(song.beatNumber == uint8_t((prevBeat % 4) + 1));
        prevBeat = song.beatNumber;
      }
      if (res.downbeatTick) {
        assert(song.beatNumber == 1);
        ++downbeats;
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
    assert(downbeats >= 3);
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

  // Manual Tap Tempo, 1/2x, 2x, and Lock / Auto behavior.
  tracker.reset();
  tracker.tapTempo(1000);
  tracker.tapTempo(1500);  // 500 ms = 120 BPM
  tracker.tapTempo(2000);
  AudioFrame tapped{};
  tracker.updateTempo(tapped, false, false, dt);
  assert(tapped.tempoLocked && std::abs(tapped.bpm - 120.f) < 0.5f && tapped.beatNumber == 1);
  tracker.scaleTempo(0.5f);
  tracker.updateTempo(tapped, false, false, dt);
  assert(std::abs(tapped.bpm - 60.f) < 0.5f);
  tracker.scaleTempo(2.f);
  tracker.updateTempo(tapped, false, false, dt);
  assert(std::abs(tapped.bpm - 120.f) < 0.5f);
  tracker.setTempoLocked(false);
  tracker.updateTempo(tapped, false, false, dt);
  assert(!tapped.tempoLocked);

  // Silence duration accumulates while quiet and resets immediately when audio returns.
  frame.silenceSeconds = 0.f;
  for (int n = 0; n < 50; ++n) tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.1f);
  assert(frame.silenceSeconds > 4.9f);
  tracker.update(frame, 1200.f, 0.7f, false, 0.7f, 0.016f);
  assert(frame.silenceSeconds == 0.f);
}
