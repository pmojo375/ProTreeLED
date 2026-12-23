#pragma once
#include "stage.h"
#include "ledFunctions.h"
#include "animationPrimitives.h"

namespace Stage {
using Animation::clamp01;
using Animation::smoothPulse;
constexpr float tau = 6.283185307f;
struct Vec {
  float x, y, z;
  Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
  Vec operator-(Vec b) const { return {x - b.x, y - b.y, z - b.z}; }
  Vec operator*(float k) const { return {x * k, y * k, z * k}; }
  float dot(Vec b) const { return x * b.x + y * b.y + z * b.z; }
  float norm2() const { return dot(*this); }
  float length() const { return sqrtf(norm2()); }
};
struct Random {
  uint32_t state = 0xb2854ea5;
  float unit() {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return float(state >> 8) / 16777216.f;
  }
  float signedUnit() { return 2.f * unit() - 1.f; }
};
inline float fract(float x) {
  return x - floorf(x);
}
inline float ease(float x) {
  x = clamp01(x);
  return x * x * (3.f - 2.f * x);
}
inline float wave(float x) {
  return .5f + .5f * sinf(tau * x);
}
inline float hash(int i, int seed = 7) {
  return Animation::sparkleRank(i, seed) / 256.f;
}
inline float stripe(float x, float width) {
  return smoothPulse(fract(x + .5f) - .5f, width);
}
inline uint8_t byteLevel(float x) {
  return uint8_t(clamp01(x) * 255.f + .5f);
}
inline CRGB dim(CRGB c, float x) {
  return c.nscale8(byteLevel(x));
}
inline CRGB mix(CRGB a, CRGB b, float x) {
  return blend(a, b, byteLevel(x));
}
inline CRGB warm(const Step& s, int i) {
  return i % 7 == 0 ? CRGB(255, 155, 46) : CRGB(uint32_t(s[i % 2 ? Primary : Secondary]));
}
struct Point {
  Vec p;
  float angle;
};
extern Point points[NUM_LEDS];
extern int16_t neighbors[NUM_LEDS][8];
extern int16_t indices[NUM_LEDS];
extern int placed;
extern uint32_t revision;
extern CRGB previous[NUM_LEDS];
extern const Step* directing;
float radius(float h);
Vec shell(float h, float angle);
void glow(Vec center, float width, CRGB color, float strength, float hollow = 0.f);
void renderScene(int mode, uint32_t elapsed, bool entering);
void winter(const Step& settings, float t, float dt, bool entering);
void wand(const Step& settings, float t, float dt, bool entering);
void storm(const Step& settings, float t, float dt, bool entering);
void composite(const Step& settings, float dt, const AudioFrame& audio);
} // namespace Stage
