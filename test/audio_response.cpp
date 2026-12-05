// Host regression test. Compile with src/audioAnalysis.cpp and arduinoFFT.cpp.
#include "audioAnalysis.h"
#include <algorithm>
#include <cassert>
#include <cmath>

static int32_t samples[SAMPLES];

int main() {
  int16_t pcm[4] = {};
  const int32_t biased[] = {10000 * 256, 11500 * 256, 10000 * 256, 8500 * 256};
  makeDetectorSamples(biased, pcm, 4, 1500);
  assert(pcm[0] == 0 && pcm[1] == 4096 && pcm[2] == 0 && pcm[3] == -4096);
  makeDetectorSamples(biased, pcm, 4, 1);
  assert(pcm[1] == 32767 && pcm[3] == -32768);
  AudioAnalysis analyzer;
  std::fill_n(samples, SAMPLES, 12000 * 256);
  auto frame = analyzer.update(samples, SAMPLES, true, 80, 1500, 0.7f);
  assert(frame.rms == 0 && frame.level == 0);
  for (float band : frame.bands) assert(band == 0);

  for (int bin : {3, 32, 192}) {  // 94 Hz, 1 kHz, 6 kHz
    for (int i = 0; i < SAMPLES; ++i) {
      double wave = std::sin(6.283185307179586 * bin * i / SAMPLES);
      samples[i] = int32_t(12000 + 2000 * wave) * 256;
    }
    for (int n = 0; n < 24; ++n) frame = analyzer.update(samples, SAMPLES, true, 80, 1500, 0.7f);
    assert(std::abs(frame.rms - 1414.2f) < 2);
    auto peak = std::max_element(frame.bands, frame.bands + FFT_BANDS) - frame.bands;
    assert(peak == (bin == 3 ? 2 : bin == 32 ? 9 : 15));
    assert(frame.level > 0.9f && frame.level <= 1);
  }
  std::fill_n(samples, SAMPLES, 0);
  float before = frame.level;
  frame = analyzer.update(samples, 0, true, 100, 100, 1);
  assert(frame.level < before && frame.level > 0);
  for (int n = 0; n < 180; ++n) frame = analyzer.update(samples, 37, true, 100, 100, 1);
  assert(frame.level < 0.001f);
  for (float band : frame.bands) assert(band < 0.001f);
}
