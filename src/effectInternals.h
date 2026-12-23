#pragma once
#include "ledFunctions.h"
#include "spatialMap.h"
#include "stage.h"

extern CRGBPalette16 currentPalette;

namespace EffectInternals {
inline float motionFrames(uint32_t elapsedMs) {
  return (elapsedMs * 30.0f / 1000.0f) * (ringSpeed / 5.0f);
}
inline float effectDirection(int mode) {
  return Stage::look(mode).direction < 0 ? -1.0f : 1.0f;
}
}
