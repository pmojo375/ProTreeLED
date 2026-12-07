#include "runtimeSettings.h"
#include "effectModes.h"
#ifdef TREE_SETTINGS_HOST_TEST
#include <mutex>
using portMUX_TYPE = std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(p) (p)->lock()
#define portEXIT_CRITICAL(p) (p)->unlock()
#else
#include <Arduino.h>
#endif
#include <math.h>

namespace RuntimeSettings {
namespace {
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
Frame frameSettings{0, 30, 0, 255};
Audio audioSettings{80.f, 1500.f, .7f};
int bound(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
float boundFloat(float v, float lo, float hi) { return fminf(hi, fmaxf(lo, v)); }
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
SETTER(setAudioMinimum, audioSettings.minimum, float, boundFloat(value, 0.f, 1000000.f))
SETTER(setAudioMaximum, audioSettings.maximum, float, boundFloat(value, 1.f, 8388607.f))
SETTER(setAudioSmoothing, audioSettings.smoothing, float, boundFloat(value, 0.f, 1.f))
#undef SETTER
}
