#include "frameMetrics.h"
#include "stageWeb.h"
#include "stage.h"
#include "spatialMap.h"
#include "audioLab.h"
#include "audioRecorder.h"
#include "reactorMix.h"
#include "spatialRotation.h"
#include "ringCalibration.h"
#include "mic.h"
#include <webSockets.h>
#include "ledGroups.h"
#include <atomic>
#include <map>
#include <vector>

extern const char* bootResetReason();
extern uint32_t ledTaskStackFree();

// Create an AsyncWebServer object on port 80
AsyncWebServer server(80);
AsyncWebSocket ws_logs("/ws_logs");        // WebSocket for logs
AsyncWebSocket ws_chart("/ws_chart");      // WebSocket for mic chart
AsyncWebSocket ws_control("/ws_control");  // WebSocket for your other page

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

void copyGroups(LedGroup* snapshot) {
  portENTER_CRITICAL(&groupLock);
  for (int g = 0; g < 5; ++g) snapshot[g] = groups[g];
  portEXIT_CRITICAL(&groupLock);
}

// Function to broadcast log messages (only called from async_tcp).
void broadcastLog(String message) {
  if (ws_logs.count() == 0) return;
  if (!ws_logs.availableForWriteAll()) return;
  time_t now;
  struct tm timeinfo;
  time(&now);
  localtime_r(&now, &timeinfo);
  char timeString[30];
  strftime(timeString, sizeof(timeString), "%Y-%m-%d %H:%M:%S", &timeinfo);
  String logMessage = timeString + String(" - ") + message;
  ws_logs.textAll(logMessage);
}

void sendMessageToClients(const String &message) {
  if (ws_control.count() == 0 || !ws_control.availableForWriteAll()) return;
  ws_control.textAll(message);
}

namespace {
struct NumericControl {
  const char* key;
  int (*read)();
  void (*write)(long);
};
#define NUMERIC_CONTROL(KEY, VAR, LO, HI, AFTER) \
  {KEY, []() -> int { return VAR; }, [](long v) { VAR = constrain(v, long(LO), long(HI)); AFTER; }}
const NumericControl numericControls[] = {
  {"FPS", []() -> int { return RuntimeSettings::frame().fps; }, [](long v) { RuntimeSettings::setFps(constrain(v, 1L, 66L)); }},
  NUMERIC_CONTROL("Fade Amount", fadeAmount, 0, 255, (void)0),
  {"Brightness", []() -> int { return RuntimeSettings::frame().brightness; }, [](long v) { RuntimeSettings::setBrightness(constrain(v, 0L, 255L)); }},
  NUMERIC_CONTROL("Twinkle Speed", twinkleSpeed, 0, 8, (void)0),
  NUMERIC_CONTROL("Twinkle Density", twinkleDensity, 0, 8, (void)0),
  NUMERIC_CONTROL("Aurora Speed", auroraSpeed, 1, 20, (void)0),
  NUMERIC_CONTROL("Aurora Intensity", auroraIntensity, 50, 255, (void)0),
  NUMERIC_CONTROL("Aurora Wave Count", auroraWaveCount, 1, 10, (void)0),
  NUMERIC_CONTROL("Aurora Color Range", auroraColorRange, 20, 120, (void)0),
  NUMERIC_CONTROL("Ring Speed", ringSpeed, 1, 30, (void)0),
  NUMERIC_CONTROL("Ring Intensity", ringIntensity, 0, 255, (void)0),
  NUMERIC_CONTROL("Test Ring Number", testRingNumber, 0, 50, (void)0),
  NUMERIC_CONTROL("Bottom Ring LEDs", bottomRingLEDs, 20, 150, invalidateRingMap()),
  NUMERIC_CONTROL("Middle Ring LEDs", middleRingLEDs, 5, 50, invalidateRingMap()),
  NUMERIC_CONTROL("Top Ring LEDs", topRingLEDs, 5, 50, invalidateRingMap()),
  NUMERIC_CONTROL("Breathing Rate", breathingRate, 1, 100, (void)0),
  NUMERIC_CONTROL("Breathing Variability", breathingVariability, 0, 50, (void)0),
  NUMERIC_CONTROL("Breath Hold Time", breathHoldTime, 0, 100, (void)0),
  NUMERIC_CONTROL("Audio Color Speed", audioColorSpeed, 1, 100, (void)0),
  NUMERIC_CONTROL("Shockwave Sensitivity", shockwaveSensitivity, 0, 100, (void)0),
  NUMERIC_CONTROL("Audio Wave Speed", audioWaveSpeed, 1, 100, (void)0),
};
#undef NUMERIC_CONTROL

bool applyNumericControl(const String& key, const String& value) {
  for (const auto& control : numericControls) {
    if (key != control.key) continue;
    control.write(value.toInt());
    return true;
  }
  return false;
}

struct LookControl {
  const char* key;
  const char* field;
  int (*read)(const EffectLook&);
};
const LookControl lookControls[] = {
  {"Effect Intensity", "intensity", [](const EffectLook& look) -> int { return look.intensity; }},
  {"Effect Background", "background", [](const EffectLook& look) -> int { return look.background; }},
  {"Effect Turbulence", "turbulence", [](const EffectLook& look) -> int { return look.turbulence; }},
  {"Effect Width", "width", [](const EffectLook& look) -> int { return look.width; }},
  {"Effect Persistence", "persistence", [](const EffectLook& look) -> int { return look.persistence; }},
  {"Effect Density", "density", [](const EffectLook& look) -> int { return look.density; }},
  {"Effect Audio Sensitivity", "audio", [](const EffectLook& look) -> int { return look.audio; }},
  {"Effect Direction", "direction", [](const EffectLook& look) -> int { return look.direction; }},
};
const LookControl* findLookControl(const String& key) {
  for (const auto& control : lookControls)
    if (key == control.key) return &control;
  return nullptr;
}
void sendEffectLook(int m, AsyncWebSocketClient *client = nullptr) {
  const EffectLook look = getEffectLook(m);
  for (const auto& control : lookControls) {
    const String message = String("{\"type\":\"") + control.key + "\",\"value\":\"" + String(control.read(look)) + "\"}";
    if (client) client->text(message);
    else sendMessageToClients(message);
  }
}
int effectTargetMode(JsonDocument& jsonDoc) {
  return jsonDoc["mode"].isNull() ? RuntimeSettings::frame().mode : jsonDoc["mode"].as<int>();
}
} // namespace

// Handle WebSocket events
void onWebSocketControlEvent(AsyncWebSocket *server,
                             AsyncWebSocketClient *client, AwsEventType type,
                             void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    ws_control.cleanupClients(4);
    Serial.println("WebSocket client connected");
    const auto frameSettings = RuntimeSettings::frame();
    const auto audioSettings = RuntimeSettings::audio();
    const int mode = frameSettings.mode;
    const EffectLook look = getEffectLook(mode);
    JsonDocument doc;
    doc["type"] = "State";
    JsonObject v = doc["values"].to<JsonObject>();
    v["LED Count"] = NUM_LEDS;
    for (const auto& setting : reactorMix) {
      v[setting.key] = setting.value.load();
    }
    v["Lab Layers"] = String(labLayers.load());
    v["Lab Gain"] = String(labGain.load());
    v["Lab Decay"] = String(labDecay.load());
    v["Lab Speed"] = String(labSpeed.load());
    v["Mode"] = String(mode);
    v["Increment gHue"] = String(inc_gHueState);
    v["Palette"] = String(getPalette());
    v["Effect Background Color"] = CRGBToHex(effectBackgroundColor);
    v["Effect Background Level"] = String(mode >= 0 && mode < SpatialRotation::kNumModes ? effectBackgroundLevels[mode] : 0);
    v["Color 1"] = CRGBToHex(color1);
    v["Color 2"] = CRGBToHex(color2);
    v["Color 3"] = CRGBToHex(color3);
    v["Color 4"] = CRGBToHex(color4);
    v["Segment Count"] = String(rotatingSegmentCount);
    v["FPS Variability"] = String(frameSettings.fpsVariability);
    v["Cool Like"] = String(coolLikeIncandescentEn);
    v["Auto Bg"] = String(autoSelectBackgroundColor);
    v["Brightness Audio"] = String(setBrightness);
    v["Start Range"] = String(startRange);
    v["End Range"] = String(endRange);
    v["Tree Height"] = String((int)treeHeight);
    v["Tree Taper Ratio"] = String((int)(treeTaperRatio * 100));
    v["Top Zone Height"] = String((int)(topZoneHeight * 100));
    v["Audio Min Amplitude"] = String((int)audioSettings.minimum);
    v["Audio Max Amplitude"] = String((int)audioSettings.maximum);
    v["Audio Smoothing"] = String((int)(audioSettings.smoothing * 100));
    v["Audio Auto Gain"] = audioSettings.autoGain ? "true" : "false";
    v["Auto Brightness Enabled"] = autoBrightnessEnabled ? "true" : "false";
    v["Auto Brightness Min Brightness"] = String(autoBrightnessMinBrightness);
    v["Auto Brightness Max Brightness"] = String(autoBrightnessMaxBrightness);
    v["Auto Brightness Min Amplitude"] = String((int)autoBrightnessMinAmplitude);
    v["Auto Brightness Max Amplitude"] = String((int)autoBrightnessMaxAmplitude);
    v["Global Mapping Rotation"] = String(getGlobalMappingRotation());
    v["Mode Base Rotation"] = String(getModeBaseRotation(mode));
    v["Mode Rotation Speed"] = String(getModeRotationSpeed(mode));
    const SloshConfig sloshCfg = getSloshConfig();
    v["Slosh Fill"] = String(sloshCfg.fill);
    v["Slosh Viscosity"] = String(sloshCfg.viscosity);
    v["Slosh Gain"] = String(sloshCfg.gain);
    v["Slosh Style"] = String(sloshCfg.style);
    for (const auto& control : numericControls) {
      v[control.key] = String(control.read());
    }
    for (const auto& control : lookControls) {
      v[control.key] = String(control.read(look));
    }
    String message;
    serializeJson(doc, message);
    if (!client->queueIsFull()) client->text(message);
  } else if (type == WS_EVT_DISCONNECT) {
    partial.erase(client->id());
    Serial.println("WebSocket client disconnected");
  } else if (type == WS_EVT_DATA) {
    JsonDocument jsonDoc;
    if (!readCommand(client->id(), *static_cast<AwsFrameInfo*>(arg), data, len, jsonDoc)) return;

    String type = jsonDoc["type"];    // Get the type of message

    if (type == "Stage") {
      stageControl(jsonDoc,client);
      return;
    }
    // Lightweight telemetry poll handled entirely on async_tcp (zero cross-task WS races).
    if (type == "Poll") {
      if (client->queueIsFull()) return;
      const AudioFrame frame = latestTelemetry();
      JsonDocument doc;
      doc["type"] = "Audio Telemetry";
      doc["mode"] = RuntimeSettings::frame().mode;
      doc["rms"] = lroundf(frame.rms);
      doc["bpm"] = lroundf(frame.bpm);
      doc["beat"] = frame.beatNumber;
      doc["conf"] = lroundf(frame.beatConfidence * 100.f);
      doc["bass"] = lroundf(frame.bass * 100.f);
      doc["mid"] = lroundf(frame.mid * 100.f);
      doc["treble"] = lroundf(frame.treble * 100.f);
      doc["buildup"] = lroundf(frame.buildupProgress * 100.f);
      doc["vocal"] = lroundf(frame.vocalConfidence * 100.f);
      doc["vocalOn"] = frame.vocalActive;
      doc["trend"] = lroundf(frame.dynamicTrend * 100.f);
      doc["arousal"] = lroundf(frame.moodArousal * 100.f);
      doc["valence"] = lroundf(frame.moodValence * 100.f);
      doc["hits"] = frame.hits;
      doc["clock"] = frame.clockActive;
      doc["aligned"] = frame.barAligned;
      doc["cues"] = showCueCount();
      doc["silent"] = frame.silent;
      doc["locked"] = frame.tempoLocked;
      doc["floor"] = lroundf(frame.activeFloor);
      doc["ref"] = lroundf(frame.activeReference);
      doc["ag"] = frame.autoGainActive;
      String message;
      serializeJson(doc, message);
      client->text(message);
      return;
    }

    if (type == "Slosh") {
      JsonArray g = jsonDoc["g"].as<JsonArray>();
      JsonArray a = jsonDoc["a"].as<JsonArray>();
      const float gx = (g && g.size() >= 3) ? g[0].as<float>() : 0.f;
      const float gy = (g && g.size() >= 3) ? g[1].as<float>() : -1.f;
      const float gz = (g && g.size() >= 3) ? g[2].as<float>() : 0.f;
      const float ax = (a && a.size() >= 3) ? a[0].as<float>() : 0.f;
      const float ay = (a && a.size() >= 3) ? a[1].as<float>() : 0.f;
      const float az = (a && a.size() >= 3) ? a[2].as<float>() : 0.f;
      const float yr = jsonDoc["y"].isNull() ? 0.f : jsonDoc["y"].as<float>();
      updateSloshMotion(gx, gy, gz, ax, ay, az, yr);
      return;
    }
    if (type == "Slosh Impulse") {
      triggerSloshImpulse(jsonDoc["ax"].as<float>(), jsonDoc["ay"].as<float>(),
                          jsonDoc["az"].as<float>(), jsonDoc["swirl"].as<float>());
      return;
    }
    if (type == "Slosh Config") {
      const int fill = jsonDoc["fill"].isNull() ? -1 : jsonDoc["fill"].as<int>();
      const int visc = jsonDoc["viscosity"].isNull() ? -1 : jsonDoc["viscosity"].as<int>();
      const int gain = jsonDoc["gain"].isNull() ? -1 : jsonDoc["gain"].as<int>();
      const int style = jsonDoc["style"].isNull() ? -1 : jsonDoc["style"].as<int>();
      setSloshConfig(fill, visc, gain, style);
      const SloshConfig cfg = getSloshConfig();
      JsonDocument reply;
      reply["type"] = "State";
      JsonObject out = reply["values"].to<JsonObject>();
      out["Slosh Fill"] = String(cfg.fill);
      out["Slosh Viscosity"] = String(cfg.viscosity);
      out["Slosh Gain"] = String(cfg.gain);
      out["Slosh Style"] = String(cfg.style);
      String msg;
      serializeJson(reply, msg);
      sendMessageToClients(msg);
      return;
    }

    if (type == "Tempo Tap") {
      requestTapTempo();
      return;
    }
    if (type == "Tempo Scale") {
      const String v = jsonDoc["value"];
      requestScaleTempo(v == "double" || v == "2");
      return;
    }
    if (type == "Tempo Lock") {
      const String v = jsonDoc["value"];
      requestTempoLock(v == "true" || v == "1");
      return;
    }

    if (type == "Reactor Preset") {
      JsonObject values = jsonDoc["values"].as<JsonObject>();
      if (values.isNull()) return;
      int next[ReactorControlCount] = {};
      bool present[ReactorControlCount] = {};
      for (int i = 0; i < ReactorControlCount; ++i) {
        if (!values[reactorMix[i].key].isNull()) {
          next[i] = values[reactorMix[i].key].as<int>();
          present[i] = true;
        }
      }
      saveReactorPreset(next, present);
      JsonDocument reply;
      reply["type"] = "State";
      JsonObject out = reply["values"].to<JsonObject>();
      for (int i = 0; i < ReactorControlCount; ++i) {
        if (present[i]) out[reactorMix[i].key] = reactorMix[i].value.load();
      }
      String message;
      serializeJson(reply, message);
      sendMessageToClients(message);
      return;
    }

    String value = jsonDoc["value"];  // Get the value
    int mode = RuntimeSettings::frame().mode;
    const bool persist = jsonDoc["persist"].isNull() || jsonDoc["persist"].as<bool>();

    if (persist) {
      broadcastLog("Type: " + type);
      broadcastLog("Value: " + value);
    }

    for (int i = 0; i < ReactorControlCount; ++i) {
      if (type != reactorMix[i].key) continue;
      saveReactorSetting(static_cast<ReactorControl>(i), value.toInt());
      sendMessageToClients(String("{\"type\":\"") + reactorMix[i].key +
                           "\",\"value\":" + reactorMix[i].value.load() + "}");
      return;
    }

    // Act based on the type of message
    if (applyNumericControl(type, value)) {
      // Simple controls share the same read/write descriptor.
    } else if (type == "Lab Engine") {
      client->text("{\"type\":\"Lab Restart\",\"value\":\"FastLED audio engine is always active\"}");
    } else if (type == "Lab Layers") {
      labLayers.store(constrain(value.toInt(),0L,31L));
    } else if (type == "Lab Gain") {
      labGain.store(constrain(value.toInt(),0L,300L));
    } else if (type == "Lab Decay") {
      labDecay.store(constrain(value.toInt(),0L,100L));
    } else if (type == "Lab Speed") {
      labSpeed.store(constrain(value.toInt(),1L,100L));
    } else if (type == "Mode") {
      mode = constrain(value.toInt(), 0L, long(EffectModes::kCount - 1));
      Stage::activate(mode);
      sendMessageToClients("{\"type\":\"Mode\",\"value\":" + String(mode) + "}");
      sendMessageToClients("{\"type\":\"Effect Background Level\",\"value\":\"" + String(mode >= 0 && mode < SpatialRotation::kNumModes ? effectBackgroundLevels[mode] : 0) + "\"}");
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
      const int target = effectTargetMode(jsonDoc);
      if (target >= 0 && target < SpatialRotation::kNumModes)
        effectBackgroundLevels[target] = constrain(value.toInt(), 0L, 255L);
    } else if (type == "Color 1") {
      color1 = hexToCRGB(value);
      if (mode == Stage::Storm) {
        auto step=Stage::configuration(Stage::Storm);
        step[Stage::Primary]=(color1.r<<16)|(color1.g<<8)|color1.b;
        Stage::configure(step);
      }
    } else if (type == "Color 2") {
      color2 = hexToCRGB(value);
      if (mode == Stage::Storm) {
        auto step=Stage::configuration(Stage::Storm);
        step[Stage::Secondary]=(color2.r<<16)|(color2.g<<8)|color2.b;
        Stage::configure(step);
      }
    } else if (type == "Color 3") {
      color3 = hexToCRGB(value);
    } else if (type == "Color 4") {
      color4 = hexToCRGB(value);
    } else if (type == "Segment Count") {
      rotatingSegmentCount = constrain(value.toInt(), 2L, 16L);
      rotatingSegmentCount -= rotatingSegmentCount % 2;
    } else if (type == "FPS Variability") {
      RuntimeSettings::setFpsVariability(66 - constrain(value.toInt(), 0L, 66L));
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
    } else if (type == "Tree Taper Ratio") {
      treeTaperRatio = value.toFloat() / 100.0;
      if (treeTaperRatio < 0.1) treeTaperRatio = 0.1;
      if (treeTaperRatio > 1.0) treeTaperRatio = 1.0;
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
    } else if (type == "Audio Min Amplitude") {
      RuntimeSettings::setAudioMinimum(value.toFloat());
    } else if (type == "Audio Max Amplitude") {
      RuntimeSettings::setAudioMaximum(value.toFloat());
    } else if (type == "Audio Smoothing") {
      RuntimeSettings::setAudioSmoothing(value.toFloat() / 100.0f);
    } else if (type == "Audio Auto Gain") {
      RuntimeSettings::setAudioAutoGain(value == "true" || value == "1");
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
      const int targetMode = effectTargetMode(jsonDoc);
      setModeBaseRotation(targetMode, SpatialRotation::clampDegrees180(value.toInt()), persist);
      if (persist && targetMode == mode) {
        sendMessageToClients("{\"type\":\"Mode Base Rotation\",\"value\":\"" +
                             String(getModeBaseRotation(mode)) + "\"}");
      }
    } else if (type == "Mode Rotation Speed") {
      const int targetMode = effectTargetMode(jsonDoc);
      setModeRotationSpeed(targetMode, SpatialRotation::clampRotationSpeed(value.toInt()), persist);
      if (persist && targetMode == mode) {
        sendMessageToClients("{\"type\":\"Mode Rotation Speed\",\"value\":\"" +
                             String(getModeRotationSpeed(mode)) + "\"}");
      }
    } else if (type == "Reset Mode Rotation") {
      const int targetMode = effectTargetMode(jsonDoc);
      resetModeRotation(targetMode, true);
      if (targetMode == mode) {
        sendMessageToClients("{\"type\":\"Mode Base Rotation\",\"value\":\"" +
                             String(getModeBaseRotation(mode)) + "\"}");
        sendMessageToClients("{\"type\":\"Mode Rotation Speed\",\"value\":\"" +
                             String(getModeRotationSpeed(mode)) + "\"}");
      }
    } else if (const LookControl* control = findLookControl(type)) {
      const int targetMode = effectTargetMode(jsonDoc);
      setEffectField(targetMode, control->field, value.toInt(), persist);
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
      ws_logs.cleanupClients(4);
      Serial.println("Log WebSocket client connected");
    }
  });
  server.addHandler(&ws_logs);

  // Metadata is requested only by the controller page, never during rendering.
  server.on("/performance", HTTP_GET, [](AsyncWebServerRequest* request) {
    const auto metrics = FrameMetrics::snapshot();
    JsonDocument doc;
    doc["frames"] = metrics.frames;
    doc["renderUs"] = metrics.renderUs;
    doc["showUs"] = metrics.showUs;
    doc["frameIntervalMs"] = metrics.frameIntervalMs;
    doc["actualFps"] = metrics.frameIntervalMs ? 1000.f / metrics.frameIntervalMs : 0.f;
    doc["peakRenderUs"] = metrics.peakRenderUs;
    doc["overBudget"] = metrics.overBudget;
    doc["freeHeap"] = ESP.getFreeHeap();
    doc["minFreeHeap"] = ESP.getMinFreeHeap();
    doc["resetReason"] = bootResetReason();
    doc["ledStackFree"] = ledTaskStackFree();
    String json;
    serializeJson(doc, json);
    auto* response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
  });

  server.on("/effect-metadata", HTTP_GET, [](AsyncWebServerRequest* request) {
    JsonDocument doc;
    JsonArray effects = doc.to<JsonArray>();
    for (int id = 0; id < EffectModes::kCount; ++id) {
      const auto& descriptor = EffectModes::descriptors[id];
      JsonObject effect = effects.add<JsonObject>();
      effect["id"] = id;
      effect["name"] = descriptor.name;
      effect["mapping"] = descriptor.mapping == EffectModes::Mapping::Required ? "required" :
                          descriptor.mapping == EffectModes::Mapping::Optional ? "optional" : "none";
      effect["fallback"] = descriptor.fallback == EffectModes::Fallback::Ring ? "ring" :
                           descriptor.fallback == EffectModes::Fallback::Side ? "side" : "standard";
      effect["rotation"] = SpatialRotation::modeSupportsRotation(id);
      effect["direction"] = SpatialRotation::modeSupportsDirection(id);
    }
    String json;
    serializeJson(doc, json);
    auto* response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
  });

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
      ws_chart.cleanupClients(4);
      noteChartPoll();
      Serial.println("Chart WebSocket client connected");
    } else if (type == WS_EVT_DATA) {
      noteChartPoll();
      if (len > 0) {
        const char cmd = char(data[0]);
        if (cmd == 't') { requestTapTempo(); return; }
        if (cmd == 'h') { requestScaleTempo(false); return; }
        if (cmd == 'd') { requestScaleTempo(true); return; }
        if (cmd == 'l') { requestTempoLock(true); return; }
        if (cmd == 'u') { requestTempoLock(false); return; }
      }
      if (client->queueIsFull()) return;
      const bool full = len > 0 && data[0] == 'f';
      const AudioFrame frame = full ? latestAudioMonitor() : latestTelemetry();
      JsonDocument report;
      if (full) {
        const auto audioCfg = RuntimeSettings::audio();
        const int mode = RuntimeSettings::frame().mode;
        report["mode"] = mode;
        report["modeName"] = (mode >= 0 && mode < EffectModes::kCount)
                                 ? EffectModes::descriptors[mode].name
                                 : "Unknown";
        report["rms"] = lroundf(frame.rms);
        report["srms"] = lroundf(frame.smoothRms);
        report["lvl"] = lroundf(frame.level * 100.f);
        report["plvl"] = lroundf(frame.peakLevel * 100.f);
        report["min"] = lroundf(frame.activeFloor);
        report["max"] = lroundf(frame.activeReference);
        report["ag"] = frame.autoGainActive;
        report["sm"] = lroundf(audioCfg.smoothing * 100.f);
        report["hop"] = lroundf(frame.audioHopHz * 10.f) / 10.f;
        report["cpu"] = lroundf(frame.audioCpuMs * 10.f) / 10.f;
        report["bpm"] = lroundf(frame.bpm * 10.f) / 10.f;
        report["beat"] = frame.beatNumber;
        report["bph"] = lroundf(frame.beatPhase * 1000.f);
        report["mph"] = lroundf(frame.measurePhase * 1000.f);
        report["conf"] = lroundf(frame.beatConfidence * 100.f);
        report["tpr"] = lroundf(frame.tempoPeakRatio * 10.f) / 10.f;
        report["tacf"] = lroundf(frame.tempoAcf * 100.f);
        report["tfou"] = lroundf(frame.tempoFourier * 100.f);
        report["locked"] = frame.tempoLocked;
        report["bass"] = lroundf(frame.bass * 100.f);
        report["mid"] = lroundf(frame.mid * 100.f);
        report["treb"] = lroundf(frame.treble * 100.f);
        report["vb"] = lroundf(frame.vibeBass * 100.f);
        report["vm"] = lroundf(frame.vibeMid * 100.f);
        report["vt"] = lroundf(frame.vibeTreble * 100.f);
        report["freq"] = lroundf(frame.dominantFreqHz);
        report["bld"] = lroundf(frame.buildupProgress * 100.f);
        report["drp"] = lroundf(frame.dropImpact * 100.f);
        report["voc"] = lroundf(frame.vocalConfidence * 100.f);
        report["vocOn"] = frame.vocalActive;
        report["trnd"] = lroundf(frame.dynamicTrend * 100.f);
        report["trn"] = lroundf(frame.transientStrength * 100.f);
        report["aro"] = lroundf(frame.moodArousal * 100.f);
        report["val"] = lroundf(frame.moodValence * 100.f);
        report["sil"] = lroundf(frame.silenceSeconds * 10.f) / 10.f;
        report["hits"] = frame.hits;
        report["clock"] = frame.clockActive;
        report["aligned"] = frame.barAligned;
        report["cues"] = showCueCount();
        report["silent"] = frame.silent;
        JsonArray bands = report["b"].to<JsonArray>();
        JsonArray peaks = report["p"].to<JsonArray>();
        for (int i = 0; i < FFT_BANDS; ++i) {
          bands.add(lroundf(frame.bands[i] * 100.f));
          peaks.add(lroundf(frame.bandPeaks[i] * 100.f));
        }
      } else {
        report["rms"] = frame.rms;
        JsonArray levels = report["bands"].to<JsonArray>();
        for (float level : frame.bands) levels.add(lroundf(level * 100));
      }
      String message;
      serializeJson(report, message);
      client->text(message);
    }
  });
  server.addHandler(&ws_chart);
  setupAudioRecorder(server);
  server.on("/record", HTTP_GET, [](AsyncWebServerRequest* request) {
    request->send(LittleFS, "/record.html", "text/html");
  });

  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/index.html", "text/html");
  });
  server.on("/audio", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/audio.html", "text/html");
  });
  server.on("/slosh", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/slosh.html", "text/html");
  });
  server.on("/logs", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/logs.html", "text/html");
  });

  setupRingCalibration();
  setupSpatialMap();
  setupStageWeb();
  server.begin();
}