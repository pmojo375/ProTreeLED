#pragma once
#include <stdint.h>

constexpr int SAMPLE_RATE = 16000;
constexpr int SAMPLES = 512;
constexpr int FFT_BANDS = 16;

struct AudioFrame {
  float rms = 0;                 // AC amplitude in signed 24-bit microphone units
  float level = 0;               // Display envelopes, 0..1
  float bands[FFT_BANDS] = {};
};

// Single capture-task owner. One input block represents 32 ms of audio.
class AudioAnalysis {
 public:
  const AudioFrame& update(const int32_t* words, unsigned count, bool spectrum,
                           float floor, float reference, float smoothing);
 private:
  float real[SAMPLES] = {};
  float imag[SAMPLES] = {};
  AudioFrame frame;
  float recentPeak = 0;
};

// Scale signed, left-aligned I2S words for the FastLED percussion detectors.
void makeDetectorSamples(const int32_t* words, int16_t* out, unsigned count, float reference);
