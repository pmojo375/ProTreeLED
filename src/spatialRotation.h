#pragma once
#include "spatialEffects.h"
#include "effectModes.h"
#include <math.h>
#include <stdint.h>

namespace SpatialRotation {

// Persisted spatial preference layout; not the total effect count.
constexpr int kNumModes = EffectModes::kCount;
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kDegToAngle16 = 65536.0f / 360.0f;

inline int clampDegrees180(int degrees) {
  if (degrees < -180)
    return -180;
  if (degrees > 180)
    return 180;
  return degrees;
}

inline int clampRotationSpeed(int degPerSec) {
  if (degPerSec < -180)
    return -180;
  if (degPerSec > 180)
    return 180;
  return degPerSec;
}

inline bool modeSupportsRotation(int mode) {
  switch (mode) {
  case 3:  // Candy Cane
  case 4:  // Rising Sparkles
  case 6:  // Fire / smoke
  case 9:  // Aurora Borealis
  case 10: // Spiral Rings
  case 11: // Expanding Rings
  case 12: // Chasing Rings
  case 13: // Gradient Rings
  case 15: // Wave Rings
  case 19: // FFT Equalizer
  case 20: // Audio Color Spectrum
  case 21: // Snowfall
  case 22: // Bass Ripples
  case 23: // Side Swap
  case 24: // Zipper Chase
  case 25: // Double Helix
  case 26: // Rotating Plane
  case 27: // Spatial Snowfall
  case 28: // Spatial Fireworks
  case 29: // Audio Shockwave
  case 30: // Windy
  case 31: // Tornado
  case 32: // Rain
  case 33: // Rotating Segments
  case 38: case 39: case 40: case 41: case 42: case 43:
    return true;
  default:
    return false;
  }
}

inline bool modeSupportsDirection(int mode) {
  return mode == 1 || mode == 34 || modeSupportsRotation(mode);
}

// Per-mode look. Scales are chosen so the defaults reproduce the previous look:
// width 16, turbulence 40, persistence 45, density 100, audio 50, direction +1.
struct EffectLook {
  uint8_t intensity;
  uint8_t background;
  uint8_t turbulence;
  uint8_t width;
  uint8_t persistence;
  uint8_t density;
  uint8_t audio;
  int8_t direction;
};

inline EffectLook defaultEffectLook(int mode) {
  EffectLook look{255, 0, 40, 16, 45, 100, 50, 1};
  if (mode == 0 || mode == 5)
    look.background = 255;
  if (mode == 30 || mode == 31)
    look.background = 22;
  return look;
}

inline int defaultModeRotationSpeed(int mode) {
  switch (mode) {
  case 3:  // Candy Cane
    return 15;
  case 10: // Spiral Rings
    return 30;
  case 25: // Double Helix
    return 50;
  case 26: // Rotating Plane
    return 55;
  case 31: // Tornado
    return 70;
  case 33: // Rotating Segments
    return 35;
  default:
    return 0;
  }
}

inline uint16_t angleOffset16(float degrees) {
  return uint16_t(int32_t(lroundf(degrees * kDegToAngle16)));
}

// Rotate a valid point around the vertical Y axis. Used both to align raw map
// coordinates into the user frame (global offset) and to orient per-mode
// patterns in that frame (+degrees moves features Front -> Right -> Back -> Left).
inline SpatialPoint rotatePointPrepared(const SpatialPoint &p, float degrees, float c, float s) {
  if (!p.valid() || degrees == 0.0f)
    return p;
  SpatialPoint out = p;
  const float rx = p.x * c - p.z * s;
  const float rz = p.x * s + p.z * c;
  out.x = int16_t(fmaxf(-32767.0f, fminf(32767.0f, lroundf(rx))));
  out.z = int16_t(fmaxf(-32767.0f, fminf(32767.0f, lroundf(rz))));
  out.angle = uint16_t(int32_t(p.angle) + int32_t(lroundf(degrees * kDegToAngle16)));
  return out;
}

inline SpatialPoint rotatePoint(const SpatialPoint &p, float degrees) {
  const float rad = degrees * kDegToRad;
  return rotatePointPrepared(p, degrees, cosf(rad), sinf(rad));
}

struct RotationTracker {
  float phaseDeg = 0.0f;

  // Resetting on mode entry or speed == 0 ensures static patterns align
  // directly with baseDeg in the user frame.
  float advance(uint32_t elapsedMs, float baseDeg, float speedDegPerSec,
                bool reset = false) {
    if (reset || speedDegPerSec == 0.0f) {
      phaseDeg = 0.0f;
    } else {
      const float dt = fminf(elapsedMs * 0.001f, 0.2f);
      phaseDeg = fmodf(phaseDeg + dt * speedDegPerSec, 360.0f);
    }
    return baseDeg + phaseDeg;
  }
};

} // namespace SpatialRotation
