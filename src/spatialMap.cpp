#include <WiFi.h>
#include "spatialMap.h"
#include "spatialCodec.h"
#include "webSockets.h"
#include <atomic>
#include <esp_ota_ops.h>

namespace {
constexpr char path[] = "/xyz.t3d", staging[] = "/xyz.tmp";
constexpr size_t mapBytes = 12 + 8 * NUM_LEDS;
SpatialPoint points[NUM_LEDS];
SemaphoreHandle_t mapMutex;
bool mapReady;
std::atomic<uint32_t> frameUs{0}, frameCount{0};
AsyncWebServerRequest *writer;
bool uploadComplete;
portMUX_TYPE scanLock = portMUX_INITIALIZER_UNLOCKED;
uint32_t owner, refreshed, sequence, applied;
int scanIndex = -1, scanBrightness;

bool readMap(const char *name, bool install) {
  File f = LittleFS.open(name, "r");
  return f && SpatialCodec::decode(f, NUM_LEDS, install ? points : nullptr);
}
bool integer(AsyncWebServerRequest *r, const char *key, long lo, long hi,
             long &value) {
  if (!r->hasParam(key, true))
    return false;
  String s = r->getParam(key, true)->value();
  char *end;
  value = strtol(s.c_str(), &end, 10);
  return s.length() && !*end && value >= lo && value <= hi;
}
void command(AsyncWebServerRequest *r) {
  long token, index, level;
  if (!integer(r, "owner", 1, INT32_MAX, token) ||
      !integer(r, "index", -2, NUM_LEDS - 1, index) ||
      !integer(r, "brightness", 1, 255, level)) {
    r->send(400);
    return;
  }
  portENTER_CRITICAL(&scanLock);
  bool busy = owner && owner != uint32_t(token) && millis() - refreshed < 8000;
  if (!busy) {
    owner = index == -2 ? 0 : token;
    scanIndex = index;
    scanBrightness = level;
    refreshed = millis();
    ++sequence;
  }
  uint32_t seq = sequence;
  portEXIT_CRITICAL(&scanLock);
  if (busy) {
    r->send(409, "text/plain", "Another phone is scanning.");
    return;
  }
  r->send(200, "text/plain", String(seq));
}
void finishUpload(AsyncWebServerRequest *r) {
  if (writer != r) {
    r->send(409);
    return;
  }
  r->_tempFile.close();
  bool valid = uploadComplete && readMap(staging, false);
  int code = 400;
  if (valid) {
    xSemaphoreTake(mapMutex, portMAX_DELAY);
    if (LittleFS.rename(staging, path)) {
      mapReady = readMap(path, true);
      code = mapReady ? 200 : 500;
    } else
      code = 507;
    xSemaphoreGive(mapMutex);
  }
  LittleFS.remove(staging);
  writer = nullptr;
  r->send(code, "text/plain",
          code == 200 ? "Saved" : "Map write or validation failed.");
}
void upload(AsyncWebServerRequest *r, String, size_t index, uint8_t *data,
            size_t len, bool final) {
  if (!index && !writer) {
    writer = r;
    uploadComplete = false;
    r->_tempFile = LittleFS.open(staging, "w");
    r->onDisconnect([r]() {
      if (writer == r) {
        r->_tempFile.close();
        LittleFS.remove(staging);
        writer = nullptr;
      }
    });
  }
  if (writer != r || !r->_tempFile)
    return;
  if (index != r->_tempFile.position() || index + len > mapBytes ||
      r->_tempFile.write(data, len) != len) {
    r->_tempFile.close();
    uploadComplete = false;
    return;
  }
  uploadComplete = final && index + len == mapBytes;
}
} // namespace
bool showScanLed() {
  portENTER_CRITICAL(&scanLock);
  if (millis() - refreshed >= 8000)
    owner = 0;
  bool active = owner != 0, changed = applied != sequence;
  int i = scanIndex, level = scanBrightness;
  uint32_t seq = sequence;
  portEXIT_CRITICAL(&scanLock);
  if (active && changed) {
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    if (i >= 0)
      leds[i] = CRGB::White;
    FastLED.setBrightness(level);
    FastLED.show();
    portENTER_CRITICAL(&scanLock);
    applied = seq;
    portEXIT_CRITICAL(&scanLock);
  }
  return active;
}
bool spatialPoint(int i, SpatialPoint &out) {
  if (i < 0 || i >= NUM_LEDS || !mapMutex)
    return false;
  xSemaphoreTake(mapMutex, portMAX_DELAY);
  bool ok = mapReady && points[i].valid();
  if (mapReady)
    out = points[i];
  xSemaphoreGive(mapMutex);
  return ok;
}
void recordSpatialFrame(uint32_t us) {
  frameUs = us;
  frameCount++;
}
void setupSpatialMap() {
  mapMutex = xSemaphoreCreateMutex();
  if (!mapMutex)
    return;
  LittleFS.remove(staging);
  mapReady = readMap(path, true);
  server.on("/xyz-command", HTTP_POST, command);
  server.on("/xyz-ack", HTTP_GET, [](AsyncWebServerRequest *r) {
    portENTER_CRITICAL(&scanLock);
    uint32_t seq = applied;
    portEXIT_CRITICAL(&scanLock);
    r->send(200, "text/plain", String(seq));
  });
  server.on("/xyz-state", HTTP_GET, [](AsyncWebServerRequest *r) {
    const esp_partition_t *slot = esp_ota_get_next_update_partition(nullptr);
    JsonDocument d;
    d["device"] = WiFi.macAddress();
    d["pixels"] = NUM_LEDS;
    d["valid"] = mapReady;
    d["heap"] = ESP.getFreeHeap();
    d["minHeap"] = ESP.getMinFreeHeap();
    d["firmware"] = ESP.getSketchSize();
    d["otaSlot"] = slot ? slot->size : 0;
    d["fsTotal"] = LittleFS.totalBytes();
    d["fsFree"] = LittleFS.totalBytes() - LittleFS.usedBytes();
    d["frameUs"] = frameUs.load();
    d["frames"] = frameCount.load();
    d["uptimeMs"] = millis();
    String json;
    serializeJson(d, json);
    r->send(200, "application/json", json);
  });
  server.on("/xyz-file", HTTP_GET, [](AsyncWebServerRequest *r) {
    if (mapReady)
      r->send(LittleFS, path, "application/octet-stream");
    else
      r->send(404);
  });
  server.on("/xyz-save", HTTP_POST, finishUpload, upload);
  server.on("/xyz-clear", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (writer) {
      r->send(409);
      return;
    }
    xSemaphoreTake(mapMutex, portMAX_DELAY);
    bool ok = !LittleFS.exists(path) || LittleFS.remove(path);
    if (ok)
      mapReady = false;
    xSemaphoreGive(mapMutex);
    r->send(ok ? 200 : 500);
  });
  server.on("/mapping", HTTP_GET, [](AsyncWebServerRequest *r) {
    r->send(LittleFS, "/mapping.html", "text/html");
  });
  for (const char *name : {"/spatial-core.mjs", "/mapping.mjs"}) {
    server.on(name, HTTP_GET, [name](AsyncWebServerRequest *r) {
      // AsyncFileResponse streams the plain file or its .gz sibling.
      r->send(LittleFS, name, "text/javascript");
    });
  }
}

void renderSpatial(int selected, const AudioFrame &audio, uint32_t elapsed) {
  static SpatialEffects effects;
  effects.advance(selected, elapsed, ringSpeed, fadeAmount,
                  (audio.bands[0] + audio.bands[1]) * .5f, shockwaveSensitivity);
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  if (!mapMutex || !xSemaphoreTake(mapMutex, 0))
    return;
  for (int i = 0; mapReady && i < NUM_LEDS; ++i) {
    const auto levels = effects.sample(points[i]);
    CRGB primary = selected == 27 ? CRGB(150, 205, 255) : color1,
         secondary = color2;
    primary.nscale8(levels.first);
    secondary.nscale8(levels.second);
    leds[i] = primary + secondary;
  }
  xSemaphoreGive(mapMutex);
}
