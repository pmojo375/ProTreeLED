#include "ringCalibration.h"
#include "webSockets.h"
#include <Preferences.h>

namespace {
Preferences prefs;
bool storageReady;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
uint16_t ends[NUM_LEDS];
int count;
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
  for (int i = 0; i < count; ++i) saved.add(ends[i]);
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
  if (!storageReady || (n ? prefs.putBytes("ends", next, n * sizeof(uint16_t)) != n * sizeof(uint16_t)
                          : prefs.isKey("ends") && !prefs.remove("ends"))) {
    request->send(500, "text/plain", "Could not save ring map."); return;
  }
  portENTER_CRITICAL(&lock);
  memcpy(ends, next, n * sizeof(uint16_t));
  count = n;
  stop = 0;
  portEXIT_CRITICAL(&lock);
  invalidateRingMap();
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
  int a = first, b = stop;
  if (millis() - refreshed >= 12000) b = stop = 0;
  portEXIT_CRITICAL(&lock);
  if (b == 0) return false;
  fill_solid(leds, NUM_LEDS, CRGB::Black);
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
  server.on("/rings/state", HTTP_GET, state);
  server.on("/rings/save", HTTP_POST, save);
  server.on("/rings/preview", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!r->hasParam("first", true) || !r->hasParam("end", true)) { r->send(400); return; }
    long a = r->getParam("first", true)->value().toInt();
    long b = r->getParam("end", true)->value().toInt();
    if (!(a == 0 && b == 0) && (a < 0 || a >= b || b > NUM_LEDS)) { r->send(400); return; }
    portENTER_CRITICAL(&lock);
    first = a; stop = b; refreshed = millis();
    portEXIT_CRITICAL(&lock);
    r->send(200, "text/plain", "OK");
  });
  // Register the page last: ESPAsyncWebServer also matches its child paths.
  server.on("/rings", HTTP_GET, [](AsyncWebServerRequest* r) { r->send(LittleFS, "/rings.html", "text/html"); });
}
