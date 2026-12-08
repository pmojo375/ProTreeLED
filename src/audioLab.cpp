#include "audioLab.h"
#include "reactorMix.h"
#include "effectInternals.h"
#include "ledFunctions.h"
#include "spatialMap.h"
#include "animationPrimitives.h"
#include <Preferences.h>
#include <math.h>

std::atomic<int> labLayers{31}, labGain{100}, labDecay{65}, labSpeed{50};

ReactorSetting reactorMix[ReactorControlCount] = {
  {"Reactor Layers", 31, {3}}, {"Music Influence", 100, {35}},
  {"Aurora Level", 100, {85}}, {"Ring Level", 100, {50}},
  {"Treble Level", 100, {45}}, {"Snare Level", 100, {35}}, {"Hat Level", 100, {30}}
};

void saveReactorSetting(ReactorControl index, int value) {
  auto& setting = reactorMix[index];
  value = constrain(value, 0, setting.maximum);
  if (setting.value.exchange(value) == value) return;
  Preferences prefs;
  if (prefs.begin("reactor-mix", false)) {
    prefs.putInt(setting.key, value);
    prefs.end();
  }
}

namespace {
constexpr float kTwoPi = 6.2831853f;
enum Layer { Aurora = 1, Rings = 2, Treble = 4, Snare = 8, Hat = 16 };

struct BeatRing {
  float height = 2.f;
  float strength = 0.f;
  uint8_t colorIndex = 0;
};

struct SnareBurst {
  float x = 0.f, y = 0.5f, z = 0.f;
  float energy = 0.f;
  uint8_t colorIndex = 0;
};

struct MusicMotion {
  BeatRing rings[6];
  unsigned nextRing = 0;
  SnareBurst snareBurst;
  uint32_t lastBeat = 0, lastSnare = 0, lastHat = 0;
  float smoothBass = 0, smoothMid = 0, smoothHigh = 0;
  float phase = 0, hat = 0, freqShift = 0;
  uint16_t snareSeed = 0, hatSeed = 0;
};
MusicMotion motion;

float sampleBandInterpolated(const AudioFrame& audio, float norm) {
  const float pos = Animation::clamp01(norm) * (FFT_BANDS - 1);
  const int lo = int(pos);
  const int hi = lo + 1 < FFT_BANDS ? lo + 1 : FFT_BANDS - 1;
  const float frac = pos - lo;
  return audio.bands[lo] + (audio.bands[hi] - audio.bands[lo]) * frac;
}

void renderSpectrumAurora(const AudioFrame& audio, float dt, float gain, float speed, bool entering) {
  if (entering) {
    motion.phase = 0.f;
    motion.freqShift = 0.f;
    motion.smoothBass = 0.f;
    motion.smoothHigh = 0.f;
  }
  const float blend = Animation::smoothingTimeConstant(dt, 0.16f);
  const float targetBass = Animation::clamp01(audio.bass * 0.7f + fmaxf(0.f, audio.vibeBass - 0.5f) * 0.45f);
  const float targetHigh = Animation::clamp01(audio.treble * 0.85f + fmaxf(0.f, audio.vibeTreble - 0.6f) * 0.35f);
  motion.smoothBass = Animation::approach(motion.smoothBass, targetBass, blend);
  motion.smoothHigh = Animation::approach(motion.smoothHigh, targetHigh, blend);

  // Gently drift palette offset toward the dominant pitch while keeping motion fluid.
  const float domNorm = audio.dominantFreqHz > 0.f
      ? Animation::clamp01((log2f(fmaxf(55.f, audio.dominantFreqHz) / 55.f)) / 6.86f)
      : 0.25f;
  motion.freqShift = Animation::approach(
      motion.freqShift, domNorm * 96.f, Animation::smoothingTimeConstant(dt, 0.6f));
  motion.phase = fmodf(motion.phase + dt * speed * (0.18f + 0.35f * motion.smoothBass), 1.f);

  const float angle = motion.phase * kTwoPi;
  const uint8_t paletteBase = uint8_t(motion.phase * 255.f + motion.freqShift);
  const float beatGlow = (audio.hits & (AudioHitBeat | AudioHitKick)) ? 0.22f : 0.f;

  for (int i = 0; i < NUM_LEDS; ++i) {
    SpatialPoint p{};
    const bool mapped = spatialPoint(i, p);
    const float y = mapped ? Animation::clamp01(p.height()) : float(i) / (NUM_LEDS - 1);
    const float turn = mapped ? p.angle / 65536.f : float(i % 24) / 24.f;
    const float x = mapped ? p.x * 0.0001f : cosf(turn * kTwoPi) * 0.25f * (1.f - 0.75f * y);
    const float z = mapped ? p.z * 0.0001f : sinf(turn * kTwoPi) * 0.25f * (1.f - 0.75f * y);

    // Map all 16 FastLED EQ bins continuously up the tree (bass at base, treble at crown)
    // and ripple them across volumetric 3D aurora curtains.
    const float bandVal = sampleBandInterpolated(audio, y);
    const float curtain = Animation::sineWave(
        x * 11.f + z * 7.f + y * 9.f - angle + 0.9f * sinf(y * 6.f + angle * 0.5f));
    const float detail = Animation::sineWave(
        turn * kTwoPi * 2.f - y * 7.f + angle * 1.6f);
    const float energy = Animation::clamp01(
        gain * (bandVal * (0.35f + 0.65f * curtain) + motion.smoothBass * (1.f - y) * 0.28f + beatGlow * (1.f - y)));
    const uint8_t colorIdx = uint8_t(paletteBase + y * 150.f + curtain * 36.f);
    CRGB color = ColorFromPalette(currentPalette, colorIdx, uint8_t(255.f * energy), LINEARBLEND);

    // Orbiting treble ribbon shimmer on high energy.
    const float ribbon = Animation::periodicPulse(turn + y * 1.4f - motion.phase * 1.8f, 0.14f);
    const float shimmer = Animation::clamp01(gain * motion.smoothHigh * ribbon * (0.4f + 0.6f * detail));
    if (shimmer > 0.01f) {
      color += ColorFromPalette(currentPalette, uint8_t(colorIdx + 96),
                                uint8_t(190.f * shimmer), LINEARBLEND);
    }
    leds[i] = color;
  }
}
} // namespace

void loadAudioLabSettings() {
  Preferences prefs;
  if (prefs.begin("reactor-mix", true)) {
    for (auto& setting : reactorMix) {
      const int value = prefs.getInt(setting.key, setting.value.load());
      setting.value.store(constrain(value, 0, setting.maximum));
    }
    prefs.end();
  }
}

void renderAudioLab(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering) {
  const uint32_t now = millis();
  const float dt = fminf(0.15f, elapsed * 0.001f);
  const float gain = labGain.load() * 0.01f;
  const bool reactor = selected == 36;
  const float speed = (0.5f + labSpeed.load() * 0.02f) * (reactor ? 0.55f : 1.f);

  if (selected == 37) {
    renderSpectrumAurora(audio, dt, gain, speed, entering);
    return;
  }

  const float influence = reactor ? reactorMix[MusicInfluence].value.load() * 0.01f : 1.f;
  const uint32_t beatGap = reactor ? uint32_t(560 - 340 * influence) : 140;
  float level[5] = {1, 1, 1, 1, 1};
  if (reactor) {
    for (int i = 0; i < 5; ++i) level[i] = reactorMix[AuroraLevel + i].value.load() * 0.01f;
  }
  const float decay = Animation::decayFactor(dt, 2.8f + labDecay.load() * 0.08f);
  const int layers = selected == 35 ? labLayers.load()
                                    : reactorMix[EnabledLayers].value.load();

  // Combine FastLED's normalized Equalizer bands with MilkDrop Vibe relative energy.
  const float bass = Animation::clamp01(audio.bass * 0.65f + fmaxf(0.f, audio.vibeBass - 0.5f) * 0.45f);
  const float mid = Animation::clamp01(audio.mid * 0.65f + fmaxf(0.f, audio.vibeMid - 0.5f) * 0.45f);
  const float high = Animation::clamp01(audio.treble * 0.70f + fmaxf(0.f, audio.vibeTreble - 0.55f) * 0.40f);

  unsigned hits = 0;
  if (!audio.silent) {
    if (audio.hits & (AudioHitBeat | AudioHitKick | AudioHitBassSpike)) hits |= Rings;
    if (audio.hits & (AudioHitSnare | AudioHitMidSpike)) hits |= Snare;
    if (audio.hits & (AudioHitHiHat | AudioHitTrebSpike)) hits |= Hat;
  }

  if (entering) {
    motion = MusicMotion{};
    hits = 0;
    motion.lastBeat = now - beatGap;
    motion.lastSnare = motion.lastHat = now - 1000;
  }

  motion.phase = fmodf(motion.phase + dt * speed * 0.24f, 1.f);
  for (BeatRing& ring : motion.rings) {
    if (ring.strength > 0.f) {
      ring.height += dt * speed * 1.25f;
      if (ring.height > 1.25f) ring.strength = 0.f;
    }
  }

  if (reactor) {
    hits &= layers;
    if (influence == 0.f) hits = 0;
    if (now - motion.lastSnare < beatGap) hits &= ~Snare;
    if (now - motion.lastHat < beatGap / 2) hits &= ~Hat;
  } else {
    if (now - motion.lastSnare < 120) hits &= ~Snare;
    if (now - motion.lastHat < 75) hits &= ~Hat;
  }

  if ((hits & Rings) && now - motion.lastBeat >= beatGap) {
    BeatRing& ring = motion.rings[motion.nextRing];
    ring.height = -0.05f;
    ring.strength = Animation::clamp01(0.55f + 0.55f * bass);
    ring.colorIndex = uint8_t(motion.phase * 255.f + 40);
    motion.nextRing = (motion.nextRing + 1) % 6;
    motion.lastBeat = now;
  }
  if (hits & Snare) {
    motion.lastSnare = now;
    motion.snareSeed = random16();
    const float a = (random16() / 65536.f) * kTwoPi;
    const float sy = 0.25f + 0.50f * (random8() / 255.f);
    const float sr = 0.26f * (1.f - 0.72f * sy);
    motion.snareBurst.x = sr * cosf(a);
    motion.snareBurst.y = sy;
    motion.snareBurst.z = sr * sinf(a);
    motion.snareBurst.energy = 1.f;
    motion.snareBurst.colorIndex = uint8_t(motion.phase * 255.f + 128);
  } else {
    motion.snareBurst.energy *= decay;
  }
  if (hits & Hat) {
    motion.lastHat = now;
    motion.hat = 1.f;
    motion.hatSeed = random16();
  } else {
    motion.hat *= decay * decay;
  }

  // Smooth sustained wash separately from percussion so rests stay musical.
  const float washBlend = Animation::smoothingTimeConstant(dt, reactor ? 0.30f : 0.14f);
  motion.smoothBass = Animation::approach(motion.smoothBass, bass, washBlend);
  motion.smoothMid = Animation::approach(motion.smoothMid, mid, washBlend);
  motion.smoothHigh = Animation::approach(motion.smoothHigh, high, washBlend);

  const float ambient = reactor ? (1.f - influence) * 0.42f : 0.f;
  const float lowWash = ambient + influence * motion.smoothBass;
  const float midWash = ambient + influence * motion.smoothMid;
  const float highWash = ambient + influence * motion.smoothHigh;

  const float angle = motion.phase * kTwoPi;
  const uint8_t basePalette = uint8_t(motion.phase * 255.f);

  for (int i = 0; i < NUM_LEDS; ++i) {
    SpatialPoint p{};
    const bool mapped = spatialPoint(i, p);
    const float y = mapped ? Animation::clamp01(p.height()) : float(i) / (NUM_LEDS - 1);
    const float turn = mapped ? p.angle / 65536.f : float(i % 23) / 23.f;
    const float x = mapped ? p.x * 0.0001f : cosf(turn * kTwoPi) * 0.25f * (1.f - 0.75f * y);
    const float z = mapped ? p.z * 0.0001f : sinf(turn * kTwoPi) * 0.25f * (1.f - 0.75f * y);

    CRGB color = CRGB::Black;

    if (layers & Aurora) {
      const float wave = Animation::sineWave(x * 9.f + z * 9.f + y * 10.f - angle);
      const float energy = lowWash * (1.f - y) + midWash * (0.3f + 0.7f * y);
      const float bri = level[0] * Animation::clamp01(gain * energy * (0.20f + 0.80f * wave));
      if (bri > 0.005f) {
        color += ColorFromPalette(currentPalette,
                                  uint8_t(basePalette + y * 110.f + wave * 34.f),
                                  uint8_t(235.f * bri), LINEARBLEND);
      }
    }

    if (layers & Rings) {
      for (const BeatRing& ring : motion.rings) {
        if (ring.strength <= 0.f) continue;
        // Fade gently as the ring reaches the top so it never clips abruptly.
        const float fadeTop = Animation::clamp01((1.22f - ring.height) / 0.35f);
        const float crest = Animation::smoothPulse(y - ring.height, 0.095f + 0.035f * ring.strength);
        const float bri = level[1] * influence * fadeTop * ring.strength * Animation::clamp01(crest * gain);
        if (bri > 0.005f) {
          color += ColorFromPalette(currentPalette, ring.colorIndex,
                                    uint8_t(255.f * bri), LINEARBLEND);
        }
      }
    }

    if (layers & Treble) {
      // Counter-rotating 3D treble ribbons wrapping up the tree.
      const float helix = Animation::periodicPulse(turn * 2.f + y * 1.6f - motion.phase * 2.f, 0.16f);
      const float bri = level[2] * Animation::clamp01(highWash * gain * helix);
      if (bri > 0.005f) {
        color += ColorFromPalette(currentPalette,
                                  uint8_t(basePalette + 128 + y * 64.f),
                                  uint8_t(210.f * bri), LINEARBLEND);
      }
    }

    if ((layers & Snare) && motion.snareBurst.energy > 0.02f) {
      // Localized 3D snare flash around a random point on the tree + crisp glints.
      const float dx = x - motion.snareBurst.x;
      const float dy = y - motion.snareBurst.y;
      const float dz = z - motion.snareBurst.z;
      const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
      const float radius = 0.22f + 0.30f * (1.f - motion.snareBurst.energy);
      const float burst = Animation::smoothPulse(dist, radius) * motion.snareBurst.energy;
      const float glint = Animation::sparkleRank(i, motion.snareSeed) < 16 ? motion.snareBurst.energy * 0.75f : 0.f;
      const float bri = level[3] * influence * Animation::clamp01(fmaxf(burst, glint) * gain);
      if (bri > 0.005f) {
        CRGB accent = blend(ColorFromPalette(currentPalette, motion.snareBurst.colorIndex, 255, LINEARBLEND),
                            CRGB::White, 150);
        accent.nscale8(uint8_t(245.f * bri));
        color += accent;
      }
    }

    if ((layers & Hat) && motion.hat > 0.02f && y > 0.45f) {
      const uint8_t rank = Animation::sparkleRank(i, motion.hatSeed);
      if (rank < 28) {
        const float shimmer = (1.f - rank / 28.f) * motion.hat;
        const float bri = level[4] * influence * Animation::clamp01(shimmer * gain);
        if (bri > 0.005f) {
          CRGB spark = blend(ColorFromPalette(currentPalette, uint8_t(basePalette + 170), 255, LINEARBLEND),
                             CRGB::White, 190);
          spark.nscale8(uint8_t(230.f * bri));
          color += spark;
        }
      }
    }

    leds[i] = color;
  }
}
