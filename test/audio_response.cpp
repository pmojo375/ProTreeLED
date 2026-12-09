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

  // Double-time and half-time BPM harmonics fold into [65, 156] BPM.
  assert(std::abs(normalizeTempoBpm(200.f) - 100.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(176.f) - 88.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(120.f) - 120.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(45.f) - 90.f) < 0.01f);
  assert(normalizeTempoBpm(0.f) == 0.f);

  // Autocorrelation comb-filter + monotonic PLL beat clock locks to 85 BPM (even with
  // eighth-note offbeat pulses) and 124 BPM, advancing strictly 1 -> 2 -> 3 -> 4 -> 1.
  auto runSyntheticSong = [&](float targetBpm, float eighthAmp, float phaseOffsetSec,
                              bool verifyStrictMonotonic) {
    tracker.reset();
    AudioFrame song{};
    const float dt = 0.032f;  // 512 samples @ 16 kHz
    const float period = 60.f / targetBpm;
    uint8_t prevBeat = 1;
    int beatTransitions = 0;
    int downbeats = 0;
    int alignedKicks = 0;
    int lateKicks = 0;
    for (int hop = 0; hop < 340; ++hop) {  // ~10.9 seconds
      const float t = hop * dt + phaseOffsetSec;
      const float beatPos = std::fmod(t, period) / period;
      const int beatIdx = int(std::floor(t / period)) & 3;
      const float beatPulse = beatPos < 0.14f ? 1.f : std::exp(-beatPos * 7.f);
      const float eighthPos = std::fmod(t + period * 0.5f, period) / period;
      const float eighthPulse = eighthPos < 0.10f ? eighthAmp : 0.f;
      const float downbeatBoost = beatIdx == 0 ? 1.0f : 0.72f;

      for (int b = 0; b < FFT_BANDS; ++b) {
        if (b < 4) song.bands[b] = std::min(1.f, beatPulse * downbeatBoost);
        else if (b < 8) song.bands[b] = std::min(1.f, beatPulse * 0.55f + eighthPulse * 0.45f);
        else song.bands[b] = std::min(1.f, eighthPulse);
      }
      song.bass = song.bands[1];
      const bool kickHit = beatPos < 0.06f;
      const TempoUpdateResult res = tracker.updateTempo(song, kickHit, false, dt);
      if (hop > 240 && kickHit) {
        ++lateKicks;
        const float err = song.beatPhase >= 0.5f ? (1.f - song.beatPhase) : song.beatPhase;
        if (err < 0.20f) ++alignedKicks;
      }
      if (res.beatTick) {
        ++beatTransitions;
        if (verifyStrictMonotonic) {
          const uint8_t expected = uint8_t((prevBeat % 4) + 1);
          assert(song.beatNumber == expected);
        }
        prevBeat = song.beatNumber;
      }
      if (res.downbeatTick) {
        assert(song.beatNumber == 1);
        ++downbeats;
      }
      assert(song.beatNumber >= 1 && song.beatNumber <= 4);
      assert(song.beatPhase >= 0.f && song.beatPhase < 1.f);
    }
    assert(beatTransitions >= 10);
    assert(downbeats >= 2);
    assert(lateKicks > 0 && alignedKicks * 2 >= lateKicks);
    assert(song.beatConfidence > 0.35f);
    assert(std::abs(song.bpm - targetBpm) < 3.0f);
    return song;
  };

  runSyntheticSong(74.f, 0.35f, 0.0f, true);
  runSyntheticSong(85.f, 0.40f, 0.0f, true);
  runSyntheticSong(124.f, 0.30f, 0.0f, true);
  runSyntheticSong(142.f, 0.25f, 0.0f, true);
  // Even when starting half a beat out of phase, PLL glides smoothly into phase lock
  // while keeping the 1 -> 2 -> 3 -> 4 counter strictly monotonic.
  const AudioFrame shifted = runSyntheticSong(108.f, 0.25f, 0.27f, true);
  assert(std::abs(shifted.bpm - 108.f) < 3.0f);

  // Silence duration accumulates while quiet and resets immediately when audio returns.
  frame.silenceSeconds = 0.f;
  for (int n = 0; n < 50; ++n) tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.1f);
  assert(frame.silenceSeconds > 4.9f);
  tracker.update(frame, 1200.f, 0.7f, false, 0.7f, 0.016f);
  assert(frame.silenceSeconds == 0.f);
}
