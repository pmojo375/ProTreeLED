#include "runtimeSettings.h"
#include "effectModes.h"
#if defined(TREE_SETTINGS_HOST_TEST) && defined(__wasi__)
#include <Arduino.h>  // Single-threaded simulator host provides no-op critical sections.
#elif defined(TREE_SETTINGS_HOST_TEST)
#include <mutex>
using portMUX_TYPE = std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(p) (p)->lock()
#define portEXIT_CRITICAL(p) (p)->unlock()
#else
#include <Arduino.h>
#include <Preferences.h>
#endif
#include <math.h>

namespace RuntimeSettings {
namespace {
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
Frame frameSettings{0, 30, 0, 255};
Audio audioSettings{80.f, 1500.f, .7f, true};
int bound(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
float boundFloat(float v, float lo, float hi) { return fminf(hi, fmaxf(lo, v)); }

void persistAudioFloat(const char* key, float value) {
#ifndef TREE_SETTINGS_HOST_TEST
  Preferences prefs;
  if (prefs.begin("audio-cfg", false)) {
    prefs.putFloat(key, value);
    prefs.end();
  }
#else
  (void)key;
  (void)value;
#endif
}

void persistAudioBool(const char* key, bool value) {
#ifndef TREE_SETTINGS_HOST_TEST
  Preferences prefs;
  if (prefs.begin("audio-cfg", false)) {
    prefs.putBool(key, value);
    prefs.end();
  }
#else
  (void)key;
  (void)value;
#endif
}
}
Frame frame() {
  portENTER_CRITICAL(&lock);
  const Frame copy = frameSettings;
  portEXIT_CRITICAL(&lock);
  return copy;
}
Audio audio() {
  portENTER_CRITICAL(&lock);
  const Audio copy = audioSettings;
  portEXIT_CRITICAL(&lock);
  return copy;
}
void replaceMode(int expected, int value) {
  portENTER_CRITICAL(&lock);
  if (frameSettings.mode == expected && EffectModes::valid(value)) frameSettings.mode = value;
  portEXIT_CRITICAL(&lock);
}
void loadAudioSettings() {
#ifndef TREE_SETTINGS_HOST_TEST
  Preferences prefs;
  if (!prefs.begin("audio-cfg", true)) return;
  const float minVal = boundFloat(prefs.getFloat("min", 80.f), 0.f, 1000000.f);
  const float maxVal = boundFloat(prefs.getFloat("max", 1500.f), 1.f, 8388607.f);
  const float smoothVal = boundFloat(prefs.getFloat("smooth", .7f), 0.f, 1.f);
  const bool autoGainVal = prefs.getBool("autoGain", true);
  prefs.end();
  portENTER_CRITICAL(&lock);
  audioSettings.minimum = minVal;
  audioSettings.maximum = maxVal;
  audioSettings.smoothing = smoothVal;
  audioSettings.autoGain = autoGainVal;
  portEXIT_CRITICAL(&lock);
#endif
}
#define SETTER(NAME, FIELD, TYPE, EXPR) \
void NAME(TYPE value) { \
  const auto next = (EXPR); \
  portENTER_CRITICAL(&lock); \
  FIELD = next; \
  portEXIT_CRITICAL(&lock); \
}
SETTER(setMode, frameSettings.mode, int, bound(value, 0, EffectModes::kCount - 1))
SETTER(setFps, frameSettings.fps, int, bound(value, 1, 66))
SETTER(setFpsVariability, frameSettings.fpsVariability, int, bound(value, 0, 66))
SETTER(setBrightness, frameSettings.brightness, int, bound(value, 0, 255))
#undef SETTER

void setAudioMinimum(float value) {
  const float next = boundFloat(value, 0.f, 1000000.f);
  bool changed = false;
  portENTER_CRITICAL(&lock);
  if (audioSettings.minimum != next) { audioSettings.minimum = next; changed = true; }
  portEXIT_CRITICAL(&lock);
  if (changed) persistAudioFloat("min", next);
}
void setAudioMaximum(float value) {
  const float next = boundFloat(value, 1.f, 8388607.f);
  bool changed = false;
  portENTER_CRITICAL(&lock);
  if (audioSettings.maximum != next) { audioSettings.maximum = next; changed = true; }
  portEXIT_CRITICAL(&lock);
  if (changed) persistAudioFloat("max", next);
}
void setAudioSmoothing(float value) {
  const float next = boundFloat(value, 0.f, 1.f);
  bool changed = false;
  portENTER_CRITICAL(&lock);
  if (audioSettings.smoothing != next) { audioSettings.smoothing = next; changed = true; }
  portEXIT_CRITICAL(&lock);
  if (changed) persistAudioFloat("smooth", next);
}
void setAudioAutoGain(bool enabled) {
  bool changed = false;
  portENTER_CRITICAL(&lock);
  if (audioSettings.autoGain != enabled) { audioSettings.autoGain = enabled; changed = true; }
  portEXIT_CRITICAL(&lock);
  if (changed) persistAudioBool("autoGain", enabled);
}
}
