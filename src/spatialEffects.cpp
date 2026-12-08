#include "spatialEffects.h"
#include "spatialRotation.h"
#include "animationPrimitives.h"
#include <math.h>

float SpatialEffects::unitRandom() {
  seed ^= seed << 13;
  seed ^= seed >> 17;
  seed ^= seed << 5;
  return (seed >> 8) / 16777216.f;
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
                             float rotationSpeedDegPerSec, float directionIn,
                             float turbulenceIn, float widthScaleIn,
                             float persistenceIn, float densityIn, int segments,
                             bool beatHit) {
  bool reset = selected != mode;
  selected = mode;
  direction = directionIn < 0.f ? -1.f : 1.f;
  turbulence = fmaxf(0.f, turbulenceIn);
  widthScale = fmaxf(.05f, widthScaleIn);
  persistence = fmaxf(.05f, persistenceIn);
  const float density = fminf(1.f, fmaxf(.05f, densityIn));
  flakeLimit = int(10.f * density + .5f);
  if (flakeLimit < 1)
    flakeLimit = 1;
  if (flakeLimit > 10)
    flakeLimit = 10;
  sparkLimit = int(14.f * density + .5f);
  if (sparkLimit < 1)
    sparkLimit = 1;
  if (sparkLimit > 14)
    sparkLimit = 14;
  burstLimit = int(12.f * density + .5f);
  if (burstLimit < 1)
    burstLimit = 1;
  if (burstLimit > 12)
    burstLimit = 12;
  // Direction flips travel and spin without a second copy of the speed slider.
  rotationSpeedDegPerSec *= direction;
  planeWidth = (.015f + thickness * .0006f) * widthScale;
  const float realDt = fminf(elapsed * 0.001f, 0.2f);
  const float dt = realDt * (0.6f + ringSpeed * 0.08f);
  clock = fmodf(clock + dt, 3600.f);
  if (selected == 33) {
    segmentCount = segments < 2 ? 2 : (segments > 16 ? 16 : segments);
    segmentCount -= segmentCount % 2;
    if (reset || rotationSpeedDegPerSec == 0.0f)
      rotationPhaseDeg = 0.0f;
    else
      rotationPhaseDeg =
          fmodf(rotationPhaseDeg + realDt * rotationSpeedDegPerSec, 360.0f);
    helixBaseTurns = (baseRotationDeg + rotationPhaseDeg) / 360.0f;
  }
  if (selected == 34) {
    if (reset)
      pulsePhase = 0;
    pulsePhase += direction * dt * .32f;
    pulsePhase = fmodf(pulsePhase, 2.f);
    if (pulsePhase < 0.f)
      pulsePhase += 2.f;
  }
  if (selected == 27 || selected == 28 || selected == 29 || selected == 32) {
    if (reset || rotationSpeedDegPerSec == 0.0f)
      rotationPhaseDeg = 0.0f;
    else
      rotationPhaseDeg =
          fmodf(rotationPhaseDeg + realDt * rotationSpeedDegPerSec, 360.0f);
    const float headingRad =
        (baseRotationDeg + rotationPhaseDeg) * SpatialRotation::kDegToRad;
    nx = cosf(headingRad);
    nz = -sinf(headingRad);
  }
  const bool headingHeld =
      fabsf(baseRotationDeg) > .5f || fabsf(rotationPhaseDeg) > .5f;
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
    for (int j = 0; j < flakeLimit; ++j) {
      auto &p = flakes[j];
      const float drift = headingHeld ? .07f : 0.f;
      const float sway = fmaxf(0.f, turbulence - 1.f) * sinf(clock * 2.4f + j) * .04f;
      p.x += (direction * nx * drift + sway * nz) * dt;
      p.z += (direction * nz * drift - sway * nx) * dt;
      p.y -= direction * dt * 0.28f;
      const bool off = direction >= 0.f ? p.y < -.14f : p.y > 1.16f;
      if (reset || off)
        p = {(unitRandom() - .5f) * .62f,
             reset ? unitRandom() : (direction >= 0.f ? 1.05f : -.08f),
             (unitRandom() - .5f) * .62f, 0};
    }
  if (selected == 28) {
    const float burstLife = 1.25f * persistence;
    burstAge += dt;
    if (reset || burstAge > burstLife) {
      burstAge = 0;
      const float bias = headingHeld ? .12f : 0.f;
      Particle origin = {(unitRandom() - .5f) * .30f + nx * bias,
                         .2f + .6f * unitRandom(),
                         (unitRandom() - .5f) * .30f + nz * bias, 0};
      for (int j = 0; j < burstLimit; j++) {
        const float vertical = 2 * unitRandom() - 1,
                    heading = unitRandom() * 6.28318f;
        const float horizontal = sqrtf(1 - vertical * vertical);
        const float jitter = 1.f + (turbulence - 1.f) * (unitRandom() - .5f);
        sparks[j] = origin;
        velocities[j] = {.34f * jitter * horizontal * cosf(heading),
                         .34f * jitter * vertical,
                         .34f * jitter * horizontal * sinf(heading), 0};
      }
    }
    for (int j = 0; j < burstLimit; j++) {
      sparks[j].x += direction * velocities[j].x * dt;
      sparks[j].y += direction * velocities[j].y * dt;
      sparks[j].z += direction * velocities[j].z * dt;
      velocities[j].y -= .13f * dt;
    }
  }
  if (selected == 29) {
    const float life = 1.4f * persistence;
    if (reset) {
      for (auto &w : waves) w = {0.f, 0.35f, 0.f, life + 1.f, 0.f};
      nextWave = 0;
      lastWaveAge = 2.f;
      bassEnvelope = bass;
    }
    lastWaveAge += dt;
    for (auto &w : waves) {
      if (w.strength > 0.f) {
        w.age += dt;
        if (w.age >= life) w.strength = 0.f;
      }
    }
    const float gain = fminf(100.f, fmaxf(0.f, float(sensitivity))) / 100.f;
    const float minimum = .55f - .44f * gain;
    const float rise = .22f - .16f * gain;
    const float cooldown = .68f - .50f * gain;
    const bool engineTrigger = beatHit && bass > minimum * 0.45f;
    const bool envelopeTrigger = bass > minimum && bass > bassEnvelope + rise;
    if (gain > 0.f && lastWaveAge > cooldown && (engineTrigger || envelopeTrigger)) {
      const float bias = headingHeld ? .16f : 0.f;
      const float spreadY = .25f + .45f * unitRandom();
      const float jitterAngle = unitRandom() * 6.283185f;
      const float jitterR = headingHeld ? .04f : .12f * unitRandom();
      waves[nextWave] = {
          nx * bias + cosf(jitterAngle) * jitterR,
          spreadY,
          nz * bias + sinf(jitterAngle) * jitterR,
          0.f,
          Animation::clamp01(0.55f + 0.55f * bass)};
      nextWave = (nextWave + 1) % kMaxWaves;
      lastWaveAge = 0.f;
    }
    bassEnvelope = Animation::approach(bassEnvelope, bass, Animation::smoothingFactor(realDt, 7.f));
  }
  if (selected == 30 || selected == 31) {
    if (reset || rotationSpeedDegPerSec == 0.0f)
      rotationPhaseDeg = 0.0f;
    else
      rotationPhaseDeg =
          fmodf(rotationPhaseDeg + realDt * rotationSpeedDegPerSec, 360.0f);
    const float rad =
        (baseRotationDeg + rotationPhaseDeg) * SpatialRotation::kDegToRad;
    nx = cosf(rad);
    nz = -sinf(rad);
    helixBaseTurns = (baseRotationDeg + rotationPhaseDeg) / 360.0f;
  }
  if (selected == 32) {
    for (int j = 0; j < sparkLimit; j++) {
      if (reset)
        respawnRain(j, true);
      auto &p = sparks[j];
      auto &v = velocities[j];
      const float gust =
          turbulence *
          (sinf(clock * 3.3f + p.age) * .03f + sinf(clock * 8.1f + p.x * 5.f) * .02f);
      // At heading 0 this is the original slant. Other headings turn that slant.
      const float along = direction * (v.y + gust);
      const float cross = v.z - gust * .7f;
      p.x += (along * nx - cross * nz) * dt;
      p.z += (along * nz + cross * nx) * dt;
      p.y -= direction * v.x * dt;
      const bool off = direction >= 0.f ? p.y < -.16f : p.y > 1.16f;
      if (off || fabsf(p.x) > .55f || fabsf(p.z) > .55f) {
        respawnRain(j, false);
        if (direction < 0.f)
          sparks[j].y = -.06f;
      }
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
    if (int(cell) % 2 == 0)
      a = 1.f;
    else
      b = 1.f;
  } else if (selected == 34) {
    const float center = Animation::triangleWave(pulsePhase);
    a = Animation::smoothPulse(y - center, planeWidth);
  } else if (selected == 25) {
    const float turns = p.angle / 65536.f + helixBaseTurns - y * 1.5f;
    const float strand = .09f * widthScale;
    a = Animation::periodicPulse(turns + helixSpinTurns, strand);
    b = Animation::periodicPulse(turns + .5f - helixSpinBTurns, strand);
  } else if (selected == 26) {
    a = Animation::smoothPulse(x * nx + z * nz, planeWidth);
  } else if (selected == 27) {
    const float body = .065f * widthScale;
    const float tail = .15f * persistence;
    for (int j = 0; j < flakeLimit; ++j) {
      const auto &f = flakes[j];
      const float dy = y - f.y;
      if (dy < -.05f * widthScale || dy > tail)
        continue;
      a = fmaxf(a, Animation::smoothPulse(hypotf(x - f.x, z - f.z), body) *
                       Animation::smoothPulse(dy, dy < 0 ? .05f * widthScale : tail));
    }
  } else if (selected == 28) {
    const float burstLife = 1.25f * persistence;
    const float sparkSize = .085f * widthScale;
    for (int j = 0; j < burstLimit; j++) {
      const auto &f = sparks[j];
      float dx = x - f.x, dy = y - f.y, dz = z - f.z;
      if (fabsf(dy) > sparkSize)
        continue;
      float light = Animation::smoothPulse(sqrtf(dx * dx + dy * dy + dz * dz), sparkSize) *
                    (1 - burstAge / burstLife);
      if (j % 2)
        b = fmaxf(b, light);
      else
        a = fmaxf(a, light);
    }
  } else if (selected == 29) {
    const float life = 1.4f * persistence;
    const float shellWidth = .075f * widthScale;
    const float wakeWidth = .135f * widthScale;
    for (const auto &w : waves) {
      if (w.strength <= 0.f || w.age >= life)
        continue;
      const float shell = direction >= 0.f ? w.age * .72f : (life - w.age) * .72f;
      const float dx = x - w.x, dy = y - w.y, dz = z - w.z;
      const float r = sqrtf(dx * dx + dy * dy + dz * dz);
      const float fade = (1.f - w.age / life) * w.strength;
      const float front = Animation::smoothPulse(r - shell, shellWidth) * fade;
      const float wakeOffset = direction >= 0.f ? .065f * widthScale : -.065f * widthScale;
      const float wake = Animation::smoothPulse(r - (shell - wakeOffset), wakeWidth) * fade * .72f;
      a = fmaxf(a, front);
      b = fmaxf(b, wake);
    }
  } else if (selected == 30) {
    // Surface gusts from the live preview, scaled by the effect look.
    // Defaults (turbulence, width, and persistence at 1) match that look.
    const float along = x * nx + z * nz;
    const float side = -x * nz + z * nx;
    const float t = clock * direction;
    const float bend = turbulence * (.10f * sinf(y * 8.f + side * 5.f - t * 1.7f) +
                                     .045f * sinf(y * 19.f - t * 3.1f));
    const float phase = (along + bend + .12f * y) * 2.8f - t * 1.05f;
    const float gust = .65f + .35f * turbulence * sinf(y * 7.f + side * 8.f - t * 1.3f);
    const float front = Animation::periodicPulse(phase, .23f * widthScale);
    const float wake = Animation::periodicPulse(phase + .25f, .30f * widthScale * persistence);
    const float flutter =
        .65f + .35f * turbulence * sinf(side * 24.f + y * 18.f - t * 5.f);
    a = front * gust;
    b = wake * flutter * .85f;
  } else if (selected == 31) {
    // Surface vortex follows the measured taper. Direction reverses the crawl.
    const float t = clock * direction;
    const float angle = p.angle / 65536.f;
    const float wobble =
        turbulence * (.10f * sinf(y * 8.f - t * 2.f) + .035f * sinf(y * 21.f + t * 3.f));
    const float phase = angle + helixBaseTurns - y * 1.65f - t * .48f + wobble;
    const float surge = .65f + .35f * sinf(y * 12.f - t * 4.f);
    const float core = Animation::periodicPulse(phase, .22f * widthScale);
    const float second = Animation::periodicPulse(phase + .48f, .18f * widthScale);
    const float tail = Animation::periodicPulse(phase + .20f, .26f * widthScale * persistence);
    a = fmaxf(core * surge, tail * .30f);
    b = second * (.75f + .25f * sinf(y * 19.f - t * 5.f));
  } else if (selected == 32) {
    const float trail = .186f * persistence;
    for (int j = 0; j < sparkLimit; j++) {
      const auto &f = sparks[j];
      const auto &v = velocities[j];
      const float dx = x - f.x, dy = y - f.y, dz = z - f.z;
      if (dy < -.04f || dy > trail || hypotf(dx, dz) > .11f)
        continue;
      // Bright droplet head with a tapering illuminated streak above it.
      const float streak =
          Animation::smoothPulse(hypotf(dx, dz), (.028f + .02f * v.x) * widthScale) *
          (dy <= 0 ? Animation::smoothPulse(dy, .035f)
                   : (1.f - dy / trail) * (1.f - dy / trail));
      const float light = streak * (.45f + .55f * fmodf(v.age, 1.f));
      if (v.age >= 1.f)
        b = fmaxf(b, light);
      else
        a = fmaxf(a, light);
    }
  }
  return {uint8_t(Animation::clamp01(a) * 255.f), uint8_t(Animation::clamp01(b) * 255.f)};
}
