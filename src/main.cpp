#include "luaController.h"
#include "frameMetrics.h"
#include "spatialMap.h"
#include "audioLab.h"
#include "audioRecorder.h"
#include "ringCalibration.h"
#include <esp_system.h>
#include <math.h>
#include <Arduino.h>
#include <wifi_config.h>
#include <ArduinoOTA.h>
#include <FastLED.h>
#include <OTEUpdater.h>
#include <WiFi.h>
#include <ledFunctions.h>
#include <mic.h>
#include <time.h>
#include <webSockets.h>
// include rtos
#include <freertos/FreeRTOS.h>

TaskHandle_t ledTaskHandle;

// Give loopTask (FastLED audio engine + OTA) a 16 KB stack instead of the 8 KB default.
size_t getArduinoLoopTaskStackSize(void) { return 16384; }

const char* bootResetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "Power-On";
    case ESP_RST_SW:       return "Software";
    case ESP_RST_PANIC:    return "Panic";
    case ESP_RST_INT_WDT:  return "Interrupt WDT";
    case ESP_RST_TASK_WDT: return "Task WDT";
    case ESP_RST_WDT:      return "Watchdog";
    case ESP_RST_BROWNOUT: return "Brownout";
    case ESP_RST_DEEPSLEEP:return "Deep Sleep";
    case ESP_RST_EXT:      return "Reset Pin";
    default:               return "Unknown";
  }
}

uint32_t ledTaskStackFree() {
  return ledTaskHandle ? uint32_t(uxTaskGetStackHighWaterMark(ledTaskHandle)) : 0;
}

// LED rendering runs on the application core.
void ledControlTask(void *parameter) {
  uint32_t lastFrame = millis();
  uint32_t interval = 0;
  int previousMode = -1;
  for (;;) {
    if (showScanLed()) { vTaskDelay(1); continue; }
    uint32_t now = millis();
    uint32_t elapsed = now - lastFrame;
    if (elapsed < interval) {
      vTaskDelay(1);
      continue;
    }
    lastFrame = now;
    const auto settings = RuntimeSettings::frame();
    const int selected = settings.mode;
    interval = 1000 / (settings.fps + random16(settings.fpsVariability));
    if (EffectModes::needsRingMap(selected)) prepareRingMap();
    const AudioFrame audio = latestAudio();
    FastLED.setBrightness(calculateAutoBrightness(settings.brightness, audio.smoothRms));

    if (previewCalibration()) {
      FastLED.setBrightness(settings.brightness);
      FastLED.show();
      vTaskDelay(1);
      continue;
    }
    uint32_t renderStart = micros();
    const bool entering = previousMode != selected;
    refreshRenderMap();
    if (LuaEffects::render(elapsed, audio)) {
      previousMode = -1;  // Re-enter the native effect when Lua stops.
    } else {
      renderEffect(selected, audio, elapsed, entering);
      previousMode = selected;
    }
    if (captureEffectPreview(FastLED.getBrightness(), millis())) FastLED.setBrightness(0);
    const uint32_t showStart = micros();
    FastLED.show();
    const uint32_t finished = micros();
    FrameMetrics::record(showStart - renderStart, finished - showStart, elapsed, interval);
    if (EffectModes::spatial(selected)) recordSpatialFrame(finished - renderStart);
    vTaskDelay(1);
  }
}

void setup() {
  // put your setup code here, to run once:
  Serial.begin(115200);

  // Delay the start of the program to allow the serial monitor to connect
  delay(1000);
  Serial.printf("Boot reset reason: %s\n", bootResetReason());

  FastLED.addLeds<LED_TYPE, DATA_PIN, COLOR_ORDER>(leds, NUM_LEDS)
      .setCorrection(TypicalLEDStrip);

  // Connect to Wi-Fi
  Serial.print("Connecting to Wi-Fi");
  setupWiFi(TREE_WIFI_SSID, TREE_WIFI_PASSWORD);
  Serial.println("setup: wifi done");
  Serial.flush();

  // Bring OTA up before heavier init so a later crash is recoverable.
  setupOTA("esp32-ota");
  Serial.println("setup: ota ready");
  Serial.flush();

  setupWebSockets();
  Serial.println("setup: websockets done");
  Serial.flush();

  chooseNextColorPalette(gTargetPalette);

  RuntimeSettings::loadAudioSettings();
  loadAudioLabSettings();
  setupI2S();
  Serial.println("setup: audio done");
  Serial.flush();

  // Initialize time
  configTime(-18000, 3600, "pool.ntp.org");

  // Keep LED rendering on Core 1 and run audio capture on Core 0 at priority 2
  // (strictly below Wi-Fi=23, sys_evt=20, lwIP=18, and AsyncTCP=3 so networking
  // always preempts audio, while blocking i2s_read yields cleanly to IDLE0).
  xTaskCreatePinnedToCore(
    ledControlTask,        // Task function
    "LEDControlTask",      // Task name
    24576,                 // Includes the bounded Lua parser stack
    NULL,                  // Parameter to pass
    1,                     // Task priority (0-25, higher = higher priority)
    &ledTaskHandle,        // Task handle
    1                      // Core ID (1 = app core)
  );

  xTaskCreatePinnedToCore(
    [](void*) {
      for (;;) {
        captureAudio();
      }
    },
    "AudioCaptureTask",
    12288,
    NULL,
    2,
    NULL,
    0
  );

  Serial.println("LED Control Task (Core 1) and Audio Capture Task (Core 0) created");
  Serial.flush();
}

void loop() {
  handleOTA();
  serviceRecorderWiFi();
  delay(5);
}
