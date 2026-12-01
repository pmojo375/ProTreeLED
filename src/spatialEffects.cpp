#include "spatialEffects.h"
#include "spatialRotation.h"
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
                             uint8_t thickness, float bass, int sensitivity,
                             float baseRotationDeg,
                             float rotationSpeedDegPerSec) {
  bool reset = selected != mode;
  selected = mode;
  planeWidth = .015f + thickness * .0006f;
  const float realDt = fminf(elapsed * 0.001f, 0.2f);
  const float dt = realDt * (0.6f + ringSpeed * 0.08f);
  clock = fmodf(clock + dt, 3600.f);
  if (selected == 25 || selected == 26) {
    // Each helix strand wraps its own phase at one turn so neither jumps when
    // the shared rotation phase passes 360 degrees.
    constexpr float kStrandBRatio = 0.11f / 0.14f;
    if (reset || rotationSpeedDegPerSec == 0.0f) {
      rotationPhaseDeg = 0.0f;
      helixSpinTurns = 0.0f;
      helixSpinBTurns = 0.0f;
    } else {
      const float deltaDeg = realDt * rotationSpeedDegPerSec;
      rotationPhaseDeg = fmodf(rotationPhaseDeg + deltaDeg, 360.0f);
      helixSpinTurns = fmodf(helixSpinTurns + deltaDeg / 360.0f, 1.0f);
      helixSpinBTurns =
          fmodf(helixSpinBTurns + deltaDeg * kStrandBRatio / 360.0f, 1.0f);
    }
    helixBaseTurns = baseRotationDeg / 360.0f;
    const float planeRad =
        (baseRotationDeg + rotationPhaseDeg) * SpatialRotation::kDegToRad;
    nx = cosf(planeRad);
    nz = -sinf(planeRad);
  }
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
      bassEnvelope = bass;
    }
    wave.age += dt;
    const float gain = fminf(100.f, fmaxf(0.f, sensitivity)) / 100.f;
    const float minimum = .65f - .52f * gain;
    const float rise = .24f - .18f * gain;
    const float cooldown = .90f - .68f * gain;
    if (gain > 0 && wave.age > cooldown && bass > minimum &&
        bass > bassEnvelope + rise)
      wave = {0, .35f, 0, 0};
    bassEnvelope += (1.f - expf(-realDt * 7.f)) * (bass - bassEnvelope);
  }
}
SpatialLevels SpatialEffects::sample(const SpatialPoint &p) const {
  if (!p.valid())
    return {0, 0};
  const float x = p.x * .0001f, y = p.height(), z = p.z * .0001f;
  float a = 0, b = 0;
  if (selected == 25) {
    const float turns = p.angle / 65536.f + helixBaseTurns - y * 1.5f;
    a = glow(remainderf(turns + helixSpinTurns, 1), .09f);
    b = glow(remainderf(turns + .5f - helixSpinBTurns, 1),
             .09f);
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
