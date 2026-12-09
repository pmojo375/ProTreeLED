#include "mic.h"
#include "effectModes.h"
#include "ledFunctions.h"
#include "webSockets.h"
#include <atomic>
#include <driver/i2s.h>
#include <math.h>
#include <string.h>
#include "fl/audio/audio_processor.h"
#include "fl/audio/detector/equalizer.h"
#include "fl/audio/input.h"

namespace {
fl::shared_ptr<fl::audio::Processor> processor;
AudioFrameTracker tracker;
AudioFrame workFrame;
AudioFrame published;
portMUX_TYPE audioLock = portMUX_INITIALIZER_UNLOCKED;
std::atomic<uint16_t> latchedHits{0};
uint16_t telemetryHits = 0;
uint16_t hopHits = 0;
int32_t ringWindow[SAMPLES] = {};
float latestDropImpact = 0.f;
float latestTransient = 0.f;
bool latestVocalActive = false;
float appliedSmoothing = -1.f;
bool ready = false;

void recordHit(uint16_t bit) {
  latchedHits.fetch_or(bit);
  telemetryHits |= bit;
  hopHits |= bit;
}

void configureEqualizer(float smoothing) {
  if (!processor) return;
  fl::audio::detector::EqualizerConfig cfg;
  // At 16 kHz / 512 samples (31.25 Hz per FFT bin), 55..6400 Hz covers sub-bass
  // kicks through crisp treble well below the 8 kHz Nyquist limit.
  cfg.minFreq = 55.f;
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
  // Register TempoAnalyzer (multi-onset hypothesis histogram + median filter)
  // rather than Beat::getBPM(), which tracks raw 250ms+ inter-onset gaps (~200 BPM).
  processor->onTempo([](float) {});
  processor->onDownbeat([]() { recordHit(AudioHitDownbeat); });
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
  processor->onDynamicTrend([](float) {});
  processor->onValenceArousal([](float, float) {});
  processor->onDropImpact([](float impact) {
    latestDropImpact = impact;
    recordHit(AudioHitDrop);
  });
  // Activate BuildupDetector so getBuildupProgress() tracks rising tension.
  processor->onBuildupStart([]() {});
}
} // namespace

AudioFrame latestAudio() {
  portENTER_CRITICAL(&audioLock);
  AudioFrame snapshot = published;
  portEXIT_CRITICAL(&audioLock);
  snapshot.hits = latchedHits.exchange(0);
  return snapshot;
}

void captureAudio() {
  if (!ready) {
    delay(10);
    return;
  }
  static int32_t hop[HOP_SAMPLES];
  static fl::i16 pcm[SAMPLES];
  size_t bytes = 0;
  esp_err_t err = i2s_read(I2S_NUM_0, hop, sizeof(hop), &bytes, pdMS_TO_TICKS(30));
  unsigned count = err == ESP_OK ? bytes / sizeof(hop[0]) : 0;
  if (count > HOP_SAMPLES) count = HOP_SAMPLES;
  if (count > 0) {
    memmove(ringWindow, ringWindow + count, (SAMPLES - count) * sizeof(ringWindow[0]));
    memcpy(ringWindow + (SAMPLES - count), hop, count * sizeof(ringWindow[0]));
  }
  const float dtSeconds = count > 0 ? float(count) / float(SAMPLE_RATE)
                                    : float(HOP_SAMPLES) / float(SAMPLE_RATE);

  const int selected = RuntimeSettings::frame().mode;
  const auto settings = RuntimeSettings::audio();
  const bool chartOpen = ws_chart.count() > 0;
  const bool needEngine = EffectModes::usesAudio(selected) || autoBrightnessEnabled || chartOpen;
  const PreparedPcm prepared = prepareDetectorSamples(
      ringWindow, pcm, SAMPLES, settings.minimum, settings.maximum);

  if (needEngine && processor) {
    if (fabsf(settings.smoothing - appliedSmoothing) > 0.005f) {
      configureEqualizer(settings.smoothing);
    }
    hopHits = 0;
    processor->update(fl::audio::Sample(fl::span<const fl::i16>(pcm, SAMPLES), millis()));
    const bool silent = prepared.silent || processor->getEqIsSilence();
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
    workFrame.dominantFreqHz = silent ? 0.f : processor->getEqDominantFreqHz();
    workFrame.buildupProgress = silent ? 0.f : processor->getBuildupProgress();
    workFrame.dropImpact = silent ? 0.f : latestDropImpact;
    latestDropImpact *= 0.92f;
    workFrame.vocalConfidence = silent ? 0.f : processor->getVocalConfidence();
    workFrame.vocalActive = !silent && latestVocalActive;
    workFrame.dynamicTrend = silent ? 0.f : processor->getDynamicTrend();
    workFrame.transientStrength = silent ? 0.f : fmaxf(latestTransient, processor->getTransientStrength());
    latestTransient *= 0.80f;
    workFrame.moodArousal = silent ? 0.f : processor->getMoodArousal();
    workFrame.moodValence = silent ? 0.f : processor->getMoodValence();
    workFrame.silent = silent;
    if (silent) {
      latchedHits.store(0);
      telemetryHits = 0;
      hopHits = 0;
      latestVocalActive = false;
    }
    tracker.update(workFrame, prepared.rms, processor->getEqVolume(),
                   silent, settings.smoothing, dtSeconds);
    tracker.updateTempo(
        workFrame, processor->getTempoBPM(), processor->getTempoConfidence(),
        (hopHits & (AudioHitBeat | AudioHitKick)) != 0,
        (hopHits & AudioHitDownbeat) != 0, silent, dtSeconds);
  } else {
    latchedHits.store(0);
    telemetryHits = 0;
    hopHits = 0;
    latestDropImpact = 0.f;
    latestTransient = 0.f;
    latestVocalActive = false;
    tracker.decayIdle(workFrame, prepared.rms, dtSeconds);
  }

  portENTER_CRITICAL(&audioLock);
  published = workFrame;
  portEXIT_CRITICAL(&audioLock);

  const uint32_t nowMs = millis();
  static uint32_t lastTelemetry = 0;
  if (ws_control.count() && EffectModes::usesAudio(selected) && nowMs - lastTelemetry >= 120) {
    lastTelemetry = nowMs;
    JsonDocument doc;
    doc["type"] = "Audio Telemetry";
    doc["rms"] = lroundf(workFrame.rms);
    doc["bpm"] = lroundf(workFrame.bpm);
    doc["beat"] = workFrame.beatNumber;
    doc["conf"] = lroundf(workFrame.beatConfidence * 100.f);
    doc["bass"] = lroundf(workFrame.bass * 100.f);
    doc["mid"] = lroundf(workFrame.mid * 100.f);
    doc["treble"] = lroundf(workFrame.treble * 100.f);
    doc["buildup"] = lroundf(workFrame.buildupProgress * 100.f);
    doc["vocal"] = lroundf(workFrame.vocalConfidence * 100.f);
    doc["vocalOn"] = workFrame.vocalActive;
    doc["trend"] = lroundf(workFrame.dynamicTrend * 100.f);
    doc["arousal"] = lroundf(workFrame.moodArousal * 100.f);
    doc["valence"] = lroundf(workFrame.moodValence * 100.f);
    doc["hits"] = telemetryHits;
    doc["silent"] = workFrame.silent;
    telemetryHits = 0;
    String message;
    serializeJson(doc, message);
    sendMessageToClients(message);
  }

  static uint32_t lastReport = 0;
  if (nowMs - lastReport >= 250) {
    lastReport = nowMs;
    if (ws_control.count()) {
      sendMessageToClients("{\"type\":\"Mic RMS\",\"value\":" + String(workFrame.rms) + "}");
    }
    if (chartOpen) {
      JsonDocument report;
      report["rms"] = workFrame.rms;
      JsonArray levels = report["bands"].to<JsonArray>();
      for (float level : workFrame.bands) levels.add(lroundf(level * 100));
      String message;
      serializeJson(report, message);
      ws_chart.textAll(message);
    }
  }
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
  config.dma_buf_count = 4;
  config.dma_buf_len = 256;

  i2s_pin_config_t pins = {};
  pins.mck_io_num = I2S_PIN_NO_CHANGE;
  pins.bck_io_num = 14;
  pins.ws_io_num = 15;
  pins.data_out_num = I2S_PIN_NO_CHANGE;
  pins.data_in_num = 34;
  esp_err_t err = i2s_driver_install(I2S_NUM_0, &config, 0, nullptr);
  if (err == ESP_OK) err = i2s_set_pin(I2S_NUM_0, &pins);
  if (err == ESP_OK) err = i2s_set_clk(I2S_NUM_0, SAMPLE_RATE, I2S_BITS_PER_SAMPLE_32BIT, I2S_CHANNEL_MONO);
  ready = err == ESP_OK;
  Serial.printf("Microphone: %s (FastLED audio engine: %s)\n",
                esp_err_to_name(err), processor ? "ready" : "failed");
}
