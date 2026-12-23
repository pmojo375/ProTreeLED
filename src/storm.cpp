#include "stageSpace.h"
#include "spatialMap.h"
namespace Stage {
namespace {
struct Segment {
  Vec a, d;
  float inv, depth;
};
struct Tempest {
  Random rng;
  Segment line[32];
  int count, returns;
  float age, interval, delay, gain, heading, jitter, duration, tail;
  Vec impact, cloud;
  void add(Vec a, Vec b, float depth) {
    Vec d = b - a;
    line[count++] = {a, d, 1.f / fmaxf(.00001f, d.norm2()), depth};
  }
  void start(const Step& s, float rotation, float density, float turbulence) {
    count = 0;
    age = -.32f;
    gain = .68f + .32f * rng.unit();
    interval = (1.05f + 1.8f * rng.unit()) * (1.f + 3.f * (1.f - density));
    heading = rotation + rng.unit();
    duration = .095f + .09f * rng.unit();
    returns = 2 + int(rng.unit() * 2);
    delay = duration + .08f + .12f * rng.unit();
    tail = 0;
    jitter = 0;
    Vec a = shell(1, heading);
    cloud = shell(.81f, heading);
    for (int i = 1; i <= 12; i++) {
      float h = 1.f - i / 12.f;
      heading += rng.signedUnit() * .075f * turbulence;
      Vec b = shell(h, heading);
      add(a, b, 1);
      if (i > 1 && i < 11 && rng.unit() < .65f * s[P2] * .01f) {
        float side = rng.signedUnit() * .12f;
        Vec q = shell(h - .048f, heading + side);
        add(b, q, .67f);
        add(q, shell(h - .13f, heading + side * 1.6f), .42f);
      }
      a = b;
    }
    impact = a;
  }
};
Tempest sky;
float segmentDistance2(const Segment& seg, Vec p) {
  Vec v = p - seg.a;
  return (v - seg.d * clamp01(v.dot(seg.d) * seg.inv)).norm2();
}
} // namespace
void storm(const Step& s, float t, float dt, bool entering) {
  const auto look = Stage::look(Storm);
  float direction = look.direction;
  float spin = (getModeBaseRotation(Storm) + direction * getModeRotationSpeed(Storm) * t) / 360.f;
  float density = clamp01(s[P1] * .01f * look.density * .01f);
  if (entering)
    sky.start(s, spin, density, .35f + .01625f * look.turbulence);
  sky.age += dt;
  if (sky.age >= sky.interval) {
    float overshoot = fminf(.2f, sky.age - sky.interval);
    sky.start(s, spin, density, .35f + .01625f * look.turbulence);
    sky.age += overshoot;
  }
  if (sky.age >= sky.delay && sky.returns > 0) {
    sky.tail = sky.delay;
    sky.delay += .115f + sky.rng.unit() * .18f;
    --sky.returns;
    sky.jitter = sky.rng.signedUnit() * .028f;
    sky.gain = .46f + .43f * sky.rng.unit();
  }
  float now = sky.age - sky.tail;
  float travel = sky.tail > 0 ? .052f : sky.duration;
  float persistence = .034f + .0021f * s[P6] * look.persistence / 45.f;
  float power = density > 0 ? s[P0] * .01f : 0.f;
  float leader = clamp01(now / travel);
  // Let the core go dark between returns, leaving a dim ionized halo.
  float decay = fmaxf(0, now - travel);
  float strike = now >= 0 ? power * sky.gain * expf(-decay / (.022f + .14f * persistence)) : 0;
  float air = now >= 0 ? power * sky.gain * expf(-decay / persistence) : 0;
  float width = fminf(.18f, .024f + s[P3] * .0012f * look.width / 16.f);
  float pre = power * smoothPulse(sky.age + .093f, .21f);
  float impactAge = sky.age - sky.duration;
  CRGB bolt{uint32_t(s[Primary])};
  CRGB purple{uint32_t(s[Secondary])};
  const CRGB bg = dim(effectBackgroundColor, effectBackgroundLevels[Storm] / 255.f);
  for (int j = 0; j < placed; j++) {
    int i = indices[j];
    Vec p = points[i].p;
    // Two drifting octaves of 3D coherent noise sculpt the clouds.
    const uint16_t x = uint16_t(int(p.x * 890 + t * 41)), y = uint16_t(int(p.y * 890 - t * 37)),
                   z = uint16_t(int(p.z * 890 + t * 23));
    float noise = (inoise8(x, y, z) * .72f + inoise8(x * 2, y * 2, z * 2) * .28f) / 255.f;
    CRGB c = dim(mix(CRGB(3, 16, 92), purple, ease(noise)),
                 s[P4] * .01f * (.08f + noise * noise * 1.4f) * (.47f + .68f * p.y));
    if (pre > 0)
      c += dim(bolt, .49f * pre * smoothPulse((p - sky.cloud).length(), .38f));
    if (air > .008f && p.y > 1 - leader - .18f) {
      Vec q = p;
      q.x += sky.jitter * 4 * p.y * (1 - p.y);
      float light = 0, halo = 0;
      for (int k = 0; k < sky.count; k++) {
        const Segment& seg = sky.line[k];
        if (seg.a.y < 1 - leader || p.y > seg.a.y + .21f || p.y < seg.a.y + seg.d.y - .21f)
          continue;
        float d2 = segmentDistance2(seg, q);
        if (d2 > .0729f)
          continue;
        float d = sqrtf(d2);
        light = fmaxf(light, seg.depth * smoothPulse(d, width * (.5f + .5f * seg.depth)));
        halo = fmaxf(halo, seg.depth * smoothPulse(d, .25f));
      }
      c += dim(bolt, strike * light * 1.5f + air * halo * .33f);
      c += dim(CRGB::White, strike * light * .87f);
    }
    if (impactAge >= 0 && p.y < .22f) {
      float d = (p - sky.impact).length();
      c += dim(bolt, power * (smoothPulse(d, .19f) * smoothPulse(impactAge, .73f) +
                              smoothPulse(p.y, .14f) * smoothPulse(d - impactAge * .92f, .125f) * .74f));
    }
    leds[i] = (dim(c, look.intensity / 255.f) + dim(bolt, look.background / 255.f)) | bg;
  }
  if (impactAge > 0 && density > 0 && s[P0] && s[P5])
    for (int j = 0; j < s[P5] / 3; j++) {
      float h = 1 - fract(impactAge * (1.25f + hash(j)) + hash(j, 51));
      glow(shell(h, hash(j, 36)), .084f, CRGB(72, 155, 255),
           .56f * ease(impactAge * 3) * look.intensity / 255.f);
    }
}
} // namespace Stage
