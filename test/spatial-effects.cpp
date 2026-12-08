#include "spatialEffects.h"
#include "spatialRotation.h"
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <initializer_list>

static SpatialPoint makePoint(int16_t x, int16_t y, int16_t z, uint8_t status = 2) {
  float a = atan2f(float(z), float(x));
  if (a < 0.0f) a += 2.0f * 3.14159265358979323846f;
  uint16_t angle = uint16_t(lroundf(a * (65536.0f / (2.0f * 3.14159265358979323846f))));
  uint16_t radius = uint16_t(lroundf(hypotf(float(x), float(z))));
  return {x, y, z, status, 255, radius, angle};
}

static void testRotationMathAndModes() {
  for (int mode : {1, 34}) {
    assert(SpatialRotation::modeSupportsDirection(mode));
    assert(!SpatialRotation::modeSupportsRotation(mode));
  }
  // 45-degree global offset aligns raw (45 deg right-of-front) to user-frame front (x=0, z=+R).
  const int16_t diag = int16_t(lroundf(3000.0f * 0.70710678f));
  const SpatialPoint raw45 = makePoint(diag, 5000, diag);
  const SpatialPoint userFront = SpatialRotation::rotatePoint(raw45, 45);
  assert(std::abs(userFront.x) <= 2);
  assert(userFront.y == 5000);
  assert(std::abs(userFront.z - 3000) <= 2);
  assert(userFront.radius == raw45.radius);
  assert(userFront.status == raw45.status);
  assert(std::abs(int(int16_t(userFront.angle - 16384))) <= 32);

  // +90 degree rotation moves raw right (3000, y, 0) to user front (0, y, 3000).
  const SpatialPoint rawRight = makePoint(3000, 2500, 0);
  const SpatialPoint rot90 = SpatialRotation::rotatePoint(rawRight, 90);
  assert(std::abs(rot90.x) <= 1);
  assert(rot90.y == 2500);
  assert(std::abs(rot90.z - 3000) <= 1);
  assert(rot90.angle == 16384);

  // 180 degrees flips both X and Z, preserving Y.
  const SpatialPoint rot180 = SpatialRotation::rotatePoint(rawRight, 180);
  assert(std::abs(rot180.x + 3000) <= 1);
  assert(rot180.y == 2500);
  assert(std::abs(rot180.z) <= 1);

  // Invalid points are left untouched.
  const SpatialPoint partial = makePoint(1000, 2000, 3000, 1);
  const SpatialPoint partialRot = SpatialRotation::rotatePoint(partial, 45);
  assert(partialRot.x == partial.x && partialRot.z == partial.z && partialRot.status == 1);

  // Prepared transforms must preserve exact point results.
  for (int deg = -180; deg <= 180; ++deg) {
    const float rad = deg * SpatialRotation::kDegToRad;
    const auto a = SpatialRotation::rotatePoint(raw45, deg);
    const auto b = SpatialRotation::rotatePointPrepared(raw45, deg, cosf(rad), sinf(rad));
    assert(a.x == b.x && a.y == b.y && a.z == b.z && a.angle == b.angle &&
           a.radius == b.radius && a.status == b.status);
  }
  // RotationTracker resets on static speed=0 or mode entry and tracks forward/reverse motion.
  SpatialRotation::RotationTracker tracker;
  assert(fabsf(tracker.advance(200, 45, 0, false) - 45.0f) < 1e-4f);
  assert(fabsf(tracker.advance(200, 45, 90, false) - 63.0f) < 1e-4f);
  assert(fabsf(tracker.advance(200, 45, -45, false) - 54.0f) < 1e-4f);
  assert(fabsf(tracker.advance(200, -30, 60, true) - (-30.0f)) < 1e-4f);
  assert(fabsf(tracker.advance(200, -30, 0, false) - (-30.0f)) < 1e-4f);

  // Mode 26 (Rotating Plane) held static at 0 deg/s illuminates exact user-frame angles.
  SpatialEffects effects;
  const SpatialPoint pFront = makePoint(0, 5000, 3000);
  const SpatialPoint pBack = makePoint(0, 5000, -3000);
  const SpatialPoint pRight = makePoint(3000, 5000, 0);
  const SpatialPoint pLeft = makePoint(-3000, 5000, 0);
  const SpatialPoint pFrontRight = makePoint(diag, 5000, diag);
  const SpatialPoint pFrontLeft = makePoint(-diag, 5000, diag);

  effects.advance(26, 33, 5, 16, 0.0f, 65, 0.0f, 0.0f);
  assert(effects.sample(pFront).first > 200);
  assert(effects.sample(pBack).first > 200);
  assert(effects.sample(pRight).first == 0);
  assert(effects.sample(pLeft).first == 0);
  // Global 45 deg offset brings raw45 onto the 0 deg user-frame plane.
  assert(effects.sample(userFront).first > 200);

  effects.advance(26, 33, 5, 16, 0.0f, 65, 90.0f, 0.0f);
  assert(effects.sample(pRight).first > 200);
  assert(effects.sample(pLeft).first > 200);
  assert(effects.sample(pFront).first == 0);
  assert(effects.sample(pBack).first == 0);

  effects.advance(26, 33, 5, 16, 0.0f, 65, 45.0f, 0.0f);
  assert(effects.sample(pFrontRight).first > 200);
  assert(effects.sample(pFrontLeft).first == 0);

  effects.advance(26, 33, 5, 16, 0.0f, 65, -45.0f, 0.0f);
  assert(effects.sample(pFrontLeft).first > 200);
  assert(effects.sample(pFrontRight).first == 0);

  // Mode 25 (Double Helix) held static at 0 deg/s stays fixed, shifts cleanly with baseRotationDeg,
  // and spins in the same positive direction as baseRotationDeg.
  const SpatialPoint h0 = makePoint(3000, 0, 0);
  const SpatialPoint hBack = makePoint(0, 0, -3000);
  effects.advance(25, 33, 5, 16, 0.0f, 65, 0.0f, 0.0f);
  auto firstA = effects.sample(h0);
  effects.advance(25, 500, 5, 16, 0.0f, 65, 0.0f, 0.0f);
  auto firstB = effects.sample(h0);
  assert(firstA.first == firstB.first && firstA.second == firstB.second);
  assert(firstA.first > 200);
  assert(effects.sample(hBack).first == 0);

  effects.advance(25, 33, 5, 16, 0.0f, 65, 90.0f, 0.0f);
  assert(effects.sample(hBack).first > 200);
  assert(effects.sample(h0).first == 0);

  // Positive rotation speed advances strand A in the same direction (+90 deg after 5 * 200ms at 90 deg/s).
  effects.advance(26, 33, 5, 16, 0.0f, 65, 0.0f, 0.0f); // switch away
  effects.advance(25, 0, 5, 16, 0.0f, 65, 0.0f, 90.0f);  // enter mode 25 at phase 0
  for (int step = 0; step < 5; ++step)
    effects.advance(25, 200, 5, 16, 0.0f, 65, 0.0f, 90.0f);
  assert(effects.sample(hBack).first > 200);
  assert(effects.sample(h0).first == 0);

  // Reverse direction spins the helix the other way (-90 deg after the same interval).
  const SpatialPoint hFront = makePoint(0, 0, 3000);
  effects.advance(26, 33, 5, 16, 0.0f, 65, 0.0f, 0.0f);
  effects.advance(25, 0, 5, 16, 0.0f, 65, 0.0f, 90.0f, -1.0f);
  for (int step = 0; step < 5; ++step)
    effects.advance(25, 200, 5, 16, 0.0f, 65, 0.0f, 90.0f, -1.0f);
  assert(effects.sample(hFront).first > 200);
  assert(effects.sample(h0).first == 0);

  // Width scale thickens the rotating plane without moving its angle.
  const SpatialPoint offPlane = makePoint(600, 5000, 0);
  effects.advance(26, 33, 5, 16, 0.0f, 65, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
  assert(effects.sample(offPlane).first == 0);
  effects.advance(26, 33, 5, 16, 0.0f, 65, 0.0f, 0.0f, 1.0f, 1.0f, 4.0f);
  assert(effects.sample(offPlane).first > 40);

  assert(SpatialRotation::modeSupportsRotation(6));
  assert(SpatialRotation::modeSupportsRotation(22));
  assert(SpatialRotation::modeSupportsRotation(32));
  assert(SpatialRotation::defaultEffectLook(30).background == 22);
  assert(SpatialRotation::defaultEffectLook(25).background == 0);
  assert(SpatialRotation::defaultEffectLook(0).background == 255);
  assert(SpatialRotation::defaultEffectLook(0).direction == 1);
}

static void testHelixStrandsStayContinuousAcrossWrap() {
  SpatialEffects effects;
  effects.advance(25, 0, 5, 16, 0.0f, 65, 0.0f, 50.0f);
  SpatialLevels previous[72]{};
  int maxJumpA = 0, maxJumpB = 0;
  // 50 deg/s crosses the 360 deg phase wrap after 7.2 s; 12 s covers it twice over the probe ring.
  for (int step = 0; step < 600; ++step) {
    effects.advance(25, 20, 5, 16, 0.0f, 65, 0.0f, 50.0f);
    for (int k = 0; k < 72; ++k) {
      SpatialPoint p{};
      p.status = 2;
      p.y = 3000;
      p.angle = uint16_t(k * 65536 / 72);
      const SpatialLevels now = effects.sample(p);
      if (step > 0) {
        maxJumpA = std::max(maxJumpA, std::abs(int(now.first) - int(previous[k].first)));
        maxJumpB = std::max(maxJumpB, std::abs(int(now.second) - int(previous[k].second)));
      }
      previous[k] = now;
    }
  }
  assert(maxJumpA < 40);
  assert(maxJumpB < 40);
}

static void testShockwaveMultiWaveAnd3DOrigin() {
  SpatialEffects effects;
  // Enter mode 29 with heading pointing right (+X, baseRotationDeg = 0 -> nx=1, nz=0).
  effects.advance(29, 0, 5, 16, 0.0f, 80, 90.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 4, false);
  // Trigger first wave with beatHit; then advance and trigger a second wave while the first is still alive.
  effects.advance(29, 33, 5, 16, 0.9f, 80, 90.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 4, true);
  for (int i = 0; i < 12; ++i)
    effects.advance(29, 33, 5, 16, 0.1f, 80, 90.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 4, false);
  effects.advance(29, 33, 5, 16, 0.9f, 80, 90.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 4, true);
  effects.advance(29, 33, 5, 16, 0.1f, 80, 90.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 4, false);

  // Sample points at identical radius on opposite sides of Z (heading 90 deg shifts origin toward -Z).
  bool sawFront = false, sawWake = false, sawAsymmetry = false;
  for (int h = 1; h <= 9; ++h) {
    const SpatialPoint pNegZ = makePoint(0, int16_t(h * 1000), -2500);
    const SpatialPoint pPosZ = makePoint(0, int16_t(h * 1000), 2500);
    const auto a = effects.sample(pNegZ);
    const auto b = effects.sample(pPosZ);
    if (a.first > 20 || b.first > 20) sawFront = true;
    if (a.second > 10 || b.second > 10) sawWake = true;
    if (std::abs(int(a.first) - int(b.first)) > 15) sawAsymmetry = true;
  }
  assert(sawFront && sawWake && sawAsymmetry);
}

int main() {
  testRotationMathAndModes();
  testHelixStrandsStayContinuousAcrossWrap();
  testShockwaveMultiWaveAnd3DOrigin();
  SpatialPoint tree[500]{};
  for (int i = 0; i < 500; i++) {
    float h = i / 499.f, a = i * .21f, r = 3000 * (1 - h);
    tree[i] = {int16_t(r * cosf(a)),
               int16_t(h * 10000),
               int16_t(r * sinf(a)),
               2,
               255,
               uint16_t(r),
               uint16_t(int(a * 10430.38f))};
  }
  SpatialEffects effects;
  for (int m = 25; m <= 32; m++) {
    unsigned light = 0;
    auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 1000; frame++) {
      effects.advance(m, 33, 5, 16, frame % 18 == 0 ? .9f : .04f);
      for (const auto &p : tree) {
        auto levels = effects.sample(p);
        light += levels.first + levels.second;
      }
      for (uint8_t status : {0, 1}) {
        SpatialPoint missing{};
        missing.status = status;
        auto dark = effects.sample(missing);
        assert(!dark.first && !dark.second);
      }
    }
    assert(light > 0);
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start);
    printf("Mode %d, 500 points: %.1f us/frame (host geometry only)\n", m,
           us.count() / 1000.);
  }
}
