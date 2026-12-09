#include "liquidSlosh.h"
#include <cassert>
#include <cmath>

int main() {
  LiquidSlosh sim;
  SloshInput in;
  in.gx = 0.f;
  in.gy = -1.f;
  in.gz = 0.f;
  in.ax = 0.f;
  in.ay = 0.f;
  in.az = 0.f;
  in.yawRate = 0.f;
  in.fillLevel = 0.50f;
  in.viscosity = 0.20f;
  in.gain = 1.0f;
  in.style = 0;
  in.active = true;

  // Upright: bottom is submerged, top is dry air.
  for (int i = 0; i < 60; ++i) sim.advance(0.03f, in);
  const auto bottom = sim.sample(0.f, 0.10f, 0.f);
  const auto top = sim.sample(0.f, 0.90f, 0.f);
  assert(bottom.body > 120 && top.body == 0);

  // Tilt right (gravity +X, -Y): right side fills higher than left side.
  in.gx = 0.80f;
  in.gy = -0.60f;
  for (int i = 0; i < 90; ++i) sim.advance(0.03f, in);
  assert(sim.normalX() < -0.55f);
  const auto rightMid = sim.sample(0.55f, 0.50f, 0.f);
  const auto leftMid = sim.sample(-0.55f, 0.50f, 0.f);
  assert(rightMid.body > leftMid.body + 100);

  // Flip upside down (gravity +Y): top becomes submerged, bottom drains.
  in.gx = 0.f;
  in.gy = 1.f;
  for (int i = 0; i < 120; ++i) sim.advance(0.03f, in);
  assert(sim.normalY() < -0.85f);
  const auto invertedTop = sim.sample(0.f, 0.90f, 0.f);
  const auto invertedBottom = sim.sample(0.f, 0.10f, 0.f);
  assert(invertedTop.body > 120 && invertedBottom.body == 0);

  // Shake & swirl impulse spawns airborne splash droplets and builds energy + swirl.
  in.gy = -1.f;
  for (int i = 0; i < 60; ++i) sim.advance(0.03f, in);
  sim.triggerImpulse(1.6f, 0.8f, 0.5f, 6.0f);
  sim.advance(0.03f, in);
  assert(sim.activeDroplets() >= 3);
  assert(sim.sloshEnergy() > 0.3f);
  assert(std::fabs(sim.swirlVelocity()) > 3.f);
}
