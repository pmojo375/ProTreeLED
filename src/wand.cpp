#include "stageSpace.h"
namespace Stage {
namespace {
constexpr int fingers = 5;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
Touch queue[32];
int pending = 0;
struct Orb {
  bool held, merged;
  Vec pos, target;
  float charge, idle;
};
struct Pulse {
  Vec center;
  float age, energy, velocity;
  CRGB color;
};
struct Trace {
  Vec center;
  float life;
  CRGB color;
};
Orb balls[fingers];
Pulse bursts[8];
Trace trails[72];
unsigned burstIndex = 0, trailIndex = 0;
float traceClock, quiet;
int demoBeat;
void burst(Vec center, float energy, float velocity, CRGB color) {
  bursts[burstIndex++ % 8] = {center, 0, energy, velocity, color};
}
Vec locate(const Touch& e, int heading) {
  // Horizontal pad coordinates span the visible hemisphere at each elevation.
  // The map already includes the saved global camera rotation.
  return shell(e.height, .25f + heading / 360.f - asinf(e.x) / tau);
}
void drawBurst(Pulse& b, float dt, const Step& s) {
  if (b.energy <= 0)
    return;
  b.age += dt;
  if (b.velocity > 0) {
    float rise = b.age * (b.velocity - .64f * b.age);
    Vec pos = b.center;
    pos.y += rise;
    if (pos.y < .97f && b.age * 1.28f < b.velocity) {
      float angle = atan2f(pos.z, pos.x) / tau;
      pos = shell(pos.y, angle);
      glow(pos, .15f, b.color, 1.5f);
      trails[trailIndex++ % 72] = {pos, 1, b.color};
      return;
    }
    b.center = shell(fminf(.97f, pos.y), atan2f(pos.z, pos.x) / tau);
    b.velocity = 0;
    b.age = 0;
  }
  float u = b.age / (.53f + .54f * b.energy);
  if (u >= 1) {
    b.energy = 0;
    return;
  }
  float amp = s[P2] * .01f * (1.f - u);
  float radius = (.23f + .53f * b.energy) * (1 - (1 - u) * (1 - u));
  glow(b.center, .105f, b.color, 1.65f * amp, radius);
  glow(b.center, .24f, CRGB::White, 1.3f * amp * smoothPulse(u, .24f));
  if (b.energy > .24f)
    for (int i = 0; i < 24; i++) {
      float a = 2.39996f * i, h = 2 * hash(i) - 1;
      float r = sqrtf(1.f - h * h);
      Vec d = {r * cosf(a), h, r * sinf(a)};
      Vec pos = b.center + d * (radius * (.7f + .52f * hash(i, 51)));
      pos.y -= u * u * .43f;
      glow(pos, .105f, i % 3 ? b.color : CRGB::White, amp * b.energy * 1.8f);
    }
}
} // namespace
bool touch(Touch e) {
  if (e.id >= fingers || e.action > Cancel || !isfinite(e.x) || !isfinite(e.height) ||
      !isfinite(e.velocity) || fabsf(e.x) > 1 || e.height < 0 || e.height > 1 || e.velocity < 0 ||
      e.velocity > 8)
    return false;
  portENTER_CRITICAL(&lock);
  if (pending && e.action == Move && queue[pending - 1].action == Move && queue[pending - 1].id == e.id)
    queue[pending - 1] = e;
  else if (pending < 32)
    queue[pending++] = e;
  else {
    portEXIT_CRITICAL(&lock);
    return false;
  }
  portEXIT_CRITICAL(&lock);
  return true;
}
void wand(const Step& s, float t, float dt, bool entering) {
  if (entering) {
    for (auto& b : balls)
      b = {};
    for (auto& p : bursts)
      p.energy = 0;
    for (auto& l : trails)
      l.life = 0;
    quiet = 5;
    demoBeat = 0;
    traceClock = 0;
  }
  CRGB a{uint32_t(s[Primary])}, b{uint32_t(s[Secondary])};
  for (int j = 0; j < placed; j++) {
    int i = indices[j];
    leds[i] = dim(mix(b, a, points[i].p.y), s[P3] * .01f * (.36f + .38f * wave(hash(i) + t * .19f)));
  }
  Touch events[32];
  portENTER_CRITICAL(&lock);
  int n = pending;
  for (int j = 0; j < n; j++)
    events[j] = queue[j];
  pending = 0;
  portEXIT_CRITICAL(&lock);
  quiet = n ? 0.f : quiet + dt;
  for (int j = 0; j < n; j++) {
    const Touch& e = events[j];
    Orb& o = balls[e.id];
    Vec target = locate(e, s[P4]);
    if (e.action == Down)
      o = {true, false, target, target, 0, 0};
    if (!o.held)
      continue;
    o.idle = 0;
    o.target = target;
    if (e.action == Up || e.action == Cancel) {
      if (e.action == Up && !o.merged) {
        const bool flick = e.velocity > .88f;
        burst(target, flick ? .97f : .18f + .95f * clamp01((o.charge - .18f) / 1.55f),
              flick ? fminf(3.f, e.velocity * .66f + .42f) : 0.f, e.id % 2 ? b : a);
      }
      o.held = false;
    }
  }
  for (int i = 0; i < fingers; i++) {
    Orb& o = balls[i];
    if (!o.held)
      continue;
    if ((o.idle += dt) > 1.2f) {
      o.held = false;
      continue;
    }
    o.charge += dt;
    o.pos = o.pos + (o.target - o.pos) * Animation::smoothingFactor(dt, 20);
    for (int j = 0; j < i; j++) {
      Orb& other = balls[j];
      if (other.held && !other.merged && !o.merged && (o.pos - other.pos).norm2() < .009f) {
        burst((o.pos + other.pos) * .5f, 1.25f, 0, mix(a, b, .5f));
        other.merged = o.merged = true;
      }
    }
  }
  const float size = .05f + s[P0] * .00135f;
  traceClock += dt;
  bool emit = traceClock >= .042f;
  if (emit)
    traceClock = fmodf(traceClock, .042f);
  auto draw = [&](Vec p, CRGB c, float q) {
    glow(p, size * (1 + q), c, .95f + q);
    glow(p, size * .63f, CRGB::White, .6f + q * .55f);
    if (emit)
      trails[trailIndex++ % 72] = {p, 1, c};
  };
  if (s[P5] && quiet > 4) {
    Vec p = shell(.48f + .34f * sinf(t * 1.64f), .25f + .34f * sinf(t * 1.14f));
    draw(p, a, wave(t * .32f));
    if (int(t / 2.7f) != demoBeat) {
      demoBeat = int(t / 2.7f);
      burst(p, 1, demoBeat % 2 ? 1.38f : 0, b);
    }
  }
  for (int i = 0; i < fingers; i++)
    if (balls[i].held && !balls[i].merged)
      draw(balls[i].pos, i % 2 ? b : a, clamp01(balls[i].charge / 1.75f));
  for (auto& p : bursts)
    drawBurst(p, dt, s);
  for (auto& l : trails)
    if (l.life > 0) {
      l.life -= dt / (.045f + .015f * s[P1]);
      l.center.y -= dt * .09f;
      if (s[P1] && l.life > 0)
        glow(l.center, size * .72f, l.color, .58f * l.life * l.life);
    }
}
} // namespace Stage
