#include "ringCalibration.h"
#include "spatialMap.h"
#include "spatialRotation.h"
#include "webSockets.h"
#include <Preferences.h>

namespace {
Preferences prefs;
bool storageReady;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
uint16_t ends[NUM_LEDS];
int count;
uint16_t sideEnds[NUM_LEDS];
int sideCount;
bool sidePreview;
int split;
int first, stop;
uint32_t refreshed;

bool valid(const uint16_t* values, int n) {
  if (n == 0) return true;
  int previous = 0;
  for (int i = 0; i < n; ++i) {
    if (values[i] <= previous || values[i] > NUM_LEDS) return false;
    previous = values[i];
  }
  return previous == NUM_LEDS;
}

void state(AsyncWebServerRequest* request) {
  JsonDocument doc;
  doc["pixels"] = NUM_LEDS;
  JsonArray saved = doc["ends"].to<JsonArray>();
  bool sides = request->url() == "/sides/state";
  int n = sides ? sideCount : count;
  for (int i = 0; i < n; ++i) saved.add(sides ? sideEnds[i] : ends[i]);
  String json;
  serializeJson(doc, json);
  auto response = request->beginResponse(200, "application/json", json);
  response->addHeader("Cache-Control", "no-store");
  request->send(response);
}

void save(AsyncWebServerRequest* request) {
  JsonDocument doc;
  if (!request->hasParam("ends", true) ||
      deserializeJson(doc, request->getParam("ends", true)->value()) ||
      !doc.is<JsonArray>() || doc.size() > NUM_LEDS) {
    request->send(400, "text/plain", "Invalid ring map."); return;
  }
  uint16_t next[NUM_LEDS];
  int n = 0;
  for (JsonVariant v : doc.as<JsonArray>()) {
    if (!v.is<uint16_t>()) { request->send(400); return; }
    next[n++] = v.as<uint16_t>();
  }
  if (!valid(next, n)) { request->send(400, "text/plain", "Rings must cover the strip in order."); return; }
  bool sides = request->url() == "/sides/save";
  const char* key = sides ? "sideEnds" : "ends";
  if (!storageReady || (n ? prefs.putBytes(key, next, n * sizeof(uint16_t)) != n * sizeof(uint16_t)
                          : prefs.isKey(key) && !prefs.remove(key))) {
    request->send(500, "text/plain", "Could not save ring map."); return;
  }
  portENTER_CRITICAL(&lock);
  memcpy(sides ? sideEnds : ends, next, n * sizeof(uint16_t));
  if (sides) sideCount = n;
  else count = n;
  stop = 0;
  portEXIT_CRITICAL(&lock);
  if (!sides) invalidateRingMap();
  request->send(200, "text/plain", "Saved");
}
}

int copyMeasuredEnds(uint16_t* destination) {
  portENTER_CRITICAL(&lock);
  int n = count;
  memcpy(destination, ends, n * sizeof(uint16_t));
  portEXIT_CRITICAL(&lock);
  return n;
}

bool previewCalibration() {
  portENTER_CRITICAL(&lock);
  int a = first, b = stop, mid = split;
  bool sides = sidePreview;
  if (millis() - refreshed >= 12000) b = stop = 0;
  portEXIT_CRITICAL(&lock);
  if (b == 0) return false;
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  if (sides) {
    for (int i = a; i < b; ++i) leds[i] = i < mid ? CRGB(0,100,180) : CRGB(200,78,0);
    leds[b - 1] = CRGB::White;
    return true;
  }
  for (int i = a; i < b; ++i) leds[i] = CRGB(25,25,25);
  leds[a] = CRGB::Green;
  leds[b - 1] = CRGB::Orange;
  return true;
}

void setupRingCalibration() {
  storageReady = prefs.begin("tree-rings", false);
  if (storageReady && prefs.isKey("ends")) {
    size_t bytes = prefs.getBytesLength("ends");
    if (bytes && bytes <= sizeof(ends) && bytes % sizeof(uint16_t) == 0 &&
        prefs.getBytes("ends", ends, bytes) == bytes && valid(ends, bytes / sizeof(uint16_t)))
      count = bytes / sizeof(uint16_t);
  }
  if (storageReady && prefs.isKey("sideEnds")) {
    size_t bytes = prefs.getBytesLength("sideEnds");
    if (bytes && bytes <= sizeof(sideEnds) && bytes % sizeof(uint16_t) == 0 &&
        prefs.getBytes("sideEnds", sideEnds, bytes) == bytes && valid(sideEnds, bytes / sizeof(uint16_t)))
      sideCount = bytes / sizeof(uint16_t);
  }
  server.on("/sides/state", HTTP_GET, state);
  server.on("/sides/save", HTTP_POST, save);
  server.on("/rings/state", HTTP_GET, state);
  server.on("/rings/save", HTTP_POST, save);
  auto preview = [](AsyncWebServerRequest* r) {
    if (!r->hasParam("first", true) || !r->hasParam("end", true)) { r->send(400); return; }
    long a = r->getParam("first", true)->value().toInt();
    long b = r->getParam("end", true)->value().toInt();
    if (!(a == 0 && b == 0) && (a < 0 || a >= b || b > NUM_LEDS)) { r->send(400); return; }
    bool sides = r->url() == "/sides/preview";
    long mid = b;
    if (sides) {
      if (!r->hasParam("split", true)) { r->send(400); return; }
      mid = r->getParam("split", true)->value().toInt();
      if (mid < a || mid > b) { r->send(400); return; }
    }
    portENTER_CRITICAL(&lock);
    sidePreview = sides; split = mid;
    first = a; stop = b; refreshed = millis();
    portEXIT_CRITICAL(&lock);
    r->send(200, "text/plain", "OK");
  };
  server.on("/sides/preview", HTTP_POST, preview);
  server.on("/rings/preview", HTTP_POST, preview);
  server.on("/sides", HTTP_GET, [](AsyncWebServerRequest* r) { r->send(LittleFS, "/rings.html", "text/html"); });
  // Register the page last: ESPAsyncWebServer also matches its child paths.
  server.on("/rings", HTTP_GET, [](AsyncWebServerRequest* r) { r->send(LittleFS, "/rings.html", "text/html"); });
}

int copySideEnds(uint16_t* destination) {
  portENTER_CRITICAL(&lock);
  int n = sideCount;
  memcpy(destination, sideEnds, n * sizeof(uint16_t));
  portEXIT_CRITICAL(&lock);
  return n;
}
