#pragma once
#include "animationPrimitives.h"

namespace EffectMotion {
struct Spark {
  float y = 0, angle = 0;
  uint8_t hue = 0;
  bool active = false;
  void start(float direction, float heading, uint8_t color) {
    y = direction < 0 ? 1.05f : 0.f;
    angle = heading; hue = color; active = true;
  }
  void advance(float seconds, float speed, float direction, float tail) {
    if (!active) return;
    y += direction * seconds * speed;
    if (direction >= 0 ? y > 1.f + tail : y < -tail) active = false;
  }
};
inline int sparkCapacity(int density) {
  return 1 + (15 * (density < 1 ? 1 : density > 100 ? 100 : density) / 100);
}
inline float sparkInterval(float speed, int capacity, float tail) {
  return (1.05f + tail) / (fmaxf(.01f, speed) * capacity);
}
inline int heightRing(float height, int count) {
  if (count <= 0) return -1;
  const int ring = int(Animation::clamp01(height) * count);
  return ring < count ? ring : count - 1;
}
struct RingTwinkle {
  float age = 0, life = 0;
  uint8_t hue = 0;
  void start(float duration, uint8_t color) { age = 0; life = duration; hue = color; }
  void advance(float seconds) { age = fminf(life, age + seconds); }
  bool active() const { return age < life; }
  float level() const {
    if (!active()) return 0;
    const float phase = age / life;
    return Animation::clamp01(phase / .18f) * Animation::clamp01((1.f - phase) / .82f);
  }
};
}
