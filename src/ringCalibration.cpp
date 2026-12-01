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

void drawSideEffect(bool zipper, uint32_t elapsedMs, bool entering) {
  static uint16_t boundaries[2 * NUM_LEDS];
  portENTER_CRITICAL(&lock);
  int n = sideCount;
  memcpy(boundaries, sideEnds, n * sizeof(uint16_t));
  portEXIT_CRITICAL(&lock);
  // Until calibrated, split each existing wrap at its midpoint.
  if (!n) {
    for (int r = 0; r < getRingCount(); ++r) {
      int start = getFirstLEDInRing(r), length = getLEDsInRing(r);
      boundaries[n++] = start + (length + 1) / 2;
      boundaries[n++] = start + length;
    }
  }
  if (!n) return;
  static float phase = 0;
  static SpatialRotation::RotationTracker rot;
  const int modeId = zipper ? 24 : 23;
  const EffectLook look = getEffectLook(modeId);
  const float dir = look.direction < 0 ? -1.0f : 1.0f;
  const float totalDeg = rot.advance(
      elapsedMs, float(getModeBaseRotation(modeId)),
      float(getModeRotationSpeed(modeId)) * dir, entering);
  const float rad = totalDeg * SpatialRotation::kDegToRad;
  const float cosR = cosf(rad), sinR = sinf(rad);
  float span = zipper ? n : 1;
  float step = elapsedMs * 0.001f * (zipper ? (1 + ringSpeed * 0.5f) : (0.15f + ringSpeed * 0.045f));
  phase = fmodf(phase + dir * step, span);
  if (phase < 0) phase += span;
  uint8_t swap = sin8(uint8_t(phase * (zipper ? 1 : 255)));
  const float trailLen = fmaxf(0.4f, 3.0f * (look.persistence / 45.0f));
  int start = 0;
  for (int h = 0; h < n; ++h) {
    CRGB light;
    if (zipper) {
      float trail = fmodf(phase - h + n, span);
      float glow = fmaxf(0, 1 - trail / trailLen);
      light = h % 2 ? color2 : color1;
      light.nscale8(uint8_t(ringIntensity * glow * glow));
    } else {
      light = blend(color1, color2, h % 2 ? 255 - swap : swap);
      light.nscale8(ringIntensity);
    }
    if (boundaries[h] > start) fill_solid(&leds[start], boundaries[h] - start, light);
    start = boundaries[h];
  }
  const int spatialRings = max(1, n / 2);
  const float spatialSpan = float(spatialRings * 2);
  const float spatialPhase = zipper ? fmodf(phase, spatialSpan) : 0.0f;
  for (int i = 0; i < NUM_LEDS; ++i) {
    SpatialPoint p{};
    if (!spatialPoint(i, p)) continue;
    const bool rightSide = (p.x * cosR - p.z * sinR) >= 0.0f;
    CRGB light;
    if (zipper) {
      const int r = min(spatialRings - 1, max(0, int(constrain(p.height(), 0.0f, 1.0f) * spatialRings)));
      const int h = r * 2 + (rightSide ? 1 : 0);
      const float trail = fmodf(spatialPhase - h + spatialSpan, spatialSpan);
      const float glow = fmaxf(0, 1 - trail / trailLen);
      light = rightSide ? color2 : color1;
      light.nscale8(uint8_t(ringIntensity * glow * glow));
    } else {
      light = blend(color1, color2, rightSide ? 255 - swap : swap);
      light.nscale8(ringIntensity);
    }
    leds[i] = light;
  }
}
