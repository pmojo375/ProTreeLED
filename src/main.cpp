#include "spatialMap.h"
#include "audioLab.h"
#include "ringCalibration.h"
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
extern bool captureEffectPreview(uint8_t level, uint32_t now);



// LED Control Task running on Core 0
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
    const int selected = mode;
    interval = 1000 / (fps + random16(fpsVariability));
    if ((selected >= 10 && selected <= 16) || (selected >= 21 && selected <= 24)) prepareRingMap();
    const AudioFrame audio = latestAudio();
    FastLED.setBrightness(calculateAutoBrightness(brightness, audio.rms));

    if (previewCalibration()) {
      FastLED.setBrightness(brightness);
      FastLED.show();
      vTaskDelay(1);
      continue;
    }
    uint32_t renderStart = micros();
    const bool entering = previousMode != selected;
    if (selected >= 35 && selected <= 37) {
      renderAudioLab(selected, audio, elapsed, entering);
    } else if (selected >= 25 && selected <= 34) {
      renderSpatial(selected, audio, elapsed);
    } else if (selected == 5) {
      EVERY_N_SECONDS(SECONDS_PER_PALETTE) {
        chooseNextColorPalette(gTargetPalette);
      }

      EVERY_N_MILLISECONDS(10) {
        nblendPaletteTowardPalette(gCurrentPalette, gTargetPalette, 12);
      }

      drawTwinkles(leds);
    } else if (selected == 0) {
      const EffectLook look = getEffectLook(0);
      CRGB sparkA = color2, sparkB = color3, sparkC = color4, bg = color1;
      sparkA.nscale8(look.intensity);
      sparkB.nscale8(look.intensity);
      sparkC.nscale8(look.intensity);
      bg.nscale8(look.background);
      glitter(sparkA, sparkB, sparkC);
      static float fadeDebt = 0;
      fadeDebt += fadeAmount * (elapsed * 30.0f / 1000.0f) *
                  (45.0f / fmaxf(1.0f, float(look.persistence)));
      uint8_t fade = fadeDebt > 255.0f ? 255 : uint8_t(fadeDebt);
      fadeDebt -= fade;
      if (fade)
        fadeTowardColor(leds, NUM_LEDS, bg, fade);
    } else if (selected == 1) {
      colorWaves(inc_gHueState, elapsed);
    } else if (selected == 2) {
      twinklingStars(color1, elapsed);
    } else if (selected == 3) {
      candyCane(color1, color2, elapsed, entering);
    } else if (selected == 4) {
      risingSparklesEffect(elapsed, entering);
    } else if (selected == 6) {
      random16_add_entropy(random());
      Fire2012WithPalette(elapsed, entering);  // run simulation frame, using palette colors
    } else if (selected == 9) {
      auroraBorealis(elapsed, entering);
    } else if (selected == 10) {
      spiralRings(elapsed, entering);
    } else if (selected == 11) {
      expandingRings(elapsed, entering);
    } else if (selected == 12) {
      chasingRings(elapsed, entering);
    } else if (selected == 13) {
      gradientRings(elapsed, entering);
    } else if (selected == 14) {
      twinklingRings();
    } else if (selected == 15) {
      waveRings(elapsed, entering);
    } else if (selected == 16) {
      singleRingTest();
    } else if (selected == 17) {
      breathingEffect(elapsed);
    } else if (selected == 18) {
      // Audio amplitude visualization
      audioAmplitudeEffect(audio);
    } else if (selected == 19) {
      // FFT equalizer visualization
      fftEqualizerEffect(audio, elapsed, entering);
    } else if (selected == 20) {
      // Spectrum waves across bass, midrange and treble regions
      audioColorSpectrumEffect(audio, elapsed, entering);
    } else if (selected == 21) {
      snowfallEffect(elapsed, entering);
    } else if (selected == 23 || selected == 24) {
      drawSideEffect(selected == 24, elapsed, entering);
    } else if (selected == 22) {
      bassRippleEffect(audio, elapsed, entering);
    } else if (selected == 7) {
      // Illuminate the half-open range [start, end).
      fill_solid(leds, NUM_LEDS, CRGB::Black);

      // Bounds check to prevent array overflow
      int safeStart = (startRange < 0) ? 0 : (startRange >= NUM_LEDS ? NUM_LEDS - 1 : startRange);
      int safeEnd = (endRange < 0) ? 0 : (endRange > NUM_LEDS ? NUM_LEDS : endRange);
      
      for (int i = safeStart; i < safeEnd; i++) {
        leds[i] = CRGB::White;
      }
    } else if (selected == 8) {
      drawGroups();
    }
    // Stateless effects can safely receive a background without feeding it
    // into the next frame's particle/trail state.
    extern CRGB effectBackgroundColor;
    extern uint8_t effectBackgroundLevels[35];
    if (selected >= 0 && selected < 35 &&
        (selected == 9 || (selected >= 10 && selected <= 13) ||
         selected == 15 || (selected >= 17 && selected <= 22) ||
         ((selected >= 25 && selected <= 32) || selected == 34))) {
      CRGB bg = effectBackgroundColor;
      bg.nscale8(effectBackgroundLevels[selected]);
      for (int i = 0; i < NUM_LEDS; ++i) {
        leds[i].r = max(leds[i].r, bg.r);
        leds[i].g = max(leds[i].g, bg.g);
        leds[i].b = max(leds[i].b, bg.b);
      }
    }
    previousMode = selected;
    if (captureEffectPreview(FastLED.getBrightness(), millis())) FastLED.setBrightness(0);
    FastLED.show();
    if (selected >= 25 && selected <= 34) recordSpatialFrame(micros() - renderStart);
    vTaskDelay(1);
  }
}

void setup() {
  // put your setup code here, to run once:
  Serial.begin(115200);

  // Delay the start of the program to allow the serial monitor to connect
  delay(1000);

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

  loadAudioLabEngine();
  if (labEngine.load()) setupAudioLab();
  setupI2S();
  Serial.println("setup: audio done");
  Serial.flush();

  // Initialize time
  configTime(-18000, 3600, "pool.ntp.org");
  
  // Keep LED rendering off the WiFi/protocomm core.
  xTaskCreatePinnedToCore(
    ledControlTask,        // Task function
    "LEDControlTask",      // Task name
    10000,                 // Stack size (bytes)
    NULL,                  // Parameter to pass
    1,                     // Task priority (0-25, higher = higher priority)
    &ledTaskHandle,        // Task handle
    1                      // Core ID (1 = app core)
  );
  
  Serial.println("LED Control Task created on Core 1");
  Serial.flush();
}

void loop() {
  captureAudio();
  handleOTA();
  ws_control.cleanupClients();
  ws_logs.cleanupClients();
  ws_chart.cleanupClients();
}
