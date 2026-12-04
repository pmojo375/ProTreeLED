#pragma once
#include "spatialEffects.h"
#include <math.h>
#include <stdint.h>

namespace SpatialRotation {

constexpr int kNumModes = 36;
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
  case 9:  // Aurora Borealis
  case 10: // Spiral Rings
  case 13: // Gradient Rings
  case 15: // Wave Rings
  case 19: // FFT Equalizer
  case 20: // Audio Color Spectrum
  case 23: // Side Swap
  case 24: // Zipper Chase
  case 25: // Double Helix
  case 26: // Rotating Plane
  case 30: // Windy
  case 31: // Tornado
  case 33: // Rotating Segments
  case 35: // Smiley
    return true;
  default:
    return false;
  }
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
inline SpatialPoint rotatePoint(const SpatialPoint &p, float degrees) {
  if (!p.valid() || degrees == 0.0f)
    return p;
  SpatialPoint out = p;
  const float rad = degrees * kDegToRad;
  const float c = cosf(rad), s = sinf(rad);
  const float rx = p.x * c - p.z * s;
  const float rz = p.x * s + p.z * c;
  out.x = int16_t(fmaxf(-32767.0f, fminf(32767.0f, lroundf(rx))));
  out.z = int16_t(fmaxf(-32767.0f, fminf(32767.0f, lroundf(rz))));
  out.angle = uint16_t(int32_t(p.angle) + int32_t(lroundf(degrees * kDegToAngle16)));
  return out;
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
