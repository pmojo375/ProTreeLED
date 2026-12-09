#pragma once
#include <stdint.h>

constexpr int SAMPLE_RATE = 16000;
constexpr int SAMPLES = 512;
constexpr int HOP_SAMPLES = 512;
constexpr int FFT_BANDS = 16;

enum AudioHit : uint16_t {
  AudioHitBeat      = 1 << 0,
  AudioHitKick      = 1 << 1,
  AudioHitSnare     = 1 << 2,
  AudioHitHiHat     = 1 << 3,
  AudioHitBassSpike = 1 << 4,
  AudioHitMidSpike  = 1 << 5,
  AudioHitTrebSpike = 1 << 6,
  AudioHitDownbeat  = 1 << 7,
  AudioHitDrop      = 1 << 8,
  AudioHitBackbeat  = 1 << 9,
  AudioHitTom       = 1 << 10,
  AudioHitTransient = 1 << 11,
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
  float beatConfidence = 0;        // 0..1 beat lock confidence
  float bpm = 0;                   // Estimated tempo (BPM)
  float measurePhase = 0;          // 0..1 phase across the current measure
  float buildupProgress = 0;       // 0..1 buildup tension approaching a drop
  float dropImpact = 0;            // 0..1 strength of latest detected drop
  float vocalConfidence = 0;       // 0..1 human voice / singing presence
  float dynamicTrend = 0;          // -1..+1 diminuendo / crescendo loudness trend
  float transientStrength = 0;     // 0..1 sharp attack strength (bells, piano, plucks)
  float moodArousal = 0;           // 0..1 calm -> high energy
  float moodValence = 0;           // -1..+1 mellow/minor -> joyful/bright
  float silenceSeconds = 0;        // Seconds of continuous silence below noise floor
  uint8_t beatNumber = 1;          // 1..4 current beat in measure
  bool vocalActive = false;        // Hysteresis-gated singing indicator
  bool silent = true;              // True when gated below room noise floor / silent
  uint16_t hits = 0;               // Latched AudioHit bitmask for this render frame
};

struct PreparedPcm {
  float rms = 0;                   // Raw AC RMS in signed 24-bit microphone units
  bool silent = true;              // True when count == 0 or rms <= floor
};

// DC-remove, noise-floor gate, and scale signed left-aligned 24-bit I2S words
// into int16 PCM with headroom for FastLED's audio::Processor.
PreparedPcm prepareDetectorSamples(const int32_t* words, int16_t* out,
                                   unsigned count, float floor, float reference);

// Fold double-time / half-time BPM harmonics into the natural musical range [65, 156].
float normalizeTempoBpm(float bpm);

struct TempoUpdateResult {
  bool beatTick = false;
  bool downbeatTick = false;
};

// Smooths overall level/RMS, tracks peak holds, silence duration, and runs an
// autocorrelation comb-filter tempo estimator + monotonic 1-2-3-4 PLL beat clock.
class AudioFrameTracker {
 public:
  void update(AudioFrame& frame, float rawRms, float eqVolume, bool silent,
              float smoothing, float dtSeconds);
  TempoUpdateResult updateTempo(AudioFrame& frame, bool beatOrKickHit,
                                bool silent, float dtSeconds);
  void decayIdle(AudioFrame& frame, float rawRms, float dtSeconds);
  void reset();

 private:
  static constexpr int kNoveltyLen = 128;  // ~4.1 seconds at 31.25 Hz (32ms hops)
  static constexpr int kMinLag = 12;       // ~156 BPM
  static constexpr int kMaxLag = 30;       // ~62.5 BPM
  static constexpr int kMaxAcfLag = 62;    // Covers 2 * kMaxLag for harmonic reinforcement

  float levelHold = 0;
  float bandHold[FFT_BANDS] = {};
  float prevBands[12] = {};
  float novelty[kNoveltyLen] = {};
  int noveltyHead = 0;
  int noveltyCount = 0;
  int acfCountdown = 0;
  float noveltyMean = 0;
  float prevNovelty = 0;
  float rawBpmHistory[5] = {};
  int rawBpmHead = 0;
  int rawBpmCount = 0;
  float smoothBpm = 0;
  float tempoConfidence = 0;
  float clockPhase = 0;
  float phaseCos = 0;
  float phaseSin = 0;
  uint8_t clockBeat = 1;
};
