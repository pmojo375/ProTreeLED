#include "audioAnalysis.h"
#include <arduinoFFT.h>
#include <math.h>

namespace {
// Bin 1 is 31.25 Hz. Narrow bass bands widen toward the 8 kHz Nyquist limit.
constexpr unsigned edges[] = {1, 2, 3, 4, 6, 8, 11, 15, 20, 27, 37, 51, 70, 97, 134, 185, 256};
static_assert(sizeof(edges) / sizeof(edges[0]) == FFT_BANDS + 1, "Missing band edge");

float envelope(float previous, float target, float release) {
  const float weight = target > previous ? 0.85f : release;
  return previous + weight * (target - previous);
}
}

const AudioFrame& AudioAnalysis::update(const int32_t* words, unsigned count, bool spectrum,
                                        float floor, float reference, float smoothing) {
  if (count > SAMPLES) count = SAMPLES;
  float mean = 0;
  for (unsigned i = 0; i < count; ++i) {
    real[i] = words[i] >> 8;  // Signed 24-bit sample, left aligned in its I2S slot.
    mean += real[i];
  }
  if (count) mean /= count;
  float energy = 0;
  for (unsigned i = 0; i < count; ++i) {
    real[i] -= mean;
    energy += real[i] * real[i];
  }
  frame.rms = count ? sqrtf(energy / count) : 0;
  // Open headroom immediately on loud passages, recover over roughly three seconds.
  recentPeak = fmaxf(frame.rms, recentPeak * 0.99f);
  const float span = fmaxf(1, fmaxf(reference, recentPeak) - floor);
  const float signal = fmaxf(0, frame.rms - floor);
  const float release = 1.0f - 0.92f * smoothing;
  frame.level = envelope(frame.level, sqrtf(fminf(1, signal / span)), release);

  if (spectrum && signal > 0) {
    for (unsigned i = count; i < SAMPLES; ++i) real[i] = 0;
    for (float& sample : imag) sample = 0;
    ArduinoFFT<float> fft(real, imag, SAMPLES, SAMPLE_RATE);
    fft.windowing(FFTWindow::Hamming, FFTDirection::Forward);
    fft.compute(FFTDirection::Forward);
    fft.complexToMagnitude();
  }
  for (int band = 0; band < FFT_BANDS; ++band) {
    float target = 0;
    if (spectrum && signal > 0) {
      float power = 0;
      for (unsigned bin = edges[band]; bin < edges[band + 1]; ++bin) {
        power += real[bin] * real[bin];
      }
      // One-sided RMS corrected for the Hamming window's mean square (0.3974).
      float bandRms = sqrtf(2 * power / 0.3974f) / SAMPLES;
      target = sqrtf(fminf(1, bandRms * (signal / frame.rms) / span));
    }
    frame.bands[band] = envelope(frame.bands[band], target, release);
  }
  return frame;
}

void makeDetectorSamples(const int32_t* words, int16_t* out, unsigned count, float reference) {
  if (!count) return;
  float mean = 0;
  for (unsigned i = 0; i < count; ++i) mean += float(words[i] >> 8);
  mean /= count;
  // At the configured loud reference, leave headroom for percussion peaks.
  const float scale = 4096.f / fmaxf(1.f, reference);
  for (unsigned i = 0; i < count; ++i) {
    const float sample = (float(words[i] >> 8) - mean) * scale;
    out[i] = int16_t(fminf(32767.f, fmaxf(-32768.f, sample)));
  }
}
