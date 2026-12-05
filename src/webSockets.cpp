#include "spatialMap.h"
#include "audioLab.h"
#include "spatialRotation.h"
#include "ringCalibration.h"
#include <webSockets.h>
#include <bitset>
#include <atomic>
#include <map>
#include <vector>

// Create an AsyncWebServer object on port 80
AsyncWebServer server(80);
AsyncWebSocket ws_logs("/ws_logs");        // WebSocket for logs
AsyncWebSocket ws_chart("/ws_chart");      // WebSocket for mic chart
AsyncWebSocket ws_control("/ws_control");  // WebSocket for your other page

extern CRGB effectBackgroundColor;
extern uint8_t effectBackgroundLevels[35];
extern int rotatingSegmentCount;
namespace {
std::atomic<uint32_t> previewRequested{0};
std::atomic<uint32_t> previewMuteRequested{0};
portMUX_TYPE previewLock = portMUX_INITIALIZER_UNLOCKED;
uint8_t previewRGB[NUM_LEDS * 3];
uint32_t previewSequence = 0;
uint32_t previewLastCapture = 0;
bool previewLease(uint32_t stamp, uint32_t now) {
  return stamp != 0 && uint32_t(now - stamp) < 1000;
}
}
bool captureEffectPreview(uint8_t level, uint32_t now) {
  if (!previewLease(previewRequested.load(), now)) return false;
  if (uint32_t(now - previewLastCapture) >= 50) {
    previewLastCapture = now;
    portENTER_CRITICAL(&previewLock);
    for (int i = 0; i < NUM_LEDS; ++i) {
      previewRGB[i*3] = uint16_t(leds[i].r) * level / 255;
      previewRGB[i*3+1] = uint16_t(leds[i].g) * level / 255;
      previewRGB[i*3+2] = uint16_t(leds[i].b) * level / 255;
    }
    ++previewSequence;
    portEXIT_CRITICAL(&previewLock);
  }
  return previewLease(previewMuteRequested.load(), now);
}
namespace {
using LedGroup = std::bitset<NUM_LEDS>;
LedGroup groups[5];
portMUX_TYPE groupLock = portMUX_INITIALIZER_UNLOCKED;

// A 500-LED selection can arrive in several TCP chunks.
std::map<uint32_t, std::vector<uint8_t>> partial;
constexpr size_t maxCommandBytes = NUM_LEDS * 7 + 128;

bool readCommand(uint32_t id, const AwsFrameInfo& info, uint8_t* data, size_t len, JsonDocument& doc) {
  // Complete text frames can arrive without the library resetting info.num.
  // A text opcode starts a message; subsequent frames use WS_CONTINUATION.
  if (info.index == 0 && info.opcode != 0) {
    partial.erase(id);
    if (info.opcode != WS_TEXT || info.len > maxCommandBytes) return false;
    if (info.final && len == info.len) return !deserializeJson(doc, data, len);
    partial[id] = {};
  }
  auto it = partial.find(id);
  if (it == partial.end()) return false;
  auto& buffer = it->second;
  if (len > maxCommandBytes - buffer.size()) {
    partial.erase(it);
    return false;
  }
  buffer.insert(buffer.end(), data, data + len);
  if (!info.final || info.index + len != info.len) return false;
  bool ok = !deserializeJson(doc, buffer.data(), buffer.size());
  partial.erase(it);
  return ok;
}
}

void drawGroups() {
  LedGroup snapshot[5];
  portENTER_CRITICAL(&groupLock);
  for (int g = 0; g < 5; ++g) snapshot[g] = groups[g];
  portEXIT_CRITICAL(&groupLock);
  const CRGB colors[] = {CRGB::White, CRGB::Red, CRGB::Blue, CRGB::Green, CRGB::Yellow};
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  for (int g = 0; g < 5; ++g) {
    for (int i = 0; i < NUM_LEDS; ++i) {
      if (snapshot[g][i]) leds[i] = colors[g];
    }
  }
}

// Function to broadcast log messages
void broadcastLog(String message) {
  // Get current time in date time format
  time_t now;
  struct tm timeinfo;
  time(&now);
  localtime_r(&now, &timeinfo);
  char timeString[30];
  strftime(timeString, sizeof(timeString), "%Y-%m-%d %H:%M:%S", &timeinfo);
  // Send to log WebSocket clients
  String logMessage = timeString + String(" - ") + message;
  ws_logs.textAll(logMessage);
  Serial.println(logMessage);  // Also print to Serial
}

void sendMessageToClients(const String &message) {
  ws_control.textAll(message);
}

namespace {
void sendEffectLook(int m, AsyncWebSocketClient *client = nullptr) {
  const EffectLook look = getEffectLook(m);
  auto send = [&](const String &message) {
    if (client) client->text(message);
    else sendMessageToClients(message);
  };
  send("{\"type\":\"Effect Intensity\",\"value\":\"" + String(look.intensity) + "\"}");
  send("{\"type\":\"Effect Background\",\"value\":\"" + String(look.background) + "\"}");
  send("{\"type\":\"Effect Turbulence\",\"value\":\"" + String(look.turbulence) + "\"}");
  send("{\"type\":\"Effect Width\",\"value\":\"" + String(look.width) + "\"}");
  send("{\"type\":\"Effect Persistence\",\"value\":\"" + String(look.persistence) + "\"}");
  send("{\"type\":\"Effect Density\",\"value\":\"" + String(look.density) + "\"}");
  send("{\"type\":\"Effect Audio Sensitivity\",\"value\":\"" + String(look.audio) + "\"}");
  send("{\"type\":\"Effect Direction\",\"value\":\"" + String(int(look.direction)) + "\"}");
}
int effectTargetMode(JsonDocument& jsonDoc) {
  int targetMode = jsonDoc["mode"].isNull() ? static_cast<int>(mode) : jsonDoc["mode"].as<int>();
  if (targetMode < 0) targetMode = 0;
  if (targetMode >= SpatialRotation::kNumModes) targetMode = SpatialRotation::kNumModes - 1;
  return targetMode;
}
} // namespace

// Handle WebSocket events
void onWebSocketControlEvent(AsyncWebSocket *server,
                             AsyncWebSocketClient *client, AwsEventType type,
                             void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    Serial.println("WebSocket client connected");
    client->text("{\"type\":\"LED Count\",\"value\":" + String(NUM_LEDS) + "}");
    client->text("{\"type\":\"Lab Engine\",\"value\":\"" + String(labEngineChoice.load()) + "\"}");
    client->text("{\"type\":\"Lab Layers\",\"value\":\"" + String(labLayers.load()) + "\"}");
    client->text("{\"type\":\"Lab Gain\",\"value\":\"" + String(labGain.load()) + "\"}");
    client->text("{\"type\":\"Lab Decay\",\"value\":\"" + String(labDecay.load()) + "\"}");
    client->text("{\"type\":\"Lab Speed\",\"value\":\"" + String(labSpeed.load()) + "\"}");
    client->text("{\"type\":\"Mode\",\"value\":\"" + String(mode) +
                         "\"}");
    client->text("{\"type\":\"Increment gHue\",\"value\":\"" +
                         String(inc_gHueState) + "\"}");
    client->text("{\"type\":\"Palette\",\"value\":\"" +
                         String(getPalette()) + "\"}");
    client->text("{\"type\":\"Effect Background Color\",\"value\":\"" + CRGBToHex(effectBackgroundColor) + "\"}");
    client->text("{\"type\":\"Effect Background Level\",\"value\":\"" + String(effectBackgroundLevels[constrain(mode, 0, 34)]) + "\"}");
    client->text("{\"type\":\"Color 1\",\"value\":\"" +
                         CRGBToHex(color1) + "\"}");
    client->text("{\"type\":\"Color 2\",\"value\":\"" +
                         CRGBToHex(color2) + "\"}");
    client->text("{\"type\":\"Color 3\",\"value\":\"" +
                         CRGBToHex(color3) + "\"}");
    client->text("{\"type\":\"Color 4\",\"value\":\"" +
                         CRGBToHex(color4) + "\"}");
    client->text("{\"type\":\"FPS\",\"value\":\"" + String(fps) +
                         "\"}");
    client->text("{\"type\":\"Segment Count\",\"value\":\"" + String(rotatingSegmentCount) + "\"}");
    client->text("{\"type\":\"Fade Amount\",\"value\":\"" +
                         String(fadeAmount) + "\"}");
    client->text("{\"type\":\"Brightness\",\"value\":\"" +
                         String(brightness) + "\"}");
    client->text("{\"type\":\"FPS Variability\",\"value\":\"" +
                         String(fpsVariability) + "\"}");
    client->text("{\"type\":\"Twinkle Speed\",\"value\":\"" +
                         String(twinkleSpeed) + "\"}");
    client->text("{\"type\":\"Twinkle Density\",\"value\":\"" +
                         String(twinkleDensity) + "\"}");
    client->text("{\"type\":\"Cool Like\",\"value\":\"" +
                         String(coolLikeIncandescentEn) + "\"}");
    client->text("{\"type\":\"Auto Bg\",\"value\":\"" +
                         String(autoSelectBackgroundColor) + "\"}");
    client->text("{\"type\":\"Brightness Audio\",\"value\":\"" +
                         String(setBrightness) + "\"}");
    client->text("{\"type\":\"Start Range\",\"value\":\"" +
                         String(startRange) + "\"}");
    client->text("{\"type\":\"End Range\",\"value\":\"" +
                         String(endRange) + "\"}");
    client->text("{\"type\":\"Aurora Speed\",\"value\":\"" +
                         String(auroraSpeed) + "\"}");
    client->text("{\"type\":\"Aurora Intensity\",\"value\":\"" +
                         String(auroraIntensity) + "\"}");
    client->text("{\"type\":\"Aurora Wave Count\",\"value\":\"" +
                         String(auroraWaveCount) + "\"}");
    client->text("{\"type\":\"Aurora Color Range\",\"value\":\"" +
                         String(auroraColorRange) + "\"}");
    client->text("{\"type\":\"Ring Speed\",\"value\":\"" +
                         String(ringSpeed) + "\"}");
    client->text("{\"type\":\"Ring Intensity\",\"value\":\"" +
                         String(ringIntensity) + "\"}");
    client->text("{\"type\":\"Tree Height\",\"value\":\"" +
                         String((int)treeHeight) + "\"}");
    client->text("{\"type\":\"Tree Taper Ratio\",\"value\":\"" +
                         String((int)(treeTaperRatio * 100)) + "\"}");
    client->text("{\"type\":\"Test Ring Number\",\"value\":\"" +
                         String(testRingNumber) + "\"}");
    client->text("{\"type\":\"Bottom Ring LEDs\",\"value\":\"" +
                         String(bottomRingLEDs) + "\"}");
    client->text("{\"type\":\"Middle Ring LEDs\",\"value\":\"" +
                         String(middleRingLEDs) + "\"}");
    client->text("{\"type\":\"Top Ring LEDs\",\"value\":\"" +
                         String(topRingLEDs) + "\"}");
    client->text("{\"type\":\"Top Zone Height\",\"value\":\"" +
                         String((int)(topZoneHeight * 100)) + "\"}");
    client->text("{\"type\":\"Breathing Rate\",\"value\":\"" +
                         String(breathingRate) + "\"}");
    client->text("{\"type\":\"Breathing Variability\",\"value\":\"" +
                         String(breathingVariability) + "\"}");
    client->text("{\"type\":\"Breath Hold Time\",\"value\":\"" +
                         String(breathHoldTime) + "\"}");
    client->text("{\"type\":\"Audio Min Amplitude\",\"value\":\"" +
                         String((int)audioMinAmplitude) + "\"}");
    client->text("{\"type\":\"Audio Max Amplitude\",\"value\":\"" +
                         String((int)audioMaxAmplitude) + "\"}");
    client->text("{\"type\":\"Audio Smoothing\",\"value\":\"" +
                         String((int)(audioSmoothing * 100)) + "\"}");
    client->text("{\"type\":\"Audio Color Speed\",\"value\":\"" +
                         String(audioColorSpeed) + "\"}");
    client->text("{\"type\":\"Shockwave Sensitivity\",\"value\":\"" +
                         String(shockwaveSensitivity) + "\"}");
    client->text("{\"type\":\"Audio Wave Speed\",\"value\":\"" +
                         String(audioWaveSpeed) + "\"}");
    client->text("{\"type\":\"Auto Brightness Enabled\",\"value\":\"" +
                         String(autoBrightnessEnabled ? "true" : "false") + "\"}");
    client->text("{\"type\":\"Auto Brightness Min Brightness\",\"value\":\"" +
                         String(autoBrightnessMinBrightness) + "\"}");
    client->text("{\"type\":\"Auto Brightness Max Brightness\",\"value\":\"" +
                         String(autoBrightnessMaxBrightness) + "\"}");
    client->text("{\"type\":\"Auto Brightness Min Amplitude\",\"value\":\"" +
                         String((int)autoBrightnessMinAmplitude) + "\"}");
    client->text("{\"type\":\"Auto Brightness Max Amplitude\",\"value\":\"" +
                         String((int)autoBrightnessMaxAmplitude) + "\"}");
    client->text("{\"type\":\"Global Mapping Rotation\",\"value\":\"" +
                         String(getGlobalMappingRotation()) + "\"}");
    client->text("{\"type\":\"Mode Base Rotation\",\"value\":\"" +
                         String(getModeBaseRotation(mode)) + "\"}");
    client->text("{\"type\":\"Mode Rotation Speed\",\"value\":\"" +
                         String(getModeRotationSpeed(mode)) + "\"}");
    sendEffectLook(mode, client);
  } else if (type == WS_EVT_DISCONNECT) {
    partial.erase(client->id());
    Serial.println("WebSocket client disconnected");
  } else if (type == WS_EVT_DATA) {
    JsonDocument jsonDoc;
    if (!readCommand(client->id(), *static_cast<AwsFrameInfo*>(arg), data, len, jsonDoc)) return;

    String type = jsonDoc["type"];    // Get the type of message
    String value = jsonDoc["value"];  // Get the value
    const bool persist = jsonDoc["persist"].isNull() || jsonDoc["persist"].as<bool>();

    if (persist) {
      broadcastLog("Type: " + type);
      broadcastLog("Value: " + value);
    }

    // Act based on the type of message
    if (type == "Lab Engine") {
      saveAudioLabEngine(value.toInt()==1);
      client->text("{\"type\":\"Lab Restart\",\"value\":\"Saved; reboot controller to switch engine\"}");
    } else if (type == "Lab Layers") {
      labLayers.store(constrain(value.toInt(),0L,31L));
    } else if (type == "Lab Gain") {
      labGain.store(constrain(value.toInt(),0L,300L));
    } else if (type == "Lab Decay") {
      labDecay.store(constrain(value.toInt(),0L,100L));
    } else if (type == "Lab Speed") {
      labSpeed.store(constrain(value.toInt(),1L,100L));
    } else if (type == "Mode") {
      mode = constrain(value.toInt(), 0L, 37L);
      sendMessageToClients("{\"type\":\"Mode\",\"value\":" + String(mode) + "}");
      sendMessageToClients("{\"type\":\"Effect Background Level\",\"value\":\"" + String(effectBackgroundLevels[constrain(mode, 0, 34)]) + "\"}");
      sendMessageToClients("{\"type\":\"Mode Base Rotation\",\"value\":\"" +
                           String(getModeBaseRotation(mode)) + "\"}");
      sendMessageToClients("{\"type\":\"Mode Rotation Speed\",\"value\":\"" +
                           String(getModeRotationSpeed(mode)) + "\"}");
      sendEffectLook(mode);
    } else if (type == "Increment gHue") {
      if (value == "true") {
        inc_gHueState = true;
      } else {
        inc_gHueState = false;
      }
    } else if (type.length() == 6 && type.startsWith("Group") && type[5] >= '1' && type[5] <= '5') {
      JsonArray selection = jsonDoc["value"].as<JsonArray>();
      if (selection.isNull()) return;
      LedGroup next;
      for (JsonVariant item : selection) {
        int i = item.as<int>();
        if (!item.is<int>() || i < 0 || i >= NUM_LEDS) return;
        next[i] = true;
      }
      int g = type[5] - '1';
      portENTER_CRITICAL(&groupLock);
      groups[g] = next;
      portEXIT_CRITICAL(&groupLock);
    } else if (type == "Start Range") {
      startRange = value.toInt();
    } else if (type == "End Range") {
      endRange = value.toInt();
    } else if (type == "Brightness Audio") {
      if (value == "true") {
        setBrightness = true;
      } else {
        setBrightness = false;
      }
    } else if (type == "Palette") {
      setPalette(value.toInt());
    } else if (type == "Effect Background Color") {
      effectBackgroundColor = hexToCRGB(value);
    } else if (type == "Effect Background Level") {
      effectBackgroundLevels[constrain(mode, 0, 34)] = constrain(value.toInt(), 0L, 255L);
    } else if (type == "Color 1") {
      color1 = hexToCRGB(value);
    } else if (type == "Color 2") {
      color2 = hexToCRGB(value);
    } else if (type == "Color 3") {
      color3 = hexToCRGB(value);
    } else if (type == "Color 4") {
      color4 = hexToCRGB(value);
    } else if (type == "FPS") {
      fps = constrain(value.toInt(), 1L, 66L);
    } else if (type == "Segment Count") {
      rotatingSegmentCount = constrain(value.toInt(), 2L, 16L);
      rotatingSegmentCount -= rotatingSegmentCount % 2;
    } else if (type == "Fade Amount") {
      fadeAmount = constrain(value.toInt(), 0L, 255L);
    } else if (type == "Brightness") {
      brightness = constrain(value.toInt(), 0L, 255L);
    } else if (type == "FPS Variability") {
      fpsVariability = 66 - constrain(value.toInt(), 0L, 66L);
    } else if (type == "Twinkle Speed") {
      twinkleSpeed = constrain(value.toInt(), 0L, 8L);
    } else if (type == "Twinkle Density") {
      twinkleDensity = constrain(value.toInt(), 0L, 8L);
    } else if (type == "Cool Like") {
      if (value == "true") {
        coolLikeIncandescentEn = 1;
      } else {
        coolLikeIncandescentEn = 0;
      }
    } else if (type == "Auto Bg") {
      if (value == "true") {
        autoSelectBackgroundColor = 1;
      } else {
        autoSelectBackgroundColor = 0;
      }
    } else if (type == "Aurora Speed") {
      auroraSpeed = value.toInt();
      if (auroraSpeed < 1) auroraSpeed = 1;
      if (auroraSpeed > 20) auroraSpeed = 20;
    } else if (type == "Aurora Intensity") {
      auroraIntensity = value.toInt();
      if (auroraIntensity < 50) auroraIntensity = 50;
      if (auroraIntensity > 255) auroraIntensity = 255;
    } else if (type == "Aurora Wave Count") {
      auroraWaveCount = value.toInt();
      if (auroraWaveCount < 1) auroraWaveCount = 1;
      if (auroraWaveCount > 10) auroraWaveCount = 10;
    } else if (type == "Aurora Color Range") {
      auroraColorRange = value.toInt();
      if (auroraColorRange < 20) auroraColorRange = 20;
      if (auroraColorRange > 120) auroraColorRange = 120;
    } else if (type == "Ring Speed") {
      ringSpeed = value.toInt();
      if (ringSpeed < 1) ringSpeed = 1;
      if (ringSpeed > 30) ringSpeed = 30;
    } else if (type == "Ring Intensity") {
      ringIntensity = value.toInt();
      if (ringIntensity < 0) ringIntensity = 0;
      if (ringIntensity > 255) ringIntensity = 255;
    } else if (type == "Tree Taper Ratio") {
      treeTaperRatio = value.toFloat() / 100.0;
      if (treeTaperRatio < 0.1) treeTaperRatio = 0.1;
      if (treeTaperRatio > 1.0) treeTaperRatio = 1.0;
      invalidateRingMap();
    } else if (type == "Test Ring Number") {
      testRingNumber = value.toInt();
      if (testRingNumber < 0) testRingNumber = 0;
      if (testRingNumber > 50) testRingNumber = 50;
    } else if (type == "Bottom Ring LEDs") {
      bottomRingLEDs = value.toInt();
      if (bottomRingLEDs < 20) bottomRingLEDs = 20;
      if (bottomRingLEDs > 150) bottomRingLEDs = 150;
      invalidateRingMap();
    } else if (type == "Middle Ring LEDs") {
      middleRingLEDs = value.toInt();
      if (middleRingLEDs < 5) middleRingLEDs = 5;
      if (middleRingLEDs > 50) middleRingLEDs = 50;
      invalidateRingMap();
    } else if (type == "Top Ring LEDs") {
      topRingLEDs = value.toInt();
      if (topRingLEDs < 5) topRingLEDs = 5;
      if (topRingLEDs > 50) topRingLEDs = 50;
      invalidateRingMap();
    } else if (type == "Top Zone Height") {
      topZoneHeight = value.toFloat() / 100.0;
      if (topZoneHeight < 0.1) topZoneHeight = 0.1;
      if (topZoneHeight > 0.5) topZoneHeight = 0.5;
      invalidateRingMap();
    } else if (type == "Tree Height") {
      treeHeight = value.toFloat();
      if (treeHeight < 24) treeHeight = 24;
      if (treeHeight > 120) treeHeight = 120;
      invalidateRingMap();
    } else if (type == "Breathing Rate") {
      breathingRate = value.toInt();
      if (breathingRate < 1) breathingRate = 1;
      if (breathingRate > 100) breathingRate = 100;
    } else if (type == "Breathing Variability") {
      breathingVariability = value.toInt();
      if (breathingVariability < 0) breathingVariability = 0;
      if (breathingVariability > 50) breathingVariability = 50;
    } else if (type == "Breath Hold Time") {
      breathHoldTime = value.toInt();
      if (breathHoldTime < 0) breathHoldTime = 0;
      if (breathHoldTime > 100) breathHoldTime = 100;
    } else if (type == "Audio Min Amplitude") {
      audioMinAmplitude = value.toFloat();
      if (audioMinAmplitude < 0) audioMinAmplitude = 0;
      if (audioMinAmplitude > 1000000) audioMinAmplitude = 1000000;
    } else if (type == "Audio Max Amplitude") {
      audioMaxAmplitude = value.toFloat();
      if (audioMaxAmplitude < 1) audioMaxAmplitude = 1;
      if (audioMaxAmplitude > 8388607) audioMaxAmplitude = 8388607;
    } else if (type == "Audio Smoothing") {
      audioSmoothing = value.toFloat() / 100.0;
      if (audioSmoothing < 0.0) audioSmoothing = 0.0;
      if (audioSmoothing > 1.0) audioSmoothing = 1.0;
    } else if (type == "Audio Color Speed") {
      audioColorSpeed = value.toInt();
      if (audioColorSpeed < 1) audioColorSpeed = 1;
      if (audioColorSpeed > 100) audioColorSpeed = 100;
    } else if (type == "Shockwave Sensitivity") {
      shockwaveSensitivity = constrain(value.toInt(), 0L, 100L);
    } else if (type == "Audio Wave Speed") {
      audioWaveSpeed = value.toInt();
      if (audioWaveSpeed < 1) audioWaveSpeed = 1;
      if (audioWaveSpeed > 100) audioWaveSpeed = 100;
    } else if (type == "Auto Brightness Enabled") {
      if (value == "true") {
        autoBrightnessEnabled = true;
      } else {
        autoBrightnessEnabled = false;
      }
    } else if (type == "Auto Brightness Min Brightness") {
      autoBrightnessMinBrightness = constrain(value.toInt(), 0L, 255L);
      if (autoBrightnessMinBrightness < 0) autoBrightnessMinBrightness = 0;
      if (autoBrightnessMinBrightness > 255) autoBrightnessMinBrightness = 255;
      // Ensure min is not greater than max
      if (autoBrightnessMinBrightness > autoBrightnessMaxBrightness) {
        autoBrightnessMinBrightness = autoBrightnessMaxBrightness;
      }
    } else if (type == "Auto Brightness Max Brightness") {
      autoBrightnessMaxBrightness = constrain(value.toInt(), 0L, 255L);
      if (autoBrightnessMaxBrightness < 0) autoBrightnessMaxBrightness = 0;
      if (autoBrightnessMaxBrightness > 255) autoBrightnessMaxBrightness = 255;
      // Ensure max is not less than min
      if (autoBrightnessMaxBrightness < autoBrightnessMinBrightness) {
        autoBrightnessMaxBrightness = autoBrightnessMinBrightness;
      }
    } else if (type == "Auto Brightness Min Amplitude") {
      autoBrightnessMinAmplitude = value.toFloat();
      if (autoBrightnessMinAmplitude < 0.0) autoBrightnessMinAmplitude = 0.0;
      if (autoBrightnessMinAmplitude > 10000.0) autoBrightnessMinAmplitude = 10000.0;
      // Ensure min is not greater than max
      if (autoBrightnessMinAmplitude > autoBrightnessMaxAmplitude) {
        autoBrightnessMinAmplitude = autoBrightnessMaxAmplitude;
      }
    } else if (type == "Auto Brightness Max Amplitude") {
      autoBrightnessMaxAmplitude = value.toFloat();
      if (autoBrightnessMaxAmplitude < 0.0) autoBrightnessMaxAmplitude = 0.0;
      if (autoBrightnessMaxAmplitude > 10000.0) autoBrightnessMaxAmplitude = 10000.0;
      // Ensure max is not less than min
      if (autoBrightnessMaxAmplitude < autoBrightnessMinAmplitude) {
        autoBrightnessMaxAmplitude = autoBrightnessMinAmplitude;
      }
    } else if (type == "Global Mapping Rotation") {
      setGlobalMappingRotation(SpatialRotation::clampDegrees180(value.toInt()), persist);
      if (persist) {
        sendMessageToClients("{\"type\":\"Global Mapping Rotation\",\"value\":\"" +
                             String(getGlobalMappingRotation()) + "\"}");
      }
    } else if (type == "Mode Base Rotation") {
      int targetMode = jsonDoc["mode"].isNull() ? static_cast<int>(mode) : jsonDoc["mode"].as<int>();
      if (targetMode < 0) targetMode = 0;
      if (targetMode >= SpatialRotation::kNumModes) targetMode = SpatialRotation::kNumModes - 1;
      setModeBaseRotation(targetMode, SpatialRotation::clampDegrees180(value.toInt()), persist);
      if (persist && targetMode == mode) {
        sendMessageToClients("{\"type\":\"Mode Base Rotation\",\"value\":\"" +
                             String(getModeBaseRotation(mode)) + "\"}");
      }
    } else if (type == "Mode Rotation Speed") {
      int targetMode = jsonDoc["mode"].isNull() ? static_cast<int>(mode) : jsonDoc["mode"].as<int>();
      if (targetMode < 0) targetMode = 0;
      if (targetMode >= SpatialRotation::kNumModes) targetMode = SpatialRotation::kNumModes - 1;
      setModeRotationSpeed(targetMode, SpatialRotation::clampRotationSpeed(value.toInt()), persist);
      if (persist && targetMode == mode) {
        sendMessageToClients("{\"type\":\"Mode Rotation Speed\",\"value\":\"" +
                             String(getModeRotationSpeed(mode)) + "\"}");
      }
    } else if (type == "Reset Mode Rotation") {
      int targetMode = jsonDoc["mode"].isNull() ? static_cast<int>(mode) : jsonDoc["mode"].as<int>();
      if (targetMode < 0) targetMode = 0;
      if (targetMode >= SpatialRotation::kNumModes) targetMode = SpatialRotation::kNumModes - 1;
      resetModeRotation(targetMode, true);
      if (targetMode == mode) {
        sendMessageToClients("{\"type\":\"Mode Base Rotation\",\"value\":\"" +
                             String(getModeBaseRotation(mode)) + "\"}");
        sendMessageToClients("{\"type\":\"Mode Rotation Speed\",\"value\":\"" +
                             String(getModeRotationSpeed(mode)) + "\"}");
      }
    } else if (type == "Effect Intensity" || type == "Effect Background" ||
               type == "Effect Turbulence" || type == "Effect Width" ||
               type == "Effect Persistence" || type == "Effect Density" ||
               type == "Effect Audio Sensitivity" || type == "Effect Direction") {
      const int targetMode = effectTargetMode(jsonDoc);
      const char *field = "intensity";
      if (type == "Effect Background") field = "background";
      else if (type == "Effect Turbulence") field = "turbulence";
      else if (type == "Effect Width") field = "width";
      else if (type == "Effect Persistence") field = "persistence";
      else if (type == "Effect Density") field = "density";
      else if (type == "Effect Audio Sensitivity") field = "audio";
      else if (type == "Effect Direction") field = "direction";
      setEffectField(targetMode, field, value.toInt(), persist);
      if (persist && targetMode == mode)
        sendEffectLook(mode);
    }

    // Optionally, send a response back to the client
    String response = "{\"status\":\"OK\"}";
    client->text(response);
  }
}

static bool reservedUploadName(const String& name) {
  return name.indexOf('/') >= 0 || name == "xyz.t3d" || name == "xyz.tmp";
}

void setupWebSockets() {
  for (int i = 0; i < 50 && i < NUM_LEDS; ++i) groups[i / 10][i] = true;

  // Corrupt images panic inside LittleFS.begin(); flash a known-good image with
  // uploadfs, and only format as a last resort so the board can still boot.
  bool fsOk = LittleFS.begin(false);
  if (!fsOk) {
    Serial.println("LittleFS mount failed; formatting");
    fsOk = LittleFS.begin(true);
  }
  if (!fsOk) {
    Serial.println("LittleFS unavailable");
  }

  ws_logs.onEvent([](AsyncWebSocket *server, AsyncWebSocketClient *client,
                     AwsEventType type, void *arg, uint8_t *data, size_t len) {
    if (type == WS_EVT_CONNECT) {
      Serial.println("Log WebSocket client connected");
    }
  });
  server.addHandler(&ws_logs);

  server.on("/preview", HTTP_GET, [](AsyncWebServerRequest *r) {
    r->send(LittleFS, "/preview.html", "text/html");
  });
  server.on("/preview-frame", HTTP_GET, [](AsyncWebServerRequest *r) {
    const uint32_t now = millis();
    previewRequested.store(now ? now : 1);
    if (r->hasParam("mute") && r->getParam("mute")->value() == "1")
      previewMuteRequested.store(now ? now : 1);
    else
      previewMuteRequested.store(0);
    uint8_t copy[NUM_LEDS * 3];
    uint32_t seq;
    portENTER_CRITICAL(&previewLock);
    memcpy(copy, previewRGB, sizeof(copy));
    seq = previewSequence;
    portEXIT_CRITICAL(&previewLock);
    auto *response = r->beginResponseStream("application/octet-stream");
    response->addHeader("Cache-Control", "no-store");
    response->addHeader("X-Preview-Sequence", String(seq));
    response->write(copy, sizeof(copy));
    r->send(response);
  });
  server.on("/upload", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/upload.html", "text/html");
  });
  server.on("/chart", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/chart.html", "text/html");
  });

  server.on(
      "/file-upload", HTTP_POST,
      [](AsyncWebServerRequest *request) {
        for (size_t i = 0; i < request->params(); ++i) {
          auto param = request->getParam(i);
          if (param->isFile() && reservedUploadName(param->value())) {
            request->send(400, "text/plain", "Reserved filename");
            return;
          }
        }
        Serial.println("Upload handler triggered");
        request->send(200, "text/plain", "File uploaded successfully!");
      },
      [](AsyncWebServerRequest *request, String filename, size_t index,
         uint8_t *data, size_t len, bool final) {
        if (reservedUploadName(filename)) return;
        if (!index) {
          Serial.printf("Starting upload: %s\n", filename.c_str());
          File file = LittleFS.open("/" + filename, "w");
          if (!file) {
            Serial.println("Failed to open file for writing");
            request->send(500, "text/plain", "Failed to open file for writing");
            return;
          }
          file.close();
        }
        File file = LittleFS.open("/" + filename, "a");
        if (file) {
          file.write(data, len);
          file.close();
        } else {
          Serial.println("Failed to open file for appending");
          request->send(500, "text/plain", "Failed to open file for appending");
          return;
        }
        if (final) {
          Serial.printf("Upload complete: %s (%u bytes)\n", filename.c_str(),
                        index + len);
        }
      });

  server.on("/list", HTTP_GET, [](AsyncWebServerRequest *request) {
    String fileList = "Files in LittleFS:\n";
    File root = LittleFS.open("/");
    File file = root.openNextFile();
    while (file) {
      fileList +=
          String(file.name()) + " (" + String(file.size()) + " bytes)\n";
      file = root.openNextFile();
    }
    request->send(200, "text/plain", fileList);
  });

  server.onNotFound([](AsyncWebServerRequest *request) {
    Serial.printf("Unhandled request to: %s\n", request->url().c_str());
    request->send(404, "text/plain", "Not Found");
  });

  ws_control.onEvent(onWebSocketControlEvent);
  server.addHandler(&ws_control);

  ws_chart.onEvent([](AsyncWebSocket *server, AsyncWebSocketClient *client,
                      AwsEventType type, void *arg, uint8_t *data, size_t len) {
    if (type == WS_EVT_CONNECT) {
      Serial.println("Chart WebSocket client connected");
    }
  });
  server.addHandler(&ws_chart);

  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/index.html", "text/html");
  });
  server.on("/logs", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/logs.html", "text/html");
  });

  setupRingCalibration();
  setupSpatialMap();
  server.begin();
}