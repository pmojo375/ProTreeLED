#pragma once
#include <stdint.h>

constexpr int SAMPLE_RATE = 16000;
constexpr int SAMPLES = 512;
constexpr int HOP_SAMPLES = 256;
constexpr int FFT_BANDS = 16;

enum AudioHit : uint8_t {
  AudioHitBeat      = 1 << 0,
  AudioHitKick      = 1 << 1,
  AudioHitSnare     = 1 << 2,
  AudioHitHiHat     = 1 << 3,
  AudioHitBassSpike = 1 << 4,
  AudioHitMidSpike  = 1 << 5,
  AudioHitTrebSpike = 1 << 6,
};

struct AudioFrame {
  float rms = 0;                   // Raw AC amplitude in signed 24-bit microphone units
  float smoothRms = 0;             // Smoothed AC RMS for flicker-free auto-brightness
  float level = 0;                 // Smoothed 0..1 overall level envelope
  float peakLevel = 0;             // Gravity-falling peak hold for overall level (0..1)
  float bands[FFT_BANDS] = {};     // 16 FastLED EQ bins (0..1), INMP441 + pink-noise corrected
  float bandPeaks[FFT_BANDS] = {}; // Per-band gravity-falling peak hold (0..1)
  float bass = 0;                  // Equalizer bass (0..1)
  float mid = 0;                   // Equalizer mid (0..1)
  float treble = 0;                // Equalizer treble (0..1)
  float vibeBass = 0;              // Self-normalizing relative bass (~1.0 avg, 0 in silence)
  float vibeMid = 0;               // Self-normalizing relative mid
  float vibeTreble = 0;            // Self-normalizing relative treble
  float dominantFreqHz = 0;        // Strongest EQ frequency (Hz)
  float beatPhase = 0;             // 0..1 phase within current beat cycle
  float bpm = 0;                   // Estimated tempo (BPM)
  bool silent = true;              // True when gated below room noise floor / silent
  uint8_t hits = 0;                // Latched AudioHit bitmask for this render frame
};

struct PreparedPcm {
  float rms = 0;                   // Raw AC RMS in signed 24-bit microphone units
  bool silent = true;              // True when count == 0 or rms <= floor
};

// DC-remove, noise-floor gate, and scale signed left-aligned 24-bit I2S words
// into int16 PCM with headroom for FastLED's audio::Processor.
PreparedPcm prepareDetectorSamples(const int32_t* words, int16_t* out,
                                   unsigned count, float floor, float reference);

// Smooths overall level/RMS and tracks gravity-falling peak holds for meters.
class AudioFrameTracker {
 public:
  void update(AudioFrame& frame, float rawRms, float eqVolume, bool silent,
              float smoothing, float dtSeconds);
  void decayIdle(AudioFrame& frame, float rawRms, float dtSeconds);
  void reset();

 private:
  float levelHold = 0;
  float bandHold[FFT_BANDS] = {};
};
