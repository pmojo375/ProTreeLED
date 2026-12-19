#pragma once
#include <stdint.h>

// Keep 32 ms per update and 31.25 Hz FFT bins at the 32 kHz I2S clock.
constexpr int SAMPLE_RATE = 32000;
constexpr int SAMPLES = 1024;
constexpr int HOP_SAMPLES = SAMPLES;
static_assert(SAMPLES * 1000 == SAMPLE_RATE * 32, "Tempo tracking requires 32 ms blocks");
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
  AudioHitBeatClock = 1 << 12,
  AudioHitSpectralRise = 1 << 13,  // Sudden energy rise across a group of raw FFT bands
};

struct AudioFrame {
  float rms = 0;                   // High-passed AC amplitude in signed 24-bit microphone units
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
  float activeFloor = 80.f;        // Active noise-floor RMS gate (auto or manual)
  float activeReference = 1500.f;  // Active music reference RMS (auto or manual)
  float audioHopHz = 0;            // Actual audio capture loop rate (nominal 31.25 Hz)
  float audioCpuMs = 0;            // Smoothed per-hop DSP processing time (ms)
  float tempoPeakRatio = 0;        // Non-harmonic tempogram peak SNR
  float tempoAcf = 0;              // Winning periodic autocorrelation strength (0..1)
  float tempoFourier = 0;          // Winning harmonic Fourier coherence (0..1)
  uint8_t beatNumber = 1;          // 1..4 current beat in measure
  bool vocalActive = false;        // Hysteresis-gated singing indicator
  bool clockActive = false;        // Trusted grid, including short gaps between hits
  bool barAligned = false;         // Repeated accent pattern or explicit tap
  uint8_t nextBeat = 2;            // Upcoming slot, including a pending bar realignment
  bool tempoLocked = false;        // True when BPM is manually locked or tapped
  bool autoGainActive = true;      // True when automatic noise-floor & reference gain is enabled
  bool silent = true;              // True when gated below room noise floor / silent
  uint16_t hits = 0;               // Latched AudioHit bitmask for this render frame
};

// FastLED 3.10.10 DynamicsAnalyzer writes slot 86 of its 86-element
// history on the first wrap. Keep the loudness trend locally until fixed.
class AudioTrend {
 public:
  float update(float rms);
 private:
  static constexpr int capacity = 86;
  float history[capacity]{};
  int next = 0, count = 0;
  float trend = 0.f;
};

// Stateful 40 Hz Butterworth filter for the analysis copy of signed I2S slots.
class MicHighPass {
 public:
  void process(int32_t* words, unsigned count);
  void reset() { bandState = lowState = 0.f; }

 private:
  float bandState = 0.f;
  float lowState = 0.f;
};

struct RawAudioStats {
  float rms = 0;                   // Raw AC RMS in signed 24-bit microphone units
  float peakAbs = 0;               // Max absolute AC sample in signed 24-bit units
};

struct PreparedPcm {
  float rms = 0;                   // Raw AC RMS in signed 24-bit microphone units
  bool silent = true;              // True when count == 0 or rms <= floor
};

struct AutoGainResult {
  float floor = 80.f;              // Effective noise floor RMS gate
  float reference = 1500.f;        // Effective music reference RMS
  bool silent = true;              // Hysteresis-gated silence flag
  bool autoActive = true;          // True when automatic tracking is active
};

struct TempoSpectrumResult {
  float prevHalfBands[FFT_BANDS] = {};
  float curBands[FFT_BANDS] = {};
  float bandMod = 0.f;
  bool attack = false;
  float dominantFreqHz = 0.f;
  bool valid = false;
};

// Measure DC-removed AC RMS and peak absolute sample of signed left-aligned 24-bit I2S words.
RawAudioStats measureRawAudioStats(const int32_t* words, unsigned count);

// DC-remove, noise-floor gate, and scale signed left-aligned 24-bit I2S words
// into int16 PCM with headroom for FastLED's audio::Processor.
PreparedPcm prepareDetectorSamples(const int32_t* words, int16_t* out,
                                   unsigned count, float floor, float reference);

// Fold double-time / half-time BPM harmonics into the natural musical range [60, 160].
float normalizeTempoBpm(float bpm);

// Unconditional 50%-overlapped Hann 1024-point FFT analyzer fed directly from
// DC-removed raw signed 24-bit I2S samples (zero AGC/gate distortion, zero
// empty log bands across 65..6400 Hz).
class TempoSpectrumAnalyzer {
 public:
  TempoSpectrumAnalyzer();
  void reset();
  TempoSpectrumResult analyze(const int32_t* words, unsigned count, float dtSeconds);

 private:
  void initTables();
  void extractOne(const float* firstHalf, const float* secondHalf,
                  float* outBands, float* outDomHz);

  float curSamples[SAMPLES] = {};
  float prevHalf[SAMPLES / 2] = {};
  float re[SAMPLES] = {};
  float im[SAMPLES] = {};
  float hann[SAMPLES] = {};
  uint8_t lut[SAMPLES / 2 + 1] = {};
  int kStart = 1;
  int kEnd = SAMPLES / 2 + 1;
  float invBandScale[FFT_BANDS] = {};
  float bandFast[FFT_BANDS] = {};
  float bandSlow[FFT_BANDS] = {};
  float bandModEma = 0.f;
  bool tablesReady = false;
  bool havePrevHalf = false;
  bool haveBands = false;
};

// Adaptive noise-floor & program-loudness reference tracker.
// Uses minimum-statistics + spectral/envelope modulation gating so steady room noise
// (AC/fan) is learned without creeping up during continuous brickwall-mastered music,
// while fast-attack / music-only-release reference tracking prevents int16 clipping.
class AudioAutoGain {
 public:
  AutoGainResult update(float rms, float peakAbs, float dtSeconds,
                        bool enabled, float manualFloor, float manualRef,
                        bool musicActive = false);
  bool calibrating() const { return !initialized || (warmupSec < 0.32f && !gateOpen); }
  void reset();

 private:
  static constexpr int kSubWindows = 4;  // 4 x 1.5s = 6.0s sliding window

  bool initialized = false;
  bool gateOpen = false;
  float warmupSec = 0.f;
  float floorEst = 50.f;
  float refEst = 1500.f;
  float envRms = 50.f;

  float subMin[kSubWindows] = {};
  float subMax[kSubWindows] = {};
  int subFilled = 0;
  int subIdx = 0;
  float curSubMin = 0.f;
  float curSubMax = 0.f;
  float subElapsed = 0.f;
};

// A microphone can briefly go below the room floor in the valley before a kick.
constexpr float kBeatHoldSeconds = 0.18f;

struct TempoUpdateResult {
  bool beatTick = false;
  bool downbeatTick = false;
};

// Smooths overall level/RMS, tracks peak holds, silence duration, and runs a
// genre-agnostic Raw-FFT SuperFlux + 8.2s Hybrid Fourier-Autocorrelation
// 1-BPM Tempogram with leaky belief hysteresis and a monotonic circular-vector PLL.
class AudioFrameTracker {
 public:
  void update(AudioFrame& frame, float rawRms, float eqVolume, bool silent,
              float smoothing, float dtSeconds);
  TempoUpdateResult updateTempo(AudioFrame& frame, bool beatOrKickHit,
                                bool silent, float dtSeconds,
                                const float* rawBands = nullptr,
                                const float* prevHalfBands = nullptr);
  void tapTempo(uint32_t nowMs);
  void scaleTempo(float factor);
  void setTempoLocked(bool locked);
  bool isTempoLocked() const { return tempoLocked; }
  void decayIdle(AudioFrame& frame, float rawRms, float dtSeconds);
  void reset();

 private:
  static constexpr int kNoveltyLen = 256;   // ~8.2 seconds at 31.25 Hz (32ms hops)
  static constexpr int kMinBpm = 60;
  static constexpr int kMaxBpm = 160;
  static constexpr int kTempoBins = kMaxBpm - kMinBpm + 1;  // 101 exact 1-BPM bins
  static constexpr int kMaxAcfLag = 98;     // Covers 3x lag at 60 BPM (~19 BPM)

  float interpAcf(float lag) const;
  void stepSpectralFlux(const float* bands, float stepDt,
                        float& outFlux, float& outBassFlux);
  void runTempogramStep(float hopRate, float dt);
  void finishTempogramScan(float dtScan);

  float levelHold = 0;
  float bandHold[FFT_BANDS] = {};

  // Raw-FFT SuperFlux onset state (decoupled from visual EQ smoothing)
  bool fluxReady = false;
  float bassCoherence = 1.f;
  float bassWeight = 1.f;
  float rawScale = 1.f;
  float bandScale[FFT_BANDS] = {};
  float prevLog[FFT_BANDS] = {};
  float prevLog2[FFT_BANDS] = {};
  float novelty[kNoveltyLen] = {};
  int noveltyHead = 0;
  int noveltyCount = 0;
  float noveltyMean = 0;
  float prevNovelty = 0;

  // 1-BPM Hybrid Fourier-Autocorrelation Tempogram + leaky belief histogram
  float acfBuf[kMaxAcfLag + 1] = {};
  float scanFourier[kTempoBins] = {};
  float scanFourier2[kTempoBins] = {};
  float scanHybrid[kTempoBins] = {};
  float tempoBelief[kTempoBins] = {};
  int scanPhase = 0;
  float avgHopDt = 0.032f;
  float scanHopRate = 31.25f;
  float smoothBpm = 0;
  float tempoConfidence = 0;
  float lastPeakRatio = 0;
  float lastAcf = 0;
  float lastFourier = 0;

  // Manual Tap Tempo / Lock controls
  bool tempoLocked = false;
  uint32_t tapTimes[6] = {};
  int tapCount = 0;
  uint8_t tapBeat = 1;
  bool tapBeatPending = false;
  bool tapDownbeatPending = false;

  // Observe the strongest low-band attack around each beat. Commit a new
  // bar origin only at a beat boundary, never halfway through a sweep.
  void resetMeter();
  void trackMeter(const float* bands, float phase);
  void publishClock(AudioFrame& frame, TempoUpdateResult& result, bool wrapped, bool silent);
  float accents[4] = {};
  int lastSlot = -1;
  int candidate = -1;
  int repeats = 0;
  int origin = 0;
  int pendingOrigin = 0;
  bool aligned = false;
  bool tapped = false;
  bool tracking = false;
  bool heardSignal = false;

  // Circular-vector PLL beat clock
  float clockPhase = 0;
  bool followEighths = false;
  float phaseCos = 0;
  float phaseSin = 0;
  uint8_t clockBeat = 1;
};
