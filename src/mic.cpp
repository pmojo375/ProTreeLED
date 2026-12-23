#include "mic.h"
#include "stage.h"
#include "audioRecorder.h"
#include "effectModes.h"
#include "ledFunctions.h"
#include <atomic>
#include <driver/i2s.h>
#include <esp_timer.h>
#include <math.h>
#include "fl/audio/audio_processor.h"
#include "fl/audio/detector/equalizer.h"
#include "fl/audio/input.h"

namespace {
fl::shared_ptr<fl::audio::Processor> processor;
TempoSpectrumAnalyzer tempoSpectrum;
AudioFrameTracker tracker;
AudioAutoGain autoGain;
MicHighPass highPass;
AudioTrend trend;
QueueHandle_t i2sEvents = nullptr;
AudioFrame workFrame;
AudioFrame published;
portMUX_TYPE audioLock = portMUX_INITIALIZER_UNLOCKED;
uint16_t latchedHits{0};
uint16_t uiHits{0};
uint16_t monitorHits{0};
std::atomic<uint32_t> lastChartPollMs{0};
std::atomic<uint32_t> pendingTapMs{0};
std::atomic<int> pendingScale{0};       // -1 = half, +1 = double
std::atomic<int> pendingLockState{-1};  // -1 = none, 0 = unlock, 1 = lock
uint64_t lastCaptureUs = 0;
float avgLoopDt = float(SAMPLES) / float(SAMPLE_RATE);
float avgCpuMs = 0.f;
uint16_t hopHits = 0;
float latestDropImpact = 0.f;
float latestTransient = 0.f;
bool latestVocalActive = false;
float appliedSmoothing = -1.f;
bool ready = false;

void recordHit(uint16_t bit) {
  hopHits |= bit;
}

void configureEqualizer(float smoothing) {
  if (!processor) return;
  fl::audio::detector::EqualizerConfig cfg;
  // At 32 kHz / 1024 samples (31.25 Hz per FFT bin), 65..6400 Hz covers bass
  // kicks through crisp treble with every log band populated (no empty Band 1 gap).
  cfg.minFreq = 65.f;
  cfg.maxFreq = 6400.f;
  cfg.normAttack = 0.002f;
  cfg.normDecay = 3.0f;
  cfg.outputAttack = 0.020f;
  cfg.outputDecay = 0.04f + 0.48f * fminf(1.f, fmaxf(0.f, smoothing));
  cfg.silenceThreshold = 10.f;
  cfg.scalingMode = fl::audio::detector::FFTScalingMode::SquareRoot;
  processor->configureEqualizer(cfg);
  appliedSmoothing = smoothing;
}

void setupFastLedProcessor() {
  processor = fl::make_shared<fl::audio::Processor>();
  if (!processor) return;
  processor->setSampleRate(SAMPLE_RATE);
  // prepareDetectorSamples already removes DC and applies the calibrated room
  // noise-floor gate with 18 dB of headroom, avoiding the default ±10000 spike
  // rejector clipping real music transients.
  processor->setSignalConditioningEnabled(false);
  processor->setNoiseFloorTrackingEnabled(true);
  processor->setMicProfile(fl::audio::MicProfile::INMP441);
  configureEqualizer(RuntimeSettings::audio().smoothing);

  processor->onBeat([]() { recordHit(AudioHitBeat); });
  // Tempo and 1-2-3-4 measure downbeat tracking are handled by AudioFrameTracker's
  // 50%-overlap Hann SuperFlux + 8.2s Hybrid Tempogram & circular-vector PLL beat clock.
  processor->onBackbeat([](fl::u8, float, float) { recordHit(AudioHitBackbeat); });
  processor->onKick([]() { recordHit(AudioHitKick); });
  processor->onSnare([]() { recordHit(AudioHitSnare); });
  processor->onHiHat([]() { recordHit(AudioHitHiHat); });
  processor->onTom([]() { recordHit(AudioHitTom); });
  processor->onVibeBassSpike([]() { recordHit(AudioHitBassSpike); });
  processor->onVibeMidSpike([]() { recordHit(AudioHitMidSpike); });
  processor->onVibeTrebSpike([]() { recordHit(AudioHitTrebSpike); });
  processor->onAttack([](float strength) {
    latestTransient = fmaxf(latestTransient, strength);
    recordHit(AudioHitTransient);
  });
  processor->onVocal([](fl::u8 active) { latestVocalActive = active != 0; });
  processor->onValenceArousal([](float, float) {});
  processor->onDropImpact([](float impact) {
    latestDropImpact = impact;
    recordHit(AudioHitDrop);
  });
  // Activate BuildupDetector so getBuildupProgress() tracks rising tension.
  processor->onBuildupStart([]() {});
  // Re-propagate 32 kHz after all detectors are registered so none retain 44.1 kHz defaults.
  processor->setSampleRate(SAMPLE_RATE);
}

void applyPendingTempoCommands() {
  const uint32_t tapMs = pendingTapMs.exchange(0);
  if (tapMs != 0) tracker.tapTempo(tapMs);
  const int scale = pendingScale.exchange(0);
  if (scale < 0) tracker.scaleTempo(0.5f);
  else if (scale > 0) tracker.scaleTempo(2.f);
  const int lockReq = pendingLockState.exchange(-1);
  if (lockReq >= 0) tracker.setTempoLocked(lockReq != 0);
}
} // namespace

AudioFrame latestAudio() {
  portENTER_CRITICAL(&audioLock);
  AudioFrame snapshot = published;
  snapshot.hits = latchedHits;
  latchedHits = 0;
  portEXIT_CRITICAL(&audioLock);
  return snapshot;
}

AudioFrame latestTelemetry() {
  portENTER_CRITICAL(&audioLock);
  AudioFrame snapshot = published;
  snapshot.hits = uiHits;
  uiHits = 0;
  portEXIT_CRITICAL(&audioLock);
  return snapshot;
}

AudioFrame latestAudioMonitor() {
  portENTER_CRITICAL(&audioLock);
  AudioFrame snapshot = published;
  snapshot.hits = monitorHits;
  monitorHits = 0;
  portEXIT_CRITICAL(&audioLock);
  return snapshot;
}

void noteChartPoll() {
  const uint32_t now = millis();
  lastChartPollMs.store(now ? now : 1);
}

void requestTapTempo() {
  const uint32_t now = millis();
  pendingTapMs.store(now ? now : 1);
}

void requestScaleTempo(bool doubleTempo) {
  pendingScale.store(doubleTempo ? 1 : -1);
}

void requestTempoLock(bool locked) {
  pendingLockState.store(locked ? 1 : 0);
}

void captureAudio() {
  if (!ready) {
    recordMicBlock(nullptr, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    return;
  }
  applyPendingTempoCommands();
  static int32_t words[SAMPLES];
  static fl::i16 pcm[SAMPLES];
  size_t bytes = 0;
  esp_err_t err = i2s_read(I2S_NUM_0, words, sizeof(words), &bytes, pdMS_TO_TICKS(45));
  unsigned count = err == ESP_OK ? bytes / sizeof(words[0]) : 0;
  if (count > SAMPLES) count = SAMPLES;
  if (err != ESP_OK || count == 0) {
    // Guarantee Core 0 IDLE task always runs even if I2S encounters an error.
    vTaskDelay(pdMS_TO_TICKS(5));
  }

  // Measure real wall-clock elapsed time so tapped/locked BPM stays crystal-accurate
  // and never drifts if Wi-Fi or OS scheduling slightly delays a hop.
  const uint64_t nowUs = uint64_t(esp_timer_get_time());
  const uint64_t procStartUs = nowUs;
  // Preserve the raw signal. Never splice across a reported DMA gap.
  i2s_event_t event;
  bool gap = false;
  while (i2sEvents && xQueueReceive(i2sEvents, &event, 0) == pdTRUE) {
    if (event.type == I2S_EVENT_RX_Q_OVF || event.type == I2S_EVENT_DMA_ERROR) gap = true;
  }
  recordMicBlock(words, gap ? 0 : count);

  // Leave recordings and live monitoring untouched. Remove sub-bass before
  // measuring the room, scaling the detector samples or extracting tempo.
  if (gap || count != SAMPLES) {
    highPass.reset();
    tempoSpectrum.reset();
  }
  highPass.process(words, count);

  const float nominalDt = count > 0 ? float(count) / float(SAMPLE_RATE)
                                    : float(SAMPLES) / float(SAMPLE_RATE);
  float dtSeconds = nominalDt;
  if (lastCaptureUs != 0 && nowUs > lastCaptureUs) {
    dtSeconds = float(nowUs - lastCaptureUs) * 1e-6f;
    if (dtSeconds < 0.008f) dtSeconds = 0.008f;
    if (dtSeconds > 0.12f) dtSeconds = 0.12f;
    avgLoopDt += (dtSeconds - avgLoopDt) * 0.08f;
  }
  lastCaptureUs = nowUs;

  const int selected = RuntimeSettings::frame().mode;
  const auto settings = RuntimeSettings::audio();
  const uint32_t chartStamp = lastChartPollMs.load();
  const bool chartOpen = chartStamp != 0 && uint32_t(millis() - chartStamp) < 2500;
  const bool needEngine = EffectModes::usesAudio(selected) || Stage::needsAudio() || autoBrightnessEnabled || chartOpen;

  const RawAudioStats rawStats = measureRawAudioStats(words, count);
  TempoSpectrumResult spec;
  const bool calibrating = settings.autoGain && autoGain.calibrating();
  if ((needEngine || (calibrating && rawStats.rms > 0.f)) && count == SAMPLES) {
    spec = tempoSpectrum.analyze(words, count, dtSeconds);
  }
  bool musicActive = spec.valid && (spec.bandMod > 0.14f || workFrame.beatConfidence > 0.15f);
  if (calibrating && spec.valid) {
    // Protect quiet music already playing at boot. Rumble has little energy
    // in the upper half of the log-spaced bands compared with the lower half.
    float lower = 0.f, upper = 0.f;
    for (int b = 0; b < FFT_BANDS / 2; ++b) {
      lower += spec.curBands[b];
      upper += spec.curBands[b + FFT_BANDS / 2];
    }
    if (upper > lower * 0.35f) musicActive = true;
  }
  const AutoGainResult ag = autoGain.update(
      rawStats.rms, rawStats.peakAbs, dtSeconds,
      settings.autoGain, settings.minimum, settings.maximum, musicActive);
  const float pcmFloor = ag.autoActive
                             ? (ag.silent ? ag.floor * 1.16f : ag.floor * 0.90f)
                             : ag.floor;
  const PreparedPcm prepared = prepareDetectorSamples(
      words, pcm, count, pcmFloor, ag.reference);
  workFrame.activeFloor = ag.floor;
  workFrame.activeReference = ag.reference;
  workFrame.autoGainActive = ag.autoActive;

  if (needEngine && processor && count == SAMPLES) {
    if (fabsf(settings.smoothing - appliedSmoothing) > 0.005f) {
      configureEqualizer(settings.smoothing);
    }
    hopHits = 0;
    fl::audio::Sample sample(fl::span<const fl::i16>(pcm, SAMPLES), millis());
    processor->update(sample);
    const float dynamicTrend = trend.update(sample.rms());
    const bool silent = ag.silent || prepared.silent || processor->getEqIsSilence();
    for (int b = 0; b < FFT_BANDS; ++b) {
      float v = processor->getEqBin(b);
      if (silent && v < 0.002f) v = 0.f;
      workFrame.bands[b] = v;
    }
    workFrame.bass = processor->getEqBass();
    workFrame.mid = processor->getEqMid();
    workFrame.treble = processor->getEqTreble();
    if (silent && workFrame.bass < 0.002f) workFrame.bass = 0.f;
    if (silent && workFrame.mid < 0.002f) workFrame.mid = 0.f;
    if (silent && workFrame.treble < 0.002f) workFrame.treble = 0.f;
    workFrame.vibeBass = processor->getVibeBass();
    workFrame.vibeMid = processor->getVibeMid();
    workFrame.vibeTreble = processor->getVibeTreb();
    workFrame.dominantFreqHz = silent
                                   ? 0.f
                                   : ((spec.valid && spec.dominantFreqHz > 0.f)
                                          ? spec.dominantFreqHz
                                          : processor->getEqDominantFreqHz());
    workFrame.buildupProgress = silent ? 0.f : processor->getBuildupProgress();
    workFrame.dropImpact = silent ? 0.f : latestDropImpact;
    latestDropImpact *= 0.90f;
    workFrame.vocalConfidence = silent ? 0.f : processor->getVocalConfidence();
    workFrame.vocalActive = !silent && latestVocalActive;
    workFrame.dynamicTrend = silent ? 0.f : dynamicTrend;
    workFrame.transientStrength = silent ? 0.f : fmaxf(latestTransient, processor->getTransientStrength());
    latestTransient *= 0.78f;
    workFrame.moodArousal = silent ? 0.f : processor->getMoodArousal();
    workFrame.moodValence = silent ? 0.f : processor->getMoodValence();
    if (!silent && spec.attack) recordHit(AudioHitSpectralRise);
    workFrame.silent = silent;
    if (silent) {
      hopHits = 0;
      latestVocalActive = false;
    }
    tracker.update(workFrame, rawStats.rms, processor->getEqVolume(),
                   silent, settings.smoothing, dtSeconds);
    const TempoUpdateResult tempo = tracker.updateTempo(
        workFrame, (hopHits & (AudioHitBeat | AudioHitKick)) != 0,
        silent, dtSeconds,
        spec.valid ? spec.curBands : nullptr,
        spec.valid ? spec.prevHalfBands : nullptr);
    if (workFrame.clockActive || !silent) {
      if (tempo.beatTick) recordHit(AudioHitBeatClock);
      if (tempo.downbeatTick) recordHit(AudioHitDownbeat);
    }
  } else {
    if (!needEngine) tempoSpectrum.reset();
    hopHits = 0;
    latestDropImpact = 0.f;
    latestTransient = 0.f;
    latestVocalActive = false;
    tracker.decayIdle(workFrame, rawStats.rms, dtSeconds);
  }

  const float cpuMs = float(uint64_t(esp_timer_get_time()) - procStartUs) * 0.001f;
  avgCpuMs += (cpuMs - avgCpuMs) * 0.10f;
  workFrame.audioHopHz = 1.f / fmaxf(0.004f, avgLoopDt);
  workFrame.audioCpuMs = avgCpuMs;

  portENTER_CRITICAL(&audioLock);
  // Consumers must see the same beat number/phase as the hit, even if
  // rendering interleaves with capture. Preserve short-gap ticks until read.
  if (workFrame.silent && !workFrame.clockActive) {
    // A short attack may end between LED frames at low FPS. Give it
    // one render opportunity without carrying old hits through a rest.
    latchedHits &= workFrame.silenceSeconds <= 0.10f ? AudioHitSpectralRise : 0;
    uiHits = monitorHits = 0;
  }
  latchedHits |= hopHits;
  uiHits |= hopHits;
  monitorHits |= hopHits;
  published = workFrame;
  portEXIT_CRITICAL(&audioLock);
}

void setupI2S() {
  setupFastLedProcessor();
  i2s_config_t config = {};
  config.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
  config.sample_rate = SAMPLE_RATE;
  config.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;
  config.channel_format = I2S_CHANNEL_FMT_ONLY_RIGHT;
  config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  config.dma_buf_count = 8;
  config.dma_buf_len = SAMPLES / 2;  // 16 ms per DMA buffer

  i2s_pin_config_t pins = {};
  pins.mck_io_num = I2S_PIN_NO_CHANGE;
  pins.bck_io_num = 14;
  pins.ws_io_num = 15;
  pins.data_out_num = I2S_PIN_NO_CHANGE;
  pins.data_in_num = 34;
  esp_err_t err = i2s_driver_install(I2S_NUM_0, &config, 16, &i2sEvents);
  if (err == ESP_OK) err = i2s_set_pin(I2S_NUM_0, &pins);
  if (err == ESP_OK) err = i2s_set_clk(I2S_NUM_0, SAMPLE_RATE, I2S_BITS_PER_SAMPLE_32BIT, I2S_CHANNEL_MONO);
  ready = err == ESP_OK;
  Serial.printf("Microphone: %s (FastLED audio engine: %s)\n",
                esp_err_to_name(err), processor ? "ready" : "failed");
}
