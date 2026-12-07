#pragma once
#include <math.h>
#include <stdint.h>

namespace Animation {
// All functions are allocation-free and independent of hardware.
inline float clamp01(float x) { return fminf(1.f, fmaxf(0.f, x)); }
inline float linearPulse(float distance, float width) {
  return width > 0.f ? fmaxf(0.f, 1.f - fabsf(distance) / width) : 0.f;
}
inline float smoothPulse(float distance, float width) {
  const float v = linearPulse(distance, width);
  return v * v * (3.f - 2.f * v);
}
inline float periodicPulse(float phase, float width) {
  return smoothPulse(remainderf(phase, 1.f), width);
}
// Phase is in radians, output in [0,1].
inline float sineWave(float phase) { return .5f + .5f * sinf(phase); }
// Phase is in [0,2]; travels from 0 to 1 and back.
inline float triangleWave(float phase) { return 1.f - fabsf(1.f - phase); }
inline float decayFactor(float seconds, float rate) { return expf(-seconds * rate); }
inline float smoothingFactor(float seconds, float rate) { return 1.f - decayFactor(seconds, rate); }
inline float smoothingTimeConstant(float seconds, float timeConstant) {
  return timeConstant > 0.f ? 1.f - expf(-seconds / timeConstant) : 1.f;
}
inline float approach(float current, float target, float blend) {
  return current + blend * (target - current);
}
// A stable per-pixel hash, so a constellation persists throughout its fade.
inline uint8_t sparkleRank(unsigned index, uint16_t seed) {
  uint32_t bits = (index + (uint32_t(seed) << 10)) * 0x9e3779b9u;
  bits ^= bits >> 16;
  return uint8_t((bits * 0x85ebca6bu) >> 24);
}
}
