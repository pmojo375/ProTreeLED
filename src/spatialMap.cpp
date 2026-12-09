#include "volumetricEffects.h"
#include "liquidSlosh.h"
#include <string.h>
#include <math.h>
#include <WiFi.h>
#include <Preferences.h>
#include "spatialMap.h"
#include "spatialCodec.h"
#include "spatialRotation.h"
#include "webSockets.h"
#include <atomic>
#include <esp_ota_ops.h>

namespace {
constexpr char path[] = "/xyz.t3d", staging[] = "/xyz.tmp";
constexpr size_t mapBytes = 12 + 8 * NUM_LEDS;
SpatialPoint rawPoints[NUM_LEDS];
SpatialPoint points[NUM_LEDS];
SemaphoreHandle_t mapMutex;
std::atomic<bool> mapReady{false};
// Render-task-owned snapshot. Refresh only when the installed map changes.
SpatialPoint renderPoints[NUM_LEDS];
uint32_t mapRevision = 0, renderRevision = 0;
bool renderMapReady = false;
Preferences spatialPrefs;
bool spatialPrefsReady;
std::atomic<int16_t> globalMappingRotation{45};
int16_t savedGlobalMappingRotation = 45;
std::atomic<int16_t> modeBaseRotation[SpatialRotation::kNumModes];
std::atomic<int16_t> modeRotationSpeed[SpatialRotation::kNumModes];
int16_t savedModeBaseRotation[SpatialRotation::kNumModes]{};
int16_t savedModeRotationSpeed[SpatialRotation::kNumModes]{};
EffectLook modeLook[SpatialRotation::kNumModes]{};
EffectLook savedModeLook[SpatialRotation::kNumModes]{};
std::atomic<uint32_t> frameUs{0}, frameCount{0};
AsyncWebServerRequest *writer;
bool uploadComplete;
portMUX_TYPE scanLock = portMUX_INITIALIZER_UNLOCKED;
uint32_t owner, refreshed, sequence, applied;
int scanIndex = -1, scanBrightness;

void rebuildUserFrameLocked() {
  const float deg = float(globalMappingRotation.load());
  const float rad = deg * SpatialRotation::kDegToRad;
  const float c = cosf(rad), sn = sinf(rad);
  for (int i = 0; i < NUM_LEDS; ++i)
    points[i] = SpatialRotation::rotatePointPrepared(rawPoints[i], deg, c, sn);
  ++mapRevision;
}
bool readMap(const char *name, bool install) {
  File f = LittleFS.open(name, "r");
  if (!f || !SpatialCodec::decode(f, NUM_LEDS, install ? rawPoints : nullptr))
    return false;
  if (install)
    rebuildUserFrameLocked();
  return true;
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
      ++mapRevision;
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
void refreshRenderMap() {
  if (!mapMutex) return;
  // Never stall an animation for a flash write or map upload.
  if (xSemaphoreTake(mapMutex, 0) != pdTRUE) return;
  if (renderRevision != mapRevision || renderMapReady != mapReady.load()) {
    renderMapReady = mapReady.load();
    if (renderMapReady) memcpy(renderPoints, points, sizeof(renderPoints));
    renderRevision = mapRevision;
  }
  xSemaphoreGive(mapMutex);
}

// Only the LED task accesses the frame snapshot.
bool spatialPoint(int i, SpatialPoint &out) {
  if (i < 0 || i >= NUM_LEDS || !renderMapReady) return false;
  out = renderPoints[i];
  return out.valid();
}
void recordSpatialFrame(uint32_t us) {
  frameUs = us;
  frameCount++;
}
int getGlobalMappingRotation() { return globalMappingRotation.load(); }
void setGlobalMappingRotation(int degrees, bool persist) {
  const int16_t clamped = int16_t(SpatialRotation::clampDegrees180(degrees));
  if (!mapMutex) {
    globalMappingRotation.store(clamped);
    return;
  }
  xSemaphoreTake(mapMutex, portMAX_DELAY);
  const bool changed = globalMappingRotation.exchange(clamped) != clamped;
  if (mapReady && changed)
    rebuildUserFrameLocked();
  if (persist && spatialPrefsReady && clamped != savedGlobalMappingRotation) {
    if (spatialPrefs.putShort("globalRot", clamped) == sizeof(int16_t))
      savedGlobalMappingRotation = clamped;
  }
  xSemaphoreGive(mapMutex);
}
int getModeBaseRotation(int mode) {
  if (mode < 0 || mode >= SpatialRotation::kNumModes ||
      !SpatialRotation::modeSupportsRotation(mode))
    return 0;
  return modeBaseRotation[mode].load();
}
void setModeBaseRotation(int mode, int degrees, bool persist) {
  if (mode < 0 || mode >= SpatialRotation::kNumModes ||
      !SpatialRotation::modeSupportsRotation(mode))
    return;
  const int16_t clamped = int16_t(SpatialRotation::clampDegrees180(degrees));
  modeBaseRotation[mode].store(clamped);
  if (persist && spatialPrefsReady && mapMutex) {
    xSemaphoreTake(mapMutex, portMAX_DELAY);
    if (savedModeBaseRotation[mode] != clamped) {
      savedModeBaseRotation[mode] = clamped;
      spatialPrefs.putBytes("modeBaseV2", savedModeBaseRotation,
                            sizeof(savedModeBaseRotation));
    }
    xSemaphoreGive(mapMutex);
  }
}
int getModeRotationSpeed(int mode) {
  if (mode < 0 || mode >= SpatialRotation::kNumModes ||
      !SpatialRotation::modeSupportsRotation(mode))
    return 0;
  return modeRotationSpeed[mode].load();
}
void setModeRotationSpeed(int mode, int degPerSec, bool persist) {
  if (mode < 0 || mode >= SpatialRotation::kNumModes ||
      !SpatialRotation::modeSupportsRotation(mode))
    return;
  const int16_t clamped =
      int16_t(SpatialRotation::clampRotationSpeed(degPerSec));
  modeRotationSpeed[mode].store(clamped);
  if (persist && spatialPrefsReady && mapMutex) {
    xSemaphoreTake(mapMutex, portMAX_DELAY);
    if (savedModeRotationSpeed[mode] != clamped) {
      savedModeRotationSpeed[mode] = clamped;
      spatialPrefs.putBytes("modeSpeedV2", savedModeRotationSpeed,
                            sizeof(savedModeRotationSpeed));
    }
    xSemaphoreGive(mapMutex);
  }
}
void resetModeRotation(int mode, bool persist) {
  if (mode < 0 || mode >= SpatialRotation::kNumModes ||
      !SpatialRotation::modeSupportsRotation(mode))
    return;
  setModeBaseRotation(mode, 0, persist);
  setModeRotationSpeed(mode, SpatialRotation::defaultModeRotationSpeed(mode),
                       persist);
}
namespace {
int clampByte(int value, int lo, int hi) {
  if (value < lo)
    return lo;
  if (value > hi)
    return hi;
  return value;
}
} // namespace
EffectLook getEffectLook(int mode) {
  if (mode < 0 || mode >= SpatialRotation::kNumModes)
    return SpatialRotation::defaultEffectLook(0);
  if (!mapMutex)
    return SpatialRotation::defaultEffectLook(mode);
  xSemaphoreTake(mapMutex, portMAX_DELAY);
  EffectLook look = modeLook[mode];
  xSemaphoreGive(mapMutex);
  if (!look.density)
    look = SpatialRotation::defaultEffectLook(mode);
  return look;
}
void setEffectField(int mode, const char *field, int value, bool persist) {
  if (!field || mode < 0 || mode >= SpatialRotation::kNumModes || !mapMutex)
    return;
  xSemaphoreTake(mapMutex, portMAX_DELAY);
  EffectLook look = modeLook[mode];
  if (!look.density)
    look = SpatialRotation::defaultEffectLook(mode);
  bool known = true;
  if (!strcmp(field, "intensity"))
    look.intensity = uint8_t(clampByte(value, 0, 255));
  else if (!strcmp(field, "background"))
    look.background = uint8_t(clampByte(value, 0, 255));
  else if (!strcmp(field, "turbulence"))
    look.turbulence = uint8_t(clampByte(value, 0, 100));
  else if (!strcmp(field, "width"))
    look.width = uint8_t(clampByte(value, 0, 255));
  else if (!strcmp(field, "persistence"))
    look.persistence = uint8_t(clampByte(value, 0, 100));
  else if (!strcmp(field, "density"))
    look.density = uint8_t(clampByte(value, 1, 100));
  else if (!strcmp(field, "audio"))
    look.audio = uint8_t(clampByte(value, 0, 100));
  else if (!strcmp(field, "direction")) {
    if (!SpatialRotation::modeSupportsDirection(mode))
      known = false;
    else
      look.direction = value < 0 ? int8_t(-1) : int8_t(1);
  } else
    known = false;
  if (known) {
    modeLook[mode] = look;
    if (persist && spatialPrefsReady &&
        memcmp(&savedModeLook[mode], &look, sizeof(look)) != 0) {
      savedModeLook[mode] = look;
      spatialPrefs.putBytes("modeLookV2", savedModeLook, sizeof(savedModeLook));
    }
  }
  xSemaphoreGive(mapMutex);
}
void setupSpatialMap() {
  mapMutex = xSemaphoreCreateMutex();
  if (!mapMutex)
    return;
  for (int m = 0; m < SpatialRotation::kNumModes; ++m) {
    const int16_t defSpeed =
        int16_t(SpatialRotation::defaultModeRotationSpeed(m));
    savedModeBaseRotation[m] = 0;
    savedModeRotationSpeed[m] = defSpeed;
    modeBaseRotation[m].store(0);
    modeRotationSpeed[m].store(defSpeed);
    modeLook[m] = savedModeLook[m] = SpatialRotation::defaultEffectLook(m);
  }
  spatialPrefsReady = spatialPrefs.begin("tree-spatial", false);
  if (spatialPrefsReady) {
    const int16_t savedGlobal = int16_t(
        SpatialRotation::clampDegrees180(spatialPrefs.getShort("globalRot", 45)));
    savedGlobalMappingRotation = savedGlobal;
    globalMappingRotation.store(savedGlobal);
    // Read the existing 33/35-entry blobs or the expanded table. Defaults
    // for newly introduced IDs remain intact. Never rewrite on boot.
    auto readPrefix = [&](const char* key, void* target, size_t entrySize) {
      const size_t bytes = spatialPrefs.getBytesLength(key);
      if (bytes != 33 * entrySize &&
          bytes != EffectModes::kLegacySpatialSettingsCount * entrySize &&
          bytes != 43 * entrySize &&
          bytes != SpatialRotation::kNumModes * entrySize) return;
      spatialPrefs.getBytes(key, target, bytes);
    };
    readPrefix("modeBase", savedModeBaseRotation, sizeof(savedModeBaseRotation[0]));
    readPrefix("modeBaseV2", savedModeBaseRotation, sizeof(savedModeBaseRotation[0]));
    readPrefix("modeSpeed", savedModeRotationSpeed, sizeof(savedModeRotationSpeed[0]));
    readPrefix("modeSpeedV2", savedModeRotationSpeed, sizeof(savedModeRotationSpeed[0]));
    readPrefix("modeLook", savedModeLook, sizeof(savedModeLook[0]));
    readPrefix("modeLookV2", savedModeLook, sizeof(savedModeLook[0]));
    for (int m = 0; m < SpatialRotation::kNumModes; ++m) {
      savedModeBaseRotation[m] = SpatialRotation::clampDegrees180(savedModeBaseRotation[m]);
      savedModeRotationSpeed[m] = SpatialRotation::clampRotationSpeed(savedModeRotationSpeed[m]);
      modeBaseRotation[m].store(savedModeBaseRotation[m]);
      modeRotationSpeed[m].store(savedModeRotationSpeed[m]);
      EffectLook look = savedModeLook[m];
      if (!look.density) look = SpatialRotation::defaultEffectLook(m);
      look.turbulence = uint8_t(clampByte(look.turbulence, 0, 100));
      look.persistence = uint8_t(clampByte(look.persistence, 0, 100));
      look.density = uint8_t(clampByte(look.density, 1, 100));
      look.audio = uint8_t(clampByte(look.audio, 0, 100));
      look.direction = look.direction < 0 ? int8_t(-1) : int8_t(1);
      savedModeLook[m] = modeLook[m] = look;
    }
  }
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
    d["valid"] = mapReady.load();
    d["rotation"] = getGlobalMappingRotation();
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
  server.on("/xyz-rotation", HTTP_POST, [](AsyncWebServerRequest *r) {
    long rot;
    if (!integer(r, "rotation", -180, 180, rot)) {
      r->send(400, "text/plain", "Rotation must be an integer from -180 to 180.");
      return;
    }
    bool persist = true;
    if (r->hasParam("persist", true)) {
      String p = r->getParam("persist", true)->value();
      persist = !(p == "0" || p == "false");
    }
    setGlobalMappingRotation(int(rot), persist);
    if (persist) {
      sendMessageToClients("{\"type\":\"Global Mapping Rotation\",\"value\":\"" +
                           String(getGlobalMappingRotation()) + "\"}");
    }
    JsonDocument d;
    d["rotation"] = getGlobalMappingRotation();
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

namespace {
portMUX_TYPE sloshLock = portMUX_INITIALIZER_UNLOCKED;
struct SloshShared {
  float gx, gy, gz;
  float ax, ay, az;
  float yawRate;
  uint32_t lastMotionMs;
  float impAx, impAy, impAz, impSwirl;
  bool hasImpulse;
  int fill;
  int viscosity;
  int gain;
  int style;
};
SloshShared sloshShared = {0.f, -1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0u,
                           0.f, 0.f, 0.f, 0.f, false, 50, 22, 100, 0};
}  // namespace

void updateSloshMotion(float gx, float gy, float gz, float ax, float ay, float az, float yawRate) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&sloshLock);
  sloshShared.gx = gx;
  sloshShared.gy = gy;
  sloshShared.gz = gz;
  sloshShared.ax = ax;
  sloshShared.ay = ay;
  sloshShared.az = az;
  sloshShared.yawRate = yawRate;
  sloshShared.lastMotionMs = now ? now : 1;
  portEXIT_CRITICAL(&sloshLock);
}

void triggerSloshImpulse(float ax, float ay, float az, float swirl) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&sloshLock);
  sloshShared.impAx += ax;
  sloshShared.impAy += ay;
  sloshShared.impAz += az;
  sloshShared.impSwirl += swirl;
  sloshShared.hasImpulse = true;
  sloshShared.lastMotionMs = now ? now : 1;
  portEXIT_CRITICAL(&sloshLock);
}

void setSloshConfig(int fill, int viscosity, int gain, int style) {
  portENTER_CRITICAL(&sloshLock);
  if (fill >= 0) sloshShared.fill = fill < 15 ? 15 : (fill > 85 ? 85 : fill);
  if (viscosity >= 0) sloshShared.viscosity = viscosity > 100 ? 100 : viscosity;
  if (gain >= 0) sloshShared.gain = gain < 20 ? 20 : (gain > 200 ? 200 : gain);
  if (style >= 0) sloshShared.style = style > 4 ? 4 : style;
  portEXIT_CRITICAL(&sloshLock);
}

SloshConfig getSloshConfig() {
  SloshConfig cfg;
  portENTER_CRITICAL(&sloshLock);
  cfg.fill = sloshShared.fill;
  cfg.viscosity = sloshShared.viscosity;
  cfg.gain = sloshShared.gain;
  cfg.style = sloshShared.style;
  portEXIT_CRITICAL(&sloshLock);
  return cfg;
}

int rotatingSegmentCount = 4;
void renderSpatial(int selected, const AudioFrame &audio, uint32_t elapsed) {
  static SpatialEffects effects;
  static VolumetricEffects volume;
  static LiquidSlosh slosh;
  static SpatialRotation::RotationTracker volumeRotation;
  static int lastVolumeMode = -1;
  static uint32_t lastSloshMs = 0;

  if (selected == 43) {
    lastVolumeMode = -1;
    const uint32_t now = millis();
    const float dt = lastSloshMs ? fminf(0.08f, fmaxf(0.004f, float(uint32_t(now - lastSloshMs)) * 0.001f))
                                 : 0.033f;
    lastSloshMs = now ? now : 1;

    SloshShared snap;
    portENTER_CRITICAL(&sloshLock);
    snap = sloshShared;
    sloshShared.impAx = 0.f;
    sloshShared.impAy = 0.f;
    sloshShared.impAz = 0.f;
    sloshShared.impSwirl = 0.f;
    sloshShared.hasImpulse = false;
    portEXIT_CRITICAL(&sloshLock);

    if (snap.hasImpulse) {
      slosh.triggerImpulse(snap.impAx, snap.impAy, snap.impAz, snap.impSwirl);
    }
    SloshInput in;
    in.gx = snap.gx;
    in.gy = snap.gy;
    in.gz = snap.gz;
    in.ax = snap.ax;
    in.ay = snap.ay;
    in.az = snap.az;
    in.yawRate = snap.yawRate;
    in.fillLevel = snap.fill * 0.01f;
    in.viscosity = snap.viscosity * 0.01f;
    in.gain = snap.gain * 0.01f;
    in.style = uint8_t(snap.style);
    in.active = snap.lastMotionMs != 0 && uint32_t(now - snap.lastMotionMs) < 4000;
    slosh.advance(dt, in);

    if (!renderMapReady) {
      fill_solid(leds, NUM_LEDS, CRGB::Black);
      return;
    }

    CRGB deepColor, surfColor, foamColor;
    switch (snap.style) {
      case 1:  // Champagne Fizz
        deepColor = CRGB(184, 102, 10);
        surfColor = CRGB(255, 214, 96);
        foamColor = CRGB(255, 248, 224);
        break;
      case 2:  // Neon Slime
        deepColor = CRGB(8, 110, 32);
        surfColor = CRGB(56, 255, 72);
        foamColor = CRGB(210, 255, 216);
        break;
      case 3:  // Molten Lava
        deepColor = CRGB(148, 12, 0);
        surfColor = CRGB(255, 80, 0);
        foamColor = CRGB(255, 228, 110);
        break;
      case 4:  // Custom Colors
        deepColor = color1;
        surfColor = color2;
        foamColor = blend(color2, CRGB::White, 180);
        break;
      default:  // 0: Ocean Water
        deepColor = CRGB(0, 56, 178);
        surfColor = CRGB(0, 216, 255);
        foamColor = CRGB(228, 250, 255);
        break;
    }

    const EffectLook look = getEffectLook(selected);
    const float baseRad = float(getModeBaseRotation(selected)) * SpatialRotation::kDegToRad;
    const float rc = cosf(baseRad), rs = sinf(baseRad);
    CRGB background = effectBackgroundColor;
    background.nscale8(effectBackgroundLevels[selected]);

    for (int i = 0; i < NUM_LEDS; ++i) {
      if (!renderPoints[i].valid()) {
        leds[i] = CRGB::Black;
        continue;
      }
      const float rx = renderPoints[i].x * rc - renderPoints[i].z * rs;
      const float rz = renderPoints[i].x * rs + renderPoints[i].z * rc;
      const SloshSample s = slosh.sample(rx, renderPoints[i].y, rz);
      CRGB pixel = deepColor;
      pixel.nscale8(s.body);
      if (s.surface) {
        CRGB surf = surfColor;
        surf.nscale8(s.surface);
        pixel = blend(pixel, surf, s.surface);
      }
      if (s.foam) {
        CRGB fm = foamColor;
        fm.nscale8(s.foam);
        pixel += fm;
      }
      if (s.drop) {
        CRGB dr = blend(surfColor, foamColor, 160);
        dr.nscale8(s.drop);
        pixel += dr;
      }
      pixel.nscale8(look.intensity);
      leds[i] = pixel | background;
    }
    return;
  }
  lastSloshMs = 0;

  const bool newEffect = EffectModes::volumetric(selected);
  const EffectLook look = getEffectLook(selected);
  const float direction = look.direction < 0 ? -1.f : 1.f;
  const float audioGain = look.audio / 50.f;
  const float bassEnergy = fminf(1.5f,
      (audio.bass * 0.72f + fmaxf(0.f, audio.vibeBass - 0.5f) * 0.38f) * audioGain);
  const bool beatHit = !audio.silent && audioGain > 0.01f &&
      (audio.hits & (AudioHitKick | AudioHitBeat | AudioHitBassSpike));
  if (newEffect) {
    const bool entering = lastVolumeMode != selected;
    const float angle = volumeRotation.advance(elapsed, float(getModeBaseRotation(selected)),
        float(getModeRotationSpeed(selected)) * direction, entering) * SpatialRotation::kDegToRad;
    volume.advance(selected, elapsed * .001f, ringSpeed / 5.f, direction, angle,
        look.width / 16.f, look.turbulence / 40.f, look.persistence / 45.f,
        look.density / 100.f, bassEnergy);
    lastVolumeMode = selected;
  } else {
    lastVolumeMode = -1;
    effects.advance(selected, elapsed, ringSpeed, 16,
                    bassEnergy,
                    shockwaveSensitivity, float(getModeBaseRotation(selected)),
                    float(getModeRotationSpeed(selected)), direction,
                    look.turbulence / 40.f, fmaxf(.05f, look.width / 16.f),
                    fmaxf(.05f, look.persistence / 45.f),
                    fmaxf(.05f, look.density / 100.f), rotatingSegmentCount, beatHit);
  }
  if (!renderMapReady) {
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    return;
  }
  CRGB wash = color1;
  wash.nscale8(look.background);
  CRGB background = effectBackgroundColor;
  background.nscale8(selected == 33 ? 0 : effectBackgroundLevels[selected]);
  for (int i = 0; i < NUM_LEDS; ++i) {
    if (!renderPoints[i].valid()) {
      leds[i] = CRGB::Black;
      continue;
    }
    const auto levels = newEffect ? volume.sample(renderPoints[i]) : effects.sample(renderPoints[i]);
    CRGB primary = color1,
         secondary = color2;
    primary.nscale8(levels.first);
    secondary.nscale8(levels.second);
    primary.nscale8(look.intensity);
    secondary.nscale8(look.intensity);
    CRGB pixel = primary + secondary;
    if (look.background) {
      pixel += wash;
    }
    leds[i] = pixel | background;  // FastLED takes the maximum of each channel.
  }
}
