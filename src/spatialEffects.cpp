#include "spatialEffects.h"
#include <math.h>

namespace {
float glow(float distance, float width) {
  float v = fmaxf(0, 1 - fabsf(distance) / width);
  return v * v * (3 - 2 * v);
}
} // namespace
float SpatialEffects::unitRandom() {
  seed ^= seed << 13;
  seed ^= seed >> 17;
  seed ^= seed << 5;
  return (seed >> 8) / 16777216.f;
}
void SpatialEffects::advance(int mode, uint32_t elapsed, int ringSpeed,
                             uint8_t thickness, float bass) {
  bool reset = selected != mode;
  selected = mode;
  planeWidth = .015f + thickness * .0006f;
  const float dt = fminf(elapsed * 0.001f, 0.2f) * (0.6f + ringSpeed * 0.08f);
  clock = fmodf(clock + dt, 3600.f);
  if (selected == 27)
    for (auto &p : flakes) {
      p.y -= dt * 0.28f;
      if (reset || p.y < -.14f)
        p = {(unitRandom() - .5f) * .62f, reset ? unitRandom() : 1.05f,
             (unitRandom() - .5f) * .62f, 0};
    }
  if (selected == 28) {
    burstAge += dt;
    if (reset || burstAge > 1.25f) {
      burstAge = 0;
      Particle origin = {(unitRandom() - .5f) * .30f, .2f + .6f * unitRandom(),
                         (unitRandom() - .5f) * .30f, 0};
      for (int j = 0; j < 12; j++) {
        const float vertical = 2 * unitRandom() - 1,
                    heading = unitRandom() * 6.28318f;
        const float horizontal = sqrtf(1 - vertical * vertical);
        sparks[j] = origin;
        velocities[j] = {.34f * horizontal * cosf(heading), .34f * vertical,
                         .34f * horizontal * sinf(heading), 0};
      }
    }
    for (int j = 0; j < 12; j++) {
      sparks[j].x += velocities[j].x * dt;
      sparks[j].y += velocities[j].y * dt;
      sparks[j].z += velocities[j].z * dt;
      velocities[j].y -= .13f * dt;
    }
  }
  if (selected == 29) {
    if (reset) {
      wave.age = 2;
      bassEnvelope = 0;
    }
    wave.age += dt;
    if (wave.age > .22f && bass > .13f && bass > bassEnvelope + .06f)
      wave = {0, .35f, 0, 0};
    bassEnvelope += .22f * (bass - bassEnvelope);
  }
  nx = cosf(clock);
  nz = sinf(clock);
}
SpatialLevels SpatialEffects::sample(const SpatialPoint &p) const {
  if (!p.valid())
    return {0, 0};
  const float x = p.x * .0001f, y = p.height(), z = p.z * .0001f;
  float a = 0, b = 0;
  if (selected == 25) {
    const float turns = p.angle / 65536.f - y * 1.5f;
    a = glow(remainderf(turns - clock * .14f, 1), .09f);
    b = glow(remainderf(turns + .5f + clock * .11f, 1), .09f);
  } else if (selected == 26) {
    a = glow(x * nx + z * nz, planeWidth);
  } else if (selected == 27) {
    for (const auto &f : flakes) {
      const float dy = y - f.y;
      if (dy < -.05f || dy > .15f)
        continue;
      a = fmaxf(a, glow(hypotf(x - f.x, z - f.z), .065f) *
                       glow(dy, dy < 0 ? .05f : .15f));
    }
  } else if (selected == 28) {
    for (int j = 0; j < 12; j++) {
      const auto &f = sparks[j];
      float dx = x - f.x, dy = y - f.y, dz = z - f.z;
      if (fabsf(dy) > .085f)
        continue;
      float light = glow(sqrtf(dx * dx + dy * dy + dz * dz), .085f) *
                    (1 - burstAge / 1.25f);
      if (j % 2)
        b = fmaxf(b, light);
      else
        a = fmaxf(a, light);
    }
  } else if (wave.age < 1.4f) {
    const float r = p.radius * .0001f;
    a = glow(hypotf(r, y - wave.y) - wave.age * .72f, .075f) *
        (1 - wave.age / 1.4f);
  }
  return {uint8_t(a * 255), uint8_t(b * 255)};
}
