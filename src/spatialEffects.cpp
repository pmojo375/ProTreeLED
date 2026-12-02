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
void SpatialEffects::respawnWindy(int index, bool scattered) {
  const float across = (unitRandom() - .5f) * .72f;
  const float upwind = scattered ? (unitRandom() - .5f) * .9f : -.48f;
  sparks[index] = {upwind * nx - across * nz, unitRandom(),
                   upwind * nz + across * nx, unitRandom() * 6.28318f};
  // age of velocity = color lane; x = along-wind speed; y = vertical bias;
  // z = leaf size
  velocities[index] = {.28f + .34f * unitRandom(), (unitRandom() - .5f) * .18f,
                       .045f + .04f * unitRandom(), unitRandom() < .55f ? 0.f : 1.f};
}
void SpatialEffects::respawnTornado(int index, bool scattered) {
  const float height = scattered ? unitRandom() : -.08f;
  const float radius = .05f + .28f * (1.f - height) + .04f * unitRandom();
  const float heading = unitRandom() * 6.28318f;
  sparks[index] = {radius * cosf(heading), height, radius * sinf(heading),
                   unitRandom() * 6.28318f};
  // x = angular rate, y = climb rate, z = size, age = color lane
  velocities[index] = {.9f + 1.4f * unitRandom(), .12f + .22f * unitRandom(),
                       .05f + .035f * unitRandom(), unitRandom() < .5f ? 0.f : 1.f};
}
void SpatialEffects::respawnRain(int index, bool scattered) {
  sparks[index] = {(unitRandom() - .5f) * .58f, scattered ? unitRandom() : 1.08f,
                   (unitRandom() - .5f) * .58f, unitRandom() * 6.28318f};
  // x = fall speed, y/z = horizontal drift, age = brightness + color lane
  velocities[index] = {.34f + .55f * unitRandom(), (unitRandom() - .5f) * .08f,
                       (unitRandom() - .5f) * .08f,
                       (unitRandom() < .35f ? 1.f : 0.f) + .55f * unitRandom()};
}
void SpatialEffects::advance(int mode, uint32_t elapsed, int ringSpeed,
                             uint8_t thickness, float bass, int sensitivity,
                             float baseRotationDeg,
                             float rotationSpeedDegPerSec, int segments) {
  bool reset = selected != mode;
  selected = mode;
  planeWidth = .015f + thickness * .0006f;
  const float realDt = fminf(elapsed * 0.001f, 0.2f);
  const float dt = realDt * (0.6f + ringSpeed * 0.08f);
  clock = fmodf(clock + dt, 3600.f);
  if (selected == 33) {
    segmentCount = segments < 2 ? 2 : (segments > 16 ? 16 : segments);
    segmentCount -= segmentCount % 2;
    if (reset) rotationPhaseDeg = 0;
    rotationPhaseDeg = fmodf(rotationPhaseDeg + realDt * rotationSpeedDegPerSec, 360.f);
    helixBaseTurns = (baseRotationDeg + rotationPhaseDeg) / 360.f;
  }
  if (selected == 34) {
    if (reset) pulsePhase = 0;
    pulsePhase = fmodf(pulsePhase + dt * .32f, 2.f);
  }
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
  if (selected == 30) {
    if (reset || rotationSpeedDegPerSec == 0.0f)
      rotationPhaseDeg = 0.0f;
    else
      rotationPhaseDeg =
          fmodf(rotationPhaseDeg + realDt * rotationSpeedDegPerSec, 360.0f);
    const float windRad =
        (baseRotationDeg + rotationPhaseDeg) * SpatialRotation::kDegToRad;
    nx = cosf(windRad);
    nz = -sinf(windRad);
    for (int j = 0; j < 14; j++) {
      if (reset)
        respawnWindy(j, true);
      auto &p = sparks[j];
      auto &v = velocities[j];
      const float flutter =
          sinf(clock * 4.2f + p.age) * .14f + sinf(clock * 9.5f + p.x * 7.f) * .07f;
      const float lift =
          v.y + sinf(clock * 5.6f + p.age * 1.7f) * .11f + flutter * .25f;
      p.x += (nx * v.x - nz * flutter) * dt;
      p.z += (nz * v.x + nx * flutter) * dt;
      p.y += lift * dt;
      const float along = p.x * nx + p.z * nz;
      const float across = -p.x * nz + p.z * nx;
      if (along > .55f || fabsf(across) > .48f || p.y < -.12f || p.y > 1.12f)
        respawnWindy(j, false);
    }
  }
  if (selected == 31) {
    if (reset || rotationSpeedDegPerSec == 0.0f)
      rotationPhaseDeg = 0.0f;
    else
      rotationPhaseDeg =
          fmodf(rotationPhaseDeg + realDt * rotationSpeedDegPerSec, 360.0f);
    helixBaseTurns = (baseRotationDeg + rotationPhaseDeg) / 360.0f;
    const float spinBoost =
        rotationSpeedDegPerSec == 0.0f ? 1.f
                                       : fmaxf(.35f, fabsf(rotationSpeedDegPerSec) / 90.f);
    for (int j = 0; j < 14; j++) {
      if (reset)
        respawnTornado(j, true);
      auto &p = sparks[j];
      auto &v = velocities[j];
      float radius = hypotf(p.x, p.z);
      float heading = atan2f(p.z, p.x);
      const float wobble =
          sinf(clock * 6.f + p.age) * .03f + sinf(clock * 13.f + heading) * .02f;
      heading += v.x * spinBoost * dt;
      radius = fmaxf(.02f, radius + wobble * dt * 4.f);
      // Cone that tightens toward the top, with turbulent breathing.
      const float target = .06f + .30f * (1.f - p.y) + .05f * sinf(p.age + clock * 2.f);
      radius += (target - radius) * fminf(1.f, dt * 1.8f);
      p.x = radius * cosf(heading);
      p.z = radius * sinf(heading);
      p.y += (v.y + sinf(clock * 4.5f + p.age) * .05f) * dt;
      if (p.y > 1.12f)
        respawnTornado(j, false);
    }
  }
  if (selected == 32) {
    for (int j = 0; j < 14; j++) {
      if (reset)
        respawnRain(j, true);
      auto &p = sparks[j];
      auto &v = velocities[j];
      const float gust =
          sinf(clock * 3.3f + p.age) * .03f + sinf(clock * 8.1f + p.x * 5.f) * .02f;
      p.x += (v.y + gust) * dt;
      p.z += (v.z - gust * .7f) * dt;
      p.y -= v.x * dt;
      if (p.y < -.16f || fabsf(p.x) > .55f || fabsf(p.z) > .55f)
        respawnRain(j, false);
    }
  }
}
SpatialLevels SpatialEffects::sample(const SpatialPoint &p) const {
  if (!p.valid())
    return {0, 0};
  const float x = p.x * .0001f, y = p.height(), z = p.z * .0001f;
  float a = 0, b = 0;
  if (selected == 33) {
    const float turns = p.angle / 65536.f - helixBaseTurns;
    const float cell = (turns - floorf(turns)) * segmentCount;
    if (int(cell) % 2 == 0) a = 1.f;
    else b = 1.f;
  } else if (selected == 34) {
    const float center = 1.f - fabsf(1.f - pulsePhase);
    a = glow(y - center, planeWidth);
  } else if (selected == 25) {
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
  } else if (selected == 29) {
    if (wave.age < 1.4f) {
      const float r = p.radius * .0001f;
      a = glow(hypotf(r, y - wave.y) - wave.age * .72f, .075f) *
          (1 - wave.age / 1.4f);
    }
  } else if (selected == 30) {
    for (int j = 0; j < 14; j++) {
      const auto &f = sparks[j];
      const auto &v = velocities[j];
      const float dx = x - f.x, dy = y - f.y, dz = z - f.z;
      const float along = dx * nx + dz * nz;
      const float side = -dx * nz + dz * nx;
      if (along < -.22f || along > .08f || fabsf(side) > .12f || fabsf(dy) > .12f)
        continue;
      // Bright nose with a soft wake trailing upwind.
      const float body =
          glow(hypotf(side, dy), v.z) * glow(along, along > 0 ? .035f : .16f);
      if (v.age >= 1.f)
        b = fmaxf(b, body);
      else
        a = fmaxf(a, body);
    }
  } else if (selected == 31) {
    for (int j = 0; j < 14; j++) {
      const auto &f = sparks[j];
      const auto &v = velocities[j];
      const float dx = x - f.x, dy = y - f.y, dz = z - f.z;
      if (fabsf(dy) > .14f)
        continue;
      const float radial = hypotf(dx, dz);
      const float body =
          glow(radial, v.z) * glow(dy, dy < 0 ? .05f : .12f) *
          (.65f + .35f * sinf(f.age + helixBaseTurns * 6.28318f));
      if (v.age >= 1.f)
        b = fmaxf(b, body);
      else
        a = fmaxf(a, body);
    }
  } else if (selected == 32) {
    const float trail = .10f + planeWidth * 3.5f;
    for (int j = 0; j < 14; j++) {
      const auto &f = sparks[j];
      const auto &v = velocities[j];
      const float dx = x - f.x, dy = y - f.y, dz = z - f.z;
      if (dy < -.04f || dy > trail || hypotf(dx, dz) > .11f)
        continue;
      // Bright droplet head with a tapering illuminated streak above it.
      const float streak =
          glow(hypotf(dx, dz), .028f + .02f * v.x) *
          (dy <= 0 ? glow(dy, .035f)
                   : (1.f - dy / trail) * (1.f - dy / trail));
      const float light = streak * (.45f + .55f * fmodf(v.age, 1.f));
      if (v.age >= 1.f)
        b = fmaxf(b, light);
      else
        a = fmaxf(a, light);
    }
  }
  return {uint8_t(a * 255), uint8_t(b * 255)};
}
