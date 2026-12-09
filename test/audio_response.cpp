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

  // Tempo tracker smooths folded BPM and advances 1-2-3-4 beat clock cleanly.
  tracker.reset();
  for (int n = 0; n < 40; ++n) {
    tracker.updateTempo(frame, 200.f, 0.7f, n == 0, n == 0, false, 0.016f);
  }
  assert(std::abs(frame.bpm - 100.f) < 1.f);
  assert(frame.beatNumber == 2);  // 40 * 16ms = 640ms > 1 beat at 100 BPM (600ms)
  tracker.updateTempo(frame, 100.f, 0.7f, true, true, false, 0.016f);
  assert(frame.beatNumber == 1);

  // Silence duration accumulates while quiet and resets immediately when audio returns.
  frame.silenceSeconds = 0.f;
  for (int n = 0; n < 50; ++n) tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.1f);
  assert(frame.silenceSeconds > 4.9f);
  tracker.update(frame, 1200.f, 0.7f, false, 0.7f, 0.016f);
  assert(frame.silenceSeconds == 0.f);
}
