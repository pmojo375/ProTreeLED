#include "stageSpace.h"
#include "spatialMap.h"
#include <math.h>

namespace Stage {
namespace {
struct Flake {
  Vec p, v;
};
struct GlobeState {
  Flake flakes[96];
  Random rng;
  Vec down;
  float spin, bed, cooldown, nextShake;
  int count;
  void reset() {
    count = 0;
    spin = bed = cooldown = 0;
    nextShake = 3.6f;
    down = {0, -1, 0};
  }
  void update(const Step& s, float t, float dt) {
    SloshInput m = readSnowMotion();
    const bool demo = s[P5] && !m.active;
    Vec target = {m.gx, m.gy, m.gz};
    if (demo)
      target = {.6f * sinf(.91f * t), -cosf(.55f * t), .32f};
    if (target.norm2() < .01f)
      target = {0, -1, 0};
    target = target * (1.f / target.length());
    down = down + (target - down) * Animation::smoothingFactor(dt, 9);
    float gain = s[P3] * .01f;
    float shake = Vec{m.ax, m.ay, m.az}.length() * gain;
    if (demo && t >= nextShake) {
      shake = 1.6f * gain;
      nextShake = t + 4.4f;
    }
    cooldown -= dt;
    if (shake > .17f && cooldown <= 0) {
      float power = fminf(2.8f, shake) * 1.05f;
      for (int i = 0; i < count; i++) {
        Vec jet = {rng.signedUnit(), rng.signedUnit(), rng.signedUnit()};
        flakes[i].v = flakes[i].v + (jet * .42f - down * (.65f + .6f * rng.unit())) * power;
      }
      cooldown = .21f;
      bed *= 1 - clamp01(power);
    }
    const float twist = (demo ? 3.6f * sinf(t * 1.9f) : m.yawRate) * gain;
    if (fabsf(twist) > fabsf(spin))
      spin = fmaxf(-9.f, fminf(9.f, twist));
    else
      spin *= expf(-dt * 1.8f);
    const int desired = 1 + 95 * s[P0] / 100;
    while (count < desired) {
      Flake& f = flakes[count++];
      f.p = shell(.08f + .9f * rng.unit(), rng.unit()) * .94f;
      f.v = {0, 0, 0};
    }
    count = desired;
    dt = fminf(dt, .5f); // bound catch-up work after a scan or long pause
    const int steps = 1 + int(dt * 75);
    const float h = dt / steps;
    const float damp = expf(-h * (.58f + .036f * s[P2]));
    const float ca = cosf(h * spin), sa = sinf(h * spin);
    int resting = 0;
    for (int i = 0; i < count; i++) {
      Flake& f = flakes[i];
      const float gust = .21f * clamp01(f.v.length() * 3.f + fabsf(spin));
      Vec force =
          down * (s[P1] * .009f) + Vec{cosf(3 * t + i), .32f * fabsf(spin), sinf(2 * t + i)} * gust;
      for (int k = 0; k < steps; k++) {
        f.v = (f.v + force * h) * damp;
        f.p = f.p + f.v * h;
        if (f.p.y < 0 || f.p.y > 1) {
          f.p.y = clamp01(f.p.y);
          f.v.y *= -.15f;
        }
        float r = fmaxf(.025f, radius(f.p.y));
        float d = sqrtf(f.p.x * f.p.x + f.p.z * f.p.z);
        if (d > r) {
          Vec normal = {f.p.x / d, 0, f.p.z / d};
          f.p = f.p - normal * (d - r);
          f.v = f.v - normal * (1.12f * fmaxf(0.f, f.v.dot(normal)));
        }
        const float x = f.p.x;
        f.p.x = ca * x - sa * f.p.z;
        f.p.z = sa * x + ca * f.p.z;
      }
      if (f.v.norm2() < .0064f)
        ++resting;
    }
    bed += Animation::smoothingFactor(dt, 2.3f) * (float(resting) / count - bed);
    // Project the settled fraction onto the support plane facing gravity.
    float edge = -10;
    for (int j = 0; j < placed; j++)
      edge = fmaxf(edge, points[indices[j]].p.dot(down));
    float depth = .38f * bed * s[P4] * .01f * sqrtf(count / 96.f);
    for (int j = 0; j < placed; j++) {
      int i = indices[j];
      float gap = edge - points[i].p.dot(down);
      float cover = ease((depth - gap - .028f * hash(i)) / .075f);
      leds[i] = mix(dim(warm(s, i), .22f + .16f * wave(.21f * t + hash(i))), CRGB(164, 209, 255), cover);
    }
    for (int i = 0; i < count; i++) {
      const Flake& f = flakes[i];
      // Soft depth projection keeps internal flakes visible on a sparse shell.
      Vec p = f.p;
      float d = sqrtf(p.x * p.x + p.z * p.z);
      float scale = 1.f + .8f * (radius(p.y) / fmaxf(.02f, d) - 1.f);
      p.x *= scale;
      p.z *= scale;
      float moving = clamp01(5.f * f.v.length() + fabsf(spin));
      glow(p, .078f + .024f * hash(i), CRGB(212, 237, 255),
           (.14f + .86f * moving) * (.65f + .35f * wave(t + i)));
    }
  }
};
GlobeState globe;

struct Frost {
  float arrival[NUM_LEDS], last;
  bool spread[NUM_LEDS];
  int remaining;
  Random rng;
  float age;
  void seed(const Step& s) {
    remaining = placed;
    age = last = 0;
    for (int j = 0; j < placed; ++j) {
      int i = indices[j];
      arrival[i] = 1e6f;
      spread[i] = false;
    }
    for (int k = 0; k < s[P1] && k < placed; k++) {
      int j = int(rng.unit() * placed);
      while (arrival[indices[j]] < 1e6f)
        j = (j + 1) % placed;
      arrival[indices[j]] = .85f + .18f * k;
    }
  }
  void update(const Step& s, float dt, bool entering) {
    if (entering)
      seed(s);
    age += dt;
    // Resolve events in time order, including multiple generations in a slow frame.
    while (remaining > 0) {
      float due = 1e6f;
      int next = -1, isolated = -1;
      for (int n = 0; n < placed; n++) {
        int i = indices[n];
        if (spread[i])
          continue;
        isolated = i;
        if (arrival[i] < due) {
          due = arrival[i];
          next = i;
        }
      }
      if (next < 0) {
        arrival[isolated] = last + .18f;
        continue;
      }
      if (due > age)
        break;
      spread[next] = true;
      --remaining;
      last = due;
      float surge = rng.unit() < .12f ? .25f : 1.f;
      for (int k = 0; k < 8; k++) {
        int j = neighbors[next][k];
        if (j < 0 || spread[j])
          continue;
        float distance = (points[next].p - points[j].p).length();
        float branch = (k > 1 && rng.unit() > s[P2] * .01f) ? 2.9f : 1.f;
        float delay = (.023f + distance * (4.3f + 6.f * rng.unit())) * branch * surge * 90.f / s[P0];
        arrival[j] = fminf(arrival[j], due + delay);
      }
    }
    const float fall = remaining ? -1.f : age - last - s[P3];
    for (int n = 0; n < placed; n++) {
      int i = indices[n];
      float t = age - arrival[i];
      const float h = points[i].p.y;
      CRGB base = dim(warm(s, i), .75f);
      if (t < -.14f) {
        leds[i] = base;
        continue;
      }
      CRGB frost = mix(CRGB(uint32_t(s[P6])), CRGB(uint32_t(s[P7])), hash(i));
      frost = dim(frost, .62f + .26f * wave(t * .29f + hash(i)));
      if (hash(i, 81) < s[P4] * .01f)
        frost += dim(CRGB::White, stripe(hash(i) + age * .61f, .055f));
      if (t >= 0)
        frost = mix(frost, CRGB::White, smoothPulse(t, .28f));
      float release = fall - .48f * (1 - h) - .23f * hash(i);
      float restore = ease((fall - 1.04f - .75f * h) * 1.44f);
      CRGB c = mix(base, frost, ease((t + .14f) / .14f));
      if (fall >= 0) {
        c += dim(CRGB::White, s[P5] * .01f * smoothPulse(release, .09f));
        c = mix(dim(c, 1.f - ease(release * 5.f)), base, restore);
      }
      leds[i] = c;
    }
    if (fall >= 0) {
      // Seed the fragments at real frozen lights, then follow ballistic arcs.
      for (int n = 0; n < placed; n += 4) {
        int i = indices[n];
        Vec p = points[i].p;
        float u = fall - .48f * (1 - p.y) - .23f * hash(i);
        if (u <= 0 || u > 1.4f)
          continue;
        p.y += u * (.26f * hash(i) - 1.12f * u);
        float r = radius(p.y);
        Vec q = shell(p.y, points[i].angle + (hash(i, 3) - .5f) * u * .28f);
        q.x += r * .1f * sinf(i + u * 5);
        glow(q, .091f, hash(i) > .5f ? CRGB::White : CRGB(38, 125, 255), s[P5] * .014f);
      }
    }
    if (fall > 3.f)
      seed(s);
  }
};
Frost frost;

// The integral of a travelling wind field gives each flake a continuous
// trajectory. Sample that same trajectory in the past for short, curved tails.
void blizzard(const Step& s, float t) {
  const CRGB snow{uint32_t(s[Primary])}, sky{uint32_t(s[Secondary])};
  const float wind = s[P1] * .01f, surge = s[P2] * .01f;
  const float clock = t * s[P3] * .01f;
  const float storm = ease(.45f + .45f * sinf(.84f*t) + .24f * sinf(1.49f*t + 1));
  const float gust = storm * surge;
  const float drift = wind * (.135f*t - surge*(.173f*cosf(.84f*t) + .054f*cosf(1.49f*t+1)));
  const float sweep = wind * (.135f + surge*(.145f*sinf(.84f*t) + .08f*sinf(1.49f*t+1)));
  const float mist = s[P5] * .01f;
  const CRGB veil = mix(sky, snow, .36f);

  // A low sheet of blue spindrift and a softer curtain travelling up the slope.
  for (int j=0; j<placed; ++j) {
    const int i=indices[j];
    float h=points[i].p.y;
    float a=points[i].angle-drift;
    float ridge = .035f + .065f*wave(a+.23f*h);
    float bank = smoothPulse(h-ridge, .115f+.06f*gust);
    float ribbon = stripe(a+.63f*h+.09f*wave(.093f*t+h),.245f);
    float shade = (.14f+.12f*wave(a-h-.056f*t)+.45f*bank+.52f*ribbon*(.35f+gust));
    leds[i] = dim(sky, mist*shade);
    leds[i] += dim(veil, mist*bank*(.16f+.53f*gust)*ribbon);
  }

  const int count = s[P0];
  const float tail = s[P7]*.01f;
  for (int i=0; i<count; ++i) {
    float size=hash(i,93), phase=hash(i,87), seed=hash(i,11);
    // Small distant crystals linger. Larger clusters tumble through the front.
    float fall=.153f+.26f*size+.09f*phase;
    float cycle=clock*fall+hash(i,20);
    float u=fract(cycle);
    float h=1.09f-1.18f*u;
    float flutter=t*(2.6f+1.7f*phase)+tau*seed;
    float twist=.55f+.65f*phase;
    float a=seed+floorf(cycle)*.381966f + drift*twist + .036f*sinf(flutter)
            + wind*.16f*sinf(3*u+tau*phase);
    float lift=.026f*sinf(flutter*.73f)+.046f*gust*sinf(flutter+phase);
    h+=lift;
    float fade=ease(u*11.f)*ease((1-u)*11.f);
    // As the shell narrows a fixed footprint would bleach adjacent turns
    // of the LED spiral. Keep the tip granular even during a gust.
    float taper=ease((h-.42f)/.62f);
    float width=(.061f+.035f*size)*(.55f+.009f*s[P4])*(1-.52f*taper);
    float shimmer=stripe(phase+t*(.58f+.26f*seed),.10f);
    float light=(.31f+.72f*size+.21f*gust)*fade*(1-.23f*taper);
    CRGB c=mix(veil,snow,.18f+.82f*size);
    Vec head=shell(h,a);
    glow(head,width,c,light);
    if (shimmer>0 && s[P6])
      glow(head,width*1.26f,CRGB::White,light*shimmer*s[P6]*.026f);
    if (tail>0 && size>.32f) {
      const float da=sweep*twist + .036f*(2.6f+1.7f*phase)*cosf(flutter)
                     + wind*.48f*fall*s[P3]*.01f*cosf(3*u+tau*phase);
      for (int k=1; k<=2; ++k) {
        float lag=k*tail*(.066f+.041f*gust);
        glow(shell(h+lag*1.18f*fall*s[P3]*.01f,a-lag*da),width*.86f,c,
             light*tail*(k==1?.54f:.21f));
      }
    }
  }
}

void ignite(const Step& s, float age) {
  const float t = 14.f * age / s[P0];
  const float rise = clamp01((t - 3.f) * .5f);
  for (int j = 0; j < placed; ++j) {
    int i = indices[j];
    float h = clamp01(points[i].p.y);
    float distance = t - 6.f - (1.f - h);
    float lit = ease((distance - .12f - 2.35f * hash(i, 34)) / .43f);
    float sparks = stripe(hash(i) + t * (.7f + hash(i, 7)), .115f) * ease(distance * 2.f) *
                   (1.f - ease((t - 10.f) * .25f));
    CRGB c = dim(warm(s, i), lit * .86f);
    c += dim(CRGB(uint32_t(s[P3])), sparks);
    c += dim(CRGB(255, 239, 195), smoothPulse(distance, .132f));
    c += dim(CRGB::White,
             ease((t - 4.9f) * 1.55f) * smoothPulse(h - 1.f, .23f) * (1 - ease((t - 6.f) * 3)));
    leds[i] = c;
  }
  if (t < 1.f) {
    for (int i = 0; i < NUM_LEDS; i++)
      leds[i] = dim(previous[i], 1 - ease(t));
    return;
  }
  if (t < 5.75f) {
    for (int k = 0; k <= 10; k++) {
      float u = clamp01(rise - k * .013f);
      float power =
          k ? (1 - k / 11.f) * (.24f + .82f * wave(t * 4.f + hash(k))) * ease(rise * 8.f) : 1.f;
      Vec p = shell(.035f + .963f * u * u, .25f + 2.45f * u * u);
      glow(p, .154f - k * .007f, CRGB(uint32_t(s[P3])),
           power * ease((t - 1) * 3.f) * (.72f + .52f * wave(1.5f * t)) * (1 - ease((t - 5.f) * 1.5f)));
    }
  }
  for (int i = 0; i < NUM_LEDS; i++)
    leds[i].nscale8(byteLevel(s[P2] * .01f));
}
} // namespace
void winter(const Step& s, float t, float dt, bool entering) {
  if (s[ModeId] == Blizzard)
    blizzard(s, t);
  if (s[ModeId] == Frozen)
    frost.update(s, dt, entering);
  if (s[ModeId] == Globe) {
    if (entering)
      globe.reset();
    globe.update(s, t, dt);
  }
  if (s[ModeId] == Ignition)
    ignite(s, t);
}
} // namespace Stage
