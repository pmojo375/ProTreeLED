#include "showOff.h"
#include "animationPrimitives.h"
#include "ledFunctions.h"
#include "spatialMap.h"

namespace ShowOff {
namespace {
using Animation::clamp01;
using Animation::smoothPulse;

// Mix the layers before clipping. All colors are in LED channel units.
struct Light {
  float r, g, b;
  Light operator+(Light v) const { return {r + v.r, g + v.g, b + v.b}; }
  Light operator*(float v) const { return {r * v, g * v, b * v}; }
  CRGB rgb() const {
    return CRGB(uint8_t(fminf(255.f, r)), uint8_t(fminf(255.f, g)), uint8_t(fminf(255.f, b)));
  }
};
constexpr Light gold{255, 125, 12}, rose{255, 6, 65}, cyan{0, 205, 255},
                mint{0, 255, 121}, violet{109, 9, 255}, blue{5, 28, 255},
                ice{166, 233, 255}, ivory{255, 219, 142};
constexpr Light colors[] = {gold, rose, violet, cyan, mint, ice};
float fract(float x) { return x - floorf(x); }
float wave(float turns) { return Animation::sineWave(turns * 6.2831853f); }
float ease(float x) {
  x = clamp01(x);
  return x * x * (3.f - 2.f * x);
}
float stripe(float turns, float width) {
  return smoothPulse(fract(turns + .5f) - .5f, width);
}

struct Pixel {
  float h, angle;   // base to tip, turns around the trunk
  float seed, speed;
};

// Local time and stable per-LED seeds make every frame seekable. No particle
// buffers, random draws or feedback from the previous effect are needed.
Light sample(Scene scene, float t, const Pixel& p, float flash) {
  const float h = p.h, a = p.angle;
  const float glint = stripe(p.seed + t * (.45f + .75f * p.speed), .095f);
  switch (scene) {
    case Scene::Embers: {
      const float front = 1.15f * ease(t / 8.f);
      const float behind = ease((front - h + .08f) * 6.f);
      const float spark = smoothPulse(h - front, .085f);
      return (gold * (spark * (.3f + .7f * p.speed) + behind * .13f) +
              ivory * (glint * behind * .85f) + blue * (behind * .25f * h)) * ease(t / 1.4f);
    }
    case Scene::Ribbons: {
      // Two strands unwind, cross and accelerate in opposite directions.
      const float spin = t * (.10f + .021f * t);
      const float twist = h * (1.3f + .55f * wave(t * .16f));
      const float left = stripe(a + twist - spin, .19f);
      const float right = stripe(a - twist + spin + .5f, .19f);
      return blue * .09f + cyan * left + rose * right +
             ivory * (left * right + glint * .22f);
    }
    case Scene::Fans: {
      const float crest = .48f + .28f * (wave(3.f * a + t * .32f) - .5f)
                                + .32f * (wave(a - t * .18f) - .5f);
      const float curtain = stripe(4.f * a - h * .55f + t * .4f, .42f);
      const float drift = wave(.7f * h + a * 2.f - t * .23f);
      const float bloom = smoothPulse(h - crest, .54f);
      return (mint * drift + cyan * (1.f - drift)) * (bloom * (.18f + curtain * .82f)) +
             violet * ((1.f - bloom) * (.1f + .6f * curtain)) +
             ice * smoothPulse(h - crest, .055f);
    }
    case Scene::Mirrors: {
      const int beat = int(t * 2.f);
      const float phase = fract(t * 2.f);
      const float distance = fabsf(2.f * h - 1.f);
      const float center = beat % 2 ? phase : 1.f - phase;
      const float ring = smoothPulse(distance - center, .23f);
      const float hit = smoothPulse(phase, .43f) * flash;
      return colors[(beat / 2) % 6] * (ring + .34f * smoothPulse(distance - center, .52f)) +
             colors[(beat / 2 + 3) % 6] * stripe(a * 3.f + t * .42f, .25f) * .32f +
             ivory * (hit * (.12f + smoothPulse(distance - center, .38f)));
    }
    case Scene::Lift: {
      // Pull the entire tree up to a single point and hold a short blackout.
      const float u = ease(t / 3.45f);
      const float trail = ease((h - u + .15f) * 6.f);
      return (violet * (.5f * trail * stripe(a * 3.f + h + t * .75f, .39f)) +
              gold * smoothPulse(h - u, .14f) + ivory * smoothPulse(h - u, .04f) +
              ice * (glint * trail)) * (1.f - ease((t - 3.35f) / .35f));
    }
    case Scene::Fireworks: {
      // A shell each second. Let the previous shell's glitter fall through
      // the next launch, with the first burst at the tip after Liftoff.
      Light out = blue * .045f;
      for (int n = int(t); n >= 0 && n >= int(t) - 1; --n) {
        const float age = t - n;
        const float y = n == 0 ? 1.f : .25f + .55f * fract(n * .618f);
        const float x = (fract(a - n * .382f + .5f) - .5f) * (1.f - .75f * y);
        const float dy = h - y + .29f * age * age;
        const float radius = sqrtf(x * x * 1.65f + dy * dy);
        const float shell = smoothPulse(radius - .70f * ease(age * .91f), .115f);
        const float fade = 1.f - ease((age - .35f) / 1.36f);
        out = out + colors[(n * 5) % 6] * (shell * (.28f + p.speed) * fade) +
              ivory * ((glint * age * fade + shell * glint) * 1.4f) +
              ice * (flash * smoothPulse(age, .23f) * (.22f + smoothPulse(radius, .4f)));
      }
      return out;
    }
    case Scene::Chase: {
      const int beat = int(t * 2.f);
      const float phase = fract(t * 2.f);
      const float spin = t * .28f + ease(phase) * .25f + beat * .25f;
      const float lane = 2.f * a + .30f * wave(h * 1.5f - t * .5f) - spin;
      const float band = stripe(h * 2.f - t, .28f);
      return colors[(beat / 4) % 6] * stripe(lane, .32f) +
             colors[(beat / 4 + 3) % 6] * stripe(lane + .5f, .28f) * (.3f + .7f * band) +
             ivory * (band * flash * smoothPulse(phase, .46f));
    }
    case Scene::Finale: {
      // Accelerating corkscrew with alternating half-second color punches.
      const int beat = int(t * 2.f);
      const float phase = fract(t * 2.f);
      const float twist = a * 2.f - t * (.6f + t * .12f) + 2.f * h;
      const float punch = flash * smoothPulse(phase, .57f);
      const float sector = stripe(a * 2.f + .5f * beat, .32f);
      const float intensity = .62f + .38f * smoothPulse(phase, .65f);
      return colors[beat % 6] * ((.06f + stripe(twist, .31f)) * intensity) +
             colors[(beat + 2) % 6] * (stripe(twist + .5f, .28f) * intensity) +
             ivory * (punch * (.09f + sector * .66f) + glint * .62f);
    }
    case Scene::Snow: {
      const float fall = stripe(h + t * .43f + p.seed * .32f, .21f);
      const float dusk = 1.f - ease((h + t * .39f - 1.20f) * 3.f);
      return (gold * (.17f + .78f * fall) + ivory * glint +
              ivory * (flash * .38f * smoothPulse(t, .47f))) * dusk;
    }
  }
  return {};
}
} // namespace

void render(uint32_t positionMs, uint8_t flashLevel) {
  const float now = positionMs * .001f;
  const Cue* cue = score;
  for (const auto& candidate : score) {
    if (candidate.start > now) break;
    cue = &candidate;
  }
  const float t = now - cue->start;
  const float blend = cue->fadeIn > 0.f ? ease(t / cue->fadeIn) : 1.f;
  const float flash = flashLevel / 255.f;
  const SpatialPoint* map = renderMapPoints();
  for (int i = 0; i < NUM_LEDS; ++i) {
    const bool placed = map && map[i].valid();
    const Pixel p{
        placed ? clamp01(map[i].height()) : float(i) / (NUM_LEDS - 1),
        placed ? map[i].angle / 65536.f : float(i % 24) / 24.f,
        Animation::sparkleRank(i, 19) / 256.f, Animation::sparkleRank(i, 91) / 256.f};
    Light light = sample(cue->scene, t, p, flash);
    if (blend < 1.f && cue != score) {
      const Cue& prev = cue[-1];
      light = sample(prev.scene, now - prev.start, p, flash) * (1.f - blend) + light * blend;
    }
    leds[i] = light.rgb();
  }
}
} // namespace ShowOff
