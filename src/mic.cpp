#include "mic.h"
#include "audioLab.h"
#include "webSockets.h"
#include <driver/i2s.h>

namespace {
AudioAnalysis analysis;
AudioFrame published;
portMUX_TYPE audioLock = portMUX_INITIALIZER_UNLOCKED;
bool ready = false;
}

AudioFrame latestAudio() {
  portENTER_CRITICAL(&audioLock);
  AudioFrame snapshot = published;
  portEXIT_CRITICAL(&audioLock);
  return snapshot;
}

void captureAudio() {
  if (!ready) {
    delay(10);
    return;
  }
  static int32_t words[SAMPLES];
  size_t bytes = 0;
  esp_err_t err = i2s_read(I2S_NUM_0, words, sizeof(words), &bytes, pdMS_TO_TICKS(45));
  const int selected = RuntimeSettings::frame().mode;
  const auto settings = RuntimeSettings::audio();
  bool chartOpen = ws_chart.count() > 0;
  const unsigned count = err == ESP_OK ? bytes / sizeof(words[0]) : 0;
  if (labEngine.load()) feedAudioLab(words, count);
  const AudioFrame& frame = analysis.update(words, count,
      selected == 19 || selected == 20 || selected == 22 || selected == 29 || selected == 39 || EffectModes::audioLab(selected) || chartOpen, settings.minimum, settings.maximum, settings.smoothing);
  portENTER_CRITICAL(&audioLock);
  published = frame;
  portEXIT_CRITICAL(&audioLock);

  static uint32_t lastReport = 0;
  if (millis() - lastReport >= 250) {
    lastReport = millis();
    if (ws_control.count()) sendMessageToClients("{\"type\":\"Mic RMS\",\"value\":" + String(frame.rms) + "}");
    if (chartOpen) {
      JsonDocument report;
      report["rms"] = frame.rms;
      JsonArray levels = report["bands"].to<JsonArray>();
      for (float level : frame.bands) levels.add(lroundf(level * 100));
      String message;
      serializeJson(report, message);
      ws_chart.textAll(message);
    }
  }
}

void setupI2S() {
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
  Serial.printf("Microphone: %s\n", esp_err_to_name(err));
}
