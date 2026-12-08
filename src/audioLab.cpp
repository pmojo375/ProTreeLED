#include "audioLab.h"
#include "reactorMix.h"
#include "effectInternals.h"
#include "ledFunctions.h"
#include "spatialMap.h"
#include "animationPrimitives.h"
#include <Preferences.h>
#include <math.h>

std::atomic<int> labLayers{31}, labGain{100}, labDecay{65}, labSpeed{50};

// All keys must stay <= 15 characters for ESP32 NVS Preferences.
ReactorSetting reactorMix[ReactorControlCount] = {
  {"Reactor Layers", 31, {31}},
  {"Music Influence", 100, {80}},
  {"Aurora Level", 100, {55}},
  {"Ring Level", 100, {90}},
  {"Treble Level", 100, {70}},
  {"Snare Level", 100, {85}},
  {"Hat Level", 100, {75}},
  {"Reactor Style", 4, {0}},
  {"Audio Punch", 100, {65}},
  {"BPM Sync", 100, {75}},
  {"Color Jump", 100, {55}},
  {"Drop Impact", 100, {85}},
  {"Beat Strobe", 100, {30}},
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
enum Style {
  StyleStageShow = 0,
  StyleBpmOrbitals = 1,
  StyleFireworks = 2,
  StyleSpectralFountain = 3,
  StyleClubBeatSync = 4,
};

struct BeatRing {
  float height;
  float strength;
  uint8_t colorIndex;
};

struct SnareBurst {
  float x, y, z;
  float energy;
  uint8_t colorIndex;
};

struct FireworkSpark {
  float x, y, z;
  float vx, vy, vz;
};

struct Firework {
  bool active;
  bool exploded;
  float x, y, z;
  float apex;
  float age;
  uint8_t colorIndex;
  FireworkSpark sparks[6];
};

struct MusicMotion {
  BeatRing rings[6];
  unsigned nextRing;
  SnareBurst bursts[3];
  unsigned nextBurst;
  Firework fireworks[4];
  unsigned nextFirework;
  uint32_t lastBeat, lastSnare, lastHat, lastDrop;
  float smoothBass, smoothMid, smoothHigh;
  float phase, orbitAngle, spinDir;
  float palettePos, freqShift;
  float beatPulse, downbeatFlash, strobeFlash, dropFlash, dropWave;
  float smoothBuildup, hat;
  float quadrantAngle, quadrantEnergy;
  uint16_t snareSeed, hatSeed;
};
MusicMotion motion;

void resetMotion(uint32_t now, uint32_t beatGap) {
  motion = MusicMotion{};
  motion.spinDir = 1.f;
  motion.dropWave = 5.f;
  motion.lastBeat = now - beatGap;
  motion.lastSnare = now - 1000;
  motion.lastHat = now - 1000;
  motion.lastDrop = now - 2000;
  for (BeatRing& r : motion.rings) { r.height = 2.f; r.strength = 0.f; r.colorIndex = 0; }
  for (SnareBurst& b : motion.bursts) { b.energy = 0.f; }
  for (Firework& fw : motion.fireworks) { fw.active = false; }
}

inline float applyPunch(float x, float exponent) {
  const float c = Animation::clamp01(x);
  return c <= 0.0001f ? 0.f : powf(c, exponent);
}

inline float coneRadius(float y) {
  return 0.32f * (1.f - 0.78f * Animation::clamp01(y));
}

float sampleBandInterpolated(const float* bands, float norm) {
  const float pos = Animation::clamp01(norm) * (FFT_BANDS - 1);
  const int lo = int(pos);
  const int hi = lo + 1 < FFT_BANDS ? lo + 1 : FFT_BANDS - 1;
  const float frac = pos - lo;
  return bands[lo] + (bands[hi] - bands[lo]) * frac;
}

void spawnFirework(float startAngle, float apex, uint8_t colorIdx, bool instantExplode) {
  Firework& fw = motion.fireworks[motion.nextFirework];
  motion.nextFirework = (motion.nextFirework + 1) % 4;
  fw.active = true;
  fw.exploded = instantExplode;
  fw.apex = apex;
  fw.age = 0.f;
  fw.colorIndex = colorIdx;
  const float startY = instantExplode ? apex : 0.04f;
  const float r = coneRadius(startY) * 0.85f;
  fw.x = r * cosf(startAngle);
  fw.y = startY;
  fw.z = r * sinf(startAngle);
  for (int k = 0; k < 6; ++k) {
    const float elev = -0.6f + 1.2f * (random8() / 255.f);
    const float az = (k / 6.f) * kTwoPi + (random8() / 255.f) * 0.6f;
    const float horiz = sqrtf(fmaxf(0.f, 1.f - elev * elev));
    const float spd = 0.34f + 0.24f * (random8() / 255.f);
    fw.sparks[k].x = fw.x;
    fw.sparks[k].y = fw.y;
    fw.sparks[k].z = fw.z;
    fw.sparks[k].vx = spd * horiz * cosf(az);
    fw.sparks[k].vy = spd * elev + 0.10f;
    fw.sparks[k].vz = spd * horiz * sinf(az);
  }
}

void explodeFirework(Firework& fw) {
  fw.exploded = true;
  fw.age = 0.f;
  for (int k = 0; k < 6; ++k) {
    fw.sparks[k].x = fw.x;
    fw.sparks[k].y = fw.y;
    fw.sparks[k].z = fw.z;
  }
}

void addDropAndBuildupOverlay(CRGB& color, float x, float y, float z, float turn,
                              uint8_t basePalette, float dropImpact, float strobeLevel) {
  // Rising spiral tension during musical buildups.
  if (motion.smoothBuildup > 0.08f && dropImpact > 0.01f) {
    const float targetY = 0.15f + 0.80f * motion.smoothBuildup;
    const float spiral = Animation::periodicPulse(
        turn * 2.f + y * (2.f + 3.f * motion.smoothBuildup) - motion.phase * 5.f, 0.16f);
    const float band = Animation::smoothPulse(y - targetY, 0.22f);
    const float bri = Animation::clamp01(motion.smoothBuildup * dropImpact * spiral * band);
    if (bri > 0.01f) {
      CRGB buildColor = blend(
          ColorFromPalette(currentPalette, uint8_t(basePalette + 160), 255, LINEARBLEND),
          CRGB::White, uint8_t(140.f * motion.smoothBuildup));
      buildColor.nscale8(uint8_t(220.f * bri));
      color += buildColor;
    }
  }

  // Explosive 3D drop shockwave + white-gold bloom.
  if (motion.dropWave < 1.6f && dropImpact > 0.01f) {
    const float dist = sqrtf(x * x + (y - 0.42f) * (y - 0.42f) + z * z);
    const float shell = Animation::smoothPulse(dist - motion.dropWave, 0.14f);
    const float fade = Animation::clamp01(1.f - motion.dropWave / 1.55f);
    const float bri = Animation::clamp01(shell * fade * dropImpact);
    if (bri > 0.01f) {
      CRGB waveColor = blend(
          ColorFromPalette(currentPalette, uint8_t(basePalette + 128), 255, LINEARBLEND),
          CRGB::White, 180);
      waveColor.nscale8(uint8_t(255.f * bri));
      color += waveColor;
    }
  }

  // Crisp beat strobe / drop flash.
  const float flash = fmaxf(motion.dropFlash * dropImpact * 0.75f,
                            motion.strobeFlash * strobeLevel * 0.65f);
  if (flash > 0.02f) {
    CRGB white = blend(
        ColorFromPalette(currentPalette, uint8_t(basePalette + 64), 255, LINEARBLEND),
        CRGB::White, 210);
    white.nscale8(uint8_t(255.f * Animation::clamp01(flash)));
    color += white;
  }
}

void renderSpectrumAurora(const AudioFrame& audio, float dt, float gain, float speed,
                          float punchExp, float bpmSync, float colorJump,
                          float dropImpact, float strobeLevel, bool entering) {
  const uint32_t now = millis();
  if (entering) resetMotion(now, 180);

  const float bassRaw = Animation::clamp01(audio.bass * 0.7f + fmaxf(0.f, audio.vibeBass - 0.5f) * 0.45f);
  const float highRaw = Animation::clamp01(audio.treble * 0.85f + fmaxf(0.f, audio.vibeTreble - 0.55f) * 0.40f);
  const float bass = applyPunch(bassRaw, punchExp * 0.85f);
  const float high = applyPunch(highRaw, punchExp * 0.85f);

  const float blend = Animation::smoothingTimeConstant(dt, 0.14f);
  motion.smoothBass = Animation::approach(motion.smoothBass, bass, blend);
  motion.smoothHigh = Animation::approach(motion.smoothHigh, high, blend);
  motion.smoothBuildup = Animation::approach(
      motion.smoothBuildup, audio.buildupProgress, Animation::smoothingTimeConstant(dt, 0.25f));

  const bool gotBeat = !audio.silent && (audio.hits & (AudioHitBeat | AudioHitKick));
  const bool gotDownbeat = !audio.silent && (audio.hits & AudioHitDownbeat);
  const bool gotDrop = !audio.silent && (audio.hits & AudioHitDrop);
  if (gotBeat) {
    motion.beatPulse = 1.f;
    motion.palettePos = fmodf(motion.palettePos + colorJump * 18.f, 256.f);
  } else {
    motion.beatPulse *= Animation::decayFactor(dt, 7.f);
  }
  if (gotDownbeat) {
    motion.palettePos = fmodf(motion.palettePos + colorJump * 48.f, 256.f);
    if (bpmSync > 0.25f) motion.spinDir = -motion.spinDir;
    motion.strobeFlash = 0.85f;
  } else {
    motion.strobeFlash *= Animation::decayFactor(dt, 18.f);
  }
  if (gotDrop) {
    motion.dropFlash = 1.f;
    motion.dropWave = 0.f;
    motion.palettePos = fmodf(motion.palettePos + 128.f, 256.f);
  } else {
    motion.dropFlash *= Animation::decayFactor(dt, 6.f);
    if (motion.dropWave < 2.f) motion.dropWave += dt * 1.9f;
  }

  const float domNorm = audio.dominantFreqHz > 0.f
      ? Animation::clamp01((log2f(fmaxf(55.f, audio.dominantFreqHz) / 55.f)) / 6.86f)
      : 0.25f;
  motion.freqShift = Animation::approach(
      motion.freqShift, domNorm * 96.f, Animation::smoothingTimeConstant(dt, 0.45f));

  const float bpmRate = (!audio.silent && audio.bpm >= 50.f && audio.bpm <= 220.f)
      ? (audio.bpm / 240.f) : (speed * 0.22f);
  const float effectiveRate = speed * 0.20f * (1.f - bpmSync) + bpmRate * bpmSync;
  motion.phase = fmodf(motion.phase + dt * effectiveRate * (0.65f + 0.65f * motion.smoothBass) * motion.spinDir, 1.f);
  if (motion.phase < 0.f) motion.phase += 1.f;

  float punchedBands[FFT_BANDS];
  for (int b = 0; b < FFT_BANDS; ++b) {
    punchedBands[b] = applyPunch(audio.bands[b], punchExp * 0.9f);
  }

  const float angle = motion.phase * kTwoPi;
  const uint8_t paletteBase = uint8_t(int(motion.palettePos + motion.phase * 140.f + motion.freqShift));
  const float beatGlow = motion.beatPulse * 0.30f;

  for (int i = 0; i < NUM_LEDS; ++i) {
    SpatialPoint p{};
    const bool mapped = spatialPoint(i, p);
    const float y = mapped ? Animation::clamp01(p.height()) : float(i) / (NUM_LEDS - 1);
    const float turn = mapped ? p.angle / 65536.f : float(i % 24) / 24.f;
    const float x = mapped ? p.x * 0.0001f : cosf(turn * kTwoPi) * coneRadius(y);
    const float z = mapped ? p.z * 0.0001f : sinf(turn * kTwoPi) * coneRadius(y);

    const float bandVal = sampleBandInterpolated(punchedBands, y);
    const float curtain = Animation::sineWave(
        x * 11.f + z * 7.f + y * 9.f - angle + 0.9f * sinf(y * 6.f + angle * 0.5f));
    const float detail = Animation::sineWave(turn * kTwoPi * 2.f - y * 7.f + angle * 1.6f);
    const float energy = Animation::clamp01(
        gain * (bandVal * (0.25f + 0.75f * curtain) +
                motion.smoothBass * (1.f - y) * 0.30f +
                beatGlow * (1.f - 0.65f * y)));
    const uint8_t colorIdx = uint8_t(paletteBase + y * 150.f + curtain * 36.f);
    CRGB color = ColorFromPalette(currentPalette, colorIdx, uint8_t(255.f * energy), LINEARBLEND);

    const float ribbon = Animation::periodicPulse(turn + y * 1.4f - motion.phase * 1.8f, 0.14f);
    const float shimmer = Animation::clamp01(gain * motion.smoothHigh * ribbon * (0.35f + 0.65f * detail));
    if (shimmer > 0.01f) {
      color += ColorFromPalette(currentPalette, uint8_t(colorIdx + 96),
                                uint8_t(220.f * shimmer), LINEARBLEND);
    }
    addDropAndBuildupOverlay(color, x, y, z, turn, paletteBase, dropImpact, strobeLevel);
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
  const float speed = (0.5f + labSpeed.load() * 0.02f) * (reactor ? 0.85f : 1.f);

  const int style = reactor ? reactorMix[ReactorStyle].value.load() : StyleStageShow;
  const float contrast = reactorMix[ReactorContrast].value.load() * 0.01f;
  const float punchExp = 1.0f + 2.8f * contrast;  // 1.0 (smooth) .. 3.8 (ultra-punchy)
  const float bpmSync = reactorMix[ReactorBpmSync].value.load() * 0.01f;
  const float colorJump = reactorMix[ReactorColorJump].value.load() * 0.01f;
  const float dropImpact = reactorMix[ReactorDropImpact].value.load() * 0.01f;
  const float strobeLevel = reactorMix[ReactorStrobe].value.load() * 0.01f;

  if (selected == 37) {
    renderSpectrumAurora(audio, dt, gain, speed, punchExp, bpmSync, colorJump,
                         dropImpact, strobeLevel, entering);
    return;
  }

  const float influence = reactor ? reactorMix[MusicInfluence].value.load() * 0.01f : 1.f;
  // Active percussion scales generously so beats stay bold even at moderate Music Influence.
  const float hitScale = reactor ? (influence <= 0.01f ? 0.f : 0.45f + 0.55f * influence) : 1.f;
  const uint32_t beatGap = reactor ? uint32_t(360 - 210 * influence) : 135;
  float level[5] = {1, 1, 1, 1, 1};
  if (reactor) {
    for (int i = 0; i < 5; ++i) level[i] = reactorMix[AuroraLevel + i].value.load() * 0.01f;
  }
  const float decayRate = 2.6f + labDecay.load() * 0.09f;
  const float decay = Animation::decayFactor(dt, decayRate);
  const int layers = selected == 35 ? labLayers.load()
                                    : reactorMix[EnabledLayers].value.load();

  // Combine FastLED's normalized Equalizer bands with MilkDrop Vibe relative energy,
  // then apply the Punch / Contrast curve so dark gaps drop away and beats pop!
  const float bassRaw = Animation::clamp01(audio.bass * 0.62f + fmaxf(0.f, audio.vibeBass - 0.55f) * 0.55f);
  const float midRaw = Animation::clamp01(audio.mid * 0.62f + fmaxf(0.f, audio.vibeMid - 0.55f) * 0.55f);
  const float highRaw = Animation::clamp01(audio.treble * 0.68f + fmaxf(0.f, audio.vibeTreble - 0.60f) * 0.50f);
  const float bass = applyPunch(bassRaw, punchExp);
  const float mid = applyPunch(midRaw, punchExp);
  const float high = applyPunch(highRaw, punchExp);

  unsigned hits = 0;
  bool gotDownbeat = false;
  bool gotDrop = false;
  if (!audio.silent && hitScale > 0.f) {
    if (audio.hits & (AudioHitBeat | AudioHitKick | AudioHitBassSpike)) hits |= Rings;
    if (audio.hits & (AudioHitSnare | AudioHitMidSpike)) hits |= Snare;
    if (audio.hits & (AudioHitHiHat | AudioHitTrebSpike)) hits |= Hat;
    gotDownbeat = (audio.hits & AudioHitDownbeat) != 0;
    gotDrop = (audio.hits & AudioHitDrop) != 0;
  }

  if (entering) {
    resetMotion(now, beatGap);
    hits = 0;
    gotDownbeat = false;
    gotDrop = false;
  }

  // Advance BPM-synced and free-running motion clocks.
  const bool hasBpm = !audio.silent && audio.bpm >= 50.f && audio.bpm <= 220.f;
  const float beatsPerSec = hasBpm ? (audio.bpm / 60.f) : (speed * 1.4f);
  const float blendedBps = (speed * 1.4f) * (1.f - bpmSync) + beatsPerSec * bpmSync;
  motion.phase = fmodf(motion.phase + dt * blendedBps * 0.25f * motion.spinDir, 1.f);
  if (motion.phase < 0.f) motion.phase += 1.f;
  motion.orbitAngle = fmodf(motion.orbitAngle + dt * blendedBps * 0.25f * kTwoPi * motion.spinDir, kTwoPi);
  if (motion.orbitAngle < 0.f) motion.orbitAngle += kTwoPi;

  motion.palettePos = fmodf(motion.palettePos + dt * (6.f + 22.f * bassRaw) * (0.3f + 0.7f * colorJump), 256.f);
  motion.smoothBuildup = Animation::approach(
      motion.smoothBuildup, audio.buildupProgress, Animation::smoothingTimeConstant(dt, 0.22f));

  // Advance beat rings.
  for (BeatRing& ring : motion.rings) {
    if (ring.strength > 0.f) {
      ring.height += dt * (0.65f + 0.55f * blendedBps);
      if (ring.height > 1.25f) ring.strength = 0.f;
    }
  }
  // Advance 3D snare bursts.
  for (SnareBurst& b : motion.bursts) {
    if (b.energy > 0.005f) b.energy *= decay;
    else b.energy = 0.f;
  }
  // Advance 3D fireworks (used in StyleFireworks).
  for (Firework& fw : motion.fireworks) {
    if (!fw.active) continue;
    fw.age += dt;
    if (!fw.exploded) {
      fw.y += dt * (1.15f + 0.35f * speed);
      const float r = coneRadius(fw.y) * 0.85f;
      const float ang = atan2f(fw.z, fw.x);
      fw.x = r * cosf(ang);
      fw.z = r * sinf(ang);
      if (fw.y >= fw.apex) explodeFirework(fw);
    } else {
      for (FireworkSpark& sp : fw.sparks) {
        sp.x += sp.vx * dt;
        sp.y += sp.vy * dt;
        sp.z += sp.vz * dt;
        sp.vy -= 0.42f * dt;
      }
      if (fw.age > 0.55f + 0.85f * (1.f - labDecay.load() * 0.007f)) fw.active = false;
    }
  }

  // Gate percussion cooldowns cleanly.
  const uint32_t snareGap = reactor ? fmaxf(100.f, float(beatGap) * 0.65f) : 110;
  const uint32_t hatGap = reactor ? fmaxf(65.f, float(beatGap) * 0.38f) : 65;
  if (now - motion.lastSnare < snareGap) hits &= ~Snare;
  if (now - motion.lastHat < hatGap) hits &= ~Hat;

  // Handle Beat / Kick events.
  if ((hits & Rings) && now - motion.lastBeat >= beatGap) {
    motion.lastBeat = now;
    motion.beatPulse = 1.f;
    motion.palettePos = fmodf(motion.palettePos + colorJump * 28.f, 256.f);

    // Quadrant step for Club Beat Sync (locked to FastLED beatNumber 1..4).
    const int qIdx = (audio.beatNumber > 0 ? (audio.beatNumber - 1) : 0) & 3;
    motion.quadrantAngle = qIdx * 0.25f;
    motion.quadrantEnergy = 1.f;

    // Launch a smooth rising beat ring.
    BeatRing& ring = motion.rings[motion.nextRing];
    ring.height = -0.04f;
    ring.strength = Animation::clamp01(0.65f + 0.45f * bassRaw);
    ring.colorIndex = uint8_t(int(motion.palettePos) + 32);
    motion.nextRing = (motion.nextRing + 1) % 6;

    // Launch a rising 3D firework rocket when in Fireworks style.
    if (style == StyleFireworks) {
      spawnFirework((random16() / 65536.f) * kTwoPi,
                    0.48f + 0.38f * (random8() / 255.f),
                    uint8_t(int(motion.palettePos) + random8(48)),
                    false);
    }
    if (bassRaw > 0.62f) motion.strobeFlash = fmaxf(motion.strobeFlash, 0.55f * bassRaw);
  } else {
    // Also lock subtle beat pulse to FastLED's beatPhase between detected hits.
    const float phasePulse = (hasBpm && bpmSync > 0.1f)
        ? powf(1.f - Animation::clamp01(audio.beatPhase), 3.5f) * bpmSync * 0.55f * bassRaw
        : 0.f;
    motion.beatPulse = fmaxf(phasePulse, motion.beatPulse * Animation::decayFactor(dt, 6.5f));
    motion.quadrantEnergy *= decay;
  }

  // Handle Downbeat (Measure Beat 1).
  if (gotDownbeat) {
    motion.downbeatFlash = 1.f;
    motion.strobeFlash = fmaxf(motion.strobeFlash, 0.9f);
    motion.palettePos = fmodf(motion.palettePos + colorJump * 72.f, 256.f);
    if (bpmSync > 0.20f) motion.spinDir = -motion.spinDir;
    // If a buildup just peaked into a strong downbeat, treat it as a musical drop!
    if (motion.smoothBuildup > 0.45f && now - motion.lastDrop > 2000) gotDrop = true;
  } else {
    motion.downbeatFlash *= Animation::decayFactor(dt, 5.f);
  }

  // Handle Drop!
  if (gotDrop && now - motion.lastDrop > 1500) {
    motion.lastDrop = now;
    motion.dropFlash = 1.f;
    motion.dropWave = 0.f;
    motion.palettePos = fmodf(motion.palettePos + 128.f, 256.f);
    if (style == StyleFireworks) {
      for (int k = 0; k < 3; ++k) {
        spawnFirework(k * (kTwoPi / 3.f), 0.32f + 0.25f * k,
                      uint8_t(int(motion.palettePos) + k * 64), true);
      }
    }
  } else {
    motion.dropFlash *= Animation::decayFactor(dt, 5.5f);
    if (motion.dropWave < 2.f) motion.dropWave += dt * 1.95f;
  }

  motion.strobeFlash *= Animation::decayFactor(dt, 18.f);

  // Handle Snare bursts (3 concurrent 3D spheres + detonate fireworks!).
  if (hits & Snare) {
    motion.lastSnare = now;
    motion.snareSeed = random16();
    const float a = (random16() / 65536.f) * kTwoPi;
    const float sy = 0.22f + 0.56f * (random8() / 255.f);
    const float sr = coneRadius(sy) * 0.85f;
    SnareBurst& b = motion.bursts[motion.nextBurst];
    b.x = sr * cosf(a);
    b.y = sy;
    b.z = sr * sinf(a);
    b.energy = 1.f;
    b.colorIndex = uint8_t(int(motion.palettePos) + 128);
    motion.nextBurst = (motion.nextBurst + 1) % 3;

    if (style == StyleFireworks) {
      bool detonated = false;
      for (Firework& fw : motion.fireworks) {
        if (fw.active && !fw.exploded && fw.y > 0.22f) {
          explodeFirework(fw);
          detonated = true;
          break;
        }
      }
      if (!detonated) {
        spawnFirework(a, sy, b.colorIndex, true);
      }
    }
  }

  // Handle Hi-hat glints.
  if (hits & Hat) {
    motion.lastHat = now;
    motion.hat = 1.f;
    motion.hatSeed = random16();
  } else {
    motion.hat *= decay * decay;
  }

  // Smooth sustained bands for fluid motion while preserving contrast.
  const float washBlend = Animation::smoothingTimeConstant(dt, reactor ? 0.16f : 0.10f);
  motion.smoothBass = Animation::approach(motion.smoothBass, bass, washBlend);
  motion.smoothMid = Animation::approach(motion.smoothMid, mid, washBlend);
  motion.smoothHigh = Animation::approach(motion.smoothHigh, high, washBlend);

  // Ambient floor drops to 0 when Music Influence = 100 for maximum dark negative space.
  const float ambient = reactor ? (1.f - influence) * (1.f - influence) * 0.38f : 0.f;
  const float lowWash = ambient + motion.smoothBass;
  const float midWash = ambient + motion.smoothMid;
  const float highWash = ambient + motion.smoothHigh;
  const uint8_t basePalette = uint8_t(int(motion.palettePos));
  const float angle = motion.orbitAngle;

  // Precompute punched 16-band spectrum for Spectral Fountain style.
  float punchedBands[FFT_BANDS];
  float punchedPeaks[FFT_BANDS];
  if (style == StyleSpectralFountain) {
    for (int b = 0; b < FFT_BANDS; ++b) {
      punchedBands[b] = applyPunch(audio.bands[b], punchExp * 0.85f);
      punchedPeaks[b] = applyPunch(audio.bandPeaks[b], punchExp * 0.85f);
    }
  }

  // Precompute 3 orbiting 3D spheres for BPM Orbitals style.
  struct Orb { float x, y, z, r; uint8_t col; float bri; };
  Orb orbs[3];
  if (style == StyleBpmOrbitals) {
    const float y0 = 0.20f + 0.16f * sinf(angle * 0.5f) + 0.10f * motion.beatPulse;
    const float y1 = 0.50f + 0.22f * sinf(angle * 0.85f + 2.1f);
    const float y2 = 0.76f + 0.16f * sinf(angle * 1.4f + 4.2f);
    const float r0 = coneRadius(y0) * (0.85f + 0.25f * motion.beatPulse);
    const float r1 = coneRadius(y1) * 0.92f;
    const float r2 = coneRadius(y2) * 0.95f;
    orbs[0] = {r0 * cosf(angle), y0, r0 * sinf(angle), 0.15f + 0.12f * motion.beatPulse,
               basePalette, Animation::clamp01(0.35f + 0.95f * fmaxf(lowWash, motion.beatPulse))};
    orbs[1] = {r1 * cosf(-angle * 1.5f + 2.09f), y1, r1 * sinf(-angle * 1.5f + 2.09f),
               0.13f + 0.08f * midWash, uint8_t(basePalette + 85),
               Animation::clamp01(0.25f + 0.95f * midWash)};
    orbs[2] = {r2 * cosf(angle * 2.5f + 4.18f), y2, r2 * sinf(angle * 2.5f + 4.18f),
               0.11f + 0.08f * highWash, uint8_t(basePalette + 170),
               Animation::clamp01(0.25f + 0.95f * highWash)};
  }

  // Precompute BPM-locked sweeping spotlight beam angle for Stage Show.
  const float beamTurn = motion.orbitAngle / kTwoPi;

  for (int i = 0; i < NUM_LEDS; ++i) {
    SpatialPoint p{};
    const bool mapped = spatialPoint(i, p);
    const float y = mapped ? Animation::clamp01(p.height()) : float(i) / (NUM_LEDS - 1);
    const float turn = mapped ? p.angle / 65536.f : float(i % 24) / 24.f;
    const float x = mapped ? p.x * 0.0001f : cosf(turn * kTwoPi) * coneRadius(y);
    const float z = mapped ? p.z * 0.0001f : sinf(turn * kTwoPi) * coneRadius(y);

    CRGB color = CRGB::Black;

    if (style == StyleStageShow) {
      // Layer 1: High-contrast 3D Aurora + BPM-synced sweeping spotlight beam.
      if (layers & Aurora) {
        const float wave = Animation::sineWave(x * 9.f + z * 9.f + y * 10.f - angle);
        const float energy = lowWash * (1.f - y) + midWash * (0.25f + 0.75f * y);
        const float beam = bpmSync > 0.05f
            ? Animation::periodicPulse(turn - beamTurn - y * 0.25f * motion.spinDir, 0.14f) *
                  bpmSync * (0.35f + 0.65f * motion.beatPulse)
            : 0.f;
        const float bri = level[0] * Animation::clamp01(gain * (energy * (0.12f + 0.88f * wave) + beam * 0.85f));
        if (bri > 0.006f) {
          color += ColorFromPalette(currentPalette,
                                    uint8_t(basePalette + y * 105.f + wave * 36.f),
                                    uint8_t(240.f * bri), LINEARBLEND);
        }
      }
      // Layer 2: 6 crisp fading Beat Shock Rings.
      if (layers & Rings) {
        for (const BeatRing& ring : motion.rings) {
          if (ring.strength <= 0.f) continue;
          const float fadeTop = Animation::clamp01((1.22f - ring.height) / 0.35f);
          const float crest = Animation::smoothPulse(y - ring.height, 0.085f + 0.04f * ring.strength);
          const float bri = level[1] * hitScale * fadeTop * ring.strength * Animation::clamp01(crest * gain);
          if (bri > 0.006f) {
            color += ColorFromPalette(currentPalette, ring.colorIndex,
                                      uint8_t(255.f * bri), LINEARBLEND);
          }
        }
      }
      // Layer 3: Counter-rotating 3D Treble Helix Ribbons.
      if (layers & Treble) {
        const float helix = Animation::periodicPulse(turn * 2.f + y * 1.8f - motion.phase * 2.5f, 0.14f);
        const float bri = level[2] * Animation::clamp01(highWash * gain * helix);
        if (bri > 0.006f) {
          color += ColorFromPalette(currentPalette,
                                    uint8_t(basePalette + 128 + y * 70.f),
                                    uint8_t(225.f * bri), LINEARBLEND);
        }
      }
    } else if (style == StyleBpmOrbitals) {
      // Subtle ambient floor + 3 BPM-locked 3D orbiting energy orbs with spiral trails.
      if (ambient > 0.01f && (layers & Aurora)) {
        color += ColorFromPalette(currentPalette, uint8_t(basePalette + y * 80.f),
                                  uint8_t(140.f * ambient * level[0]), LINEARBLEND);
      }
      for (int o = 0; o < 3; ++o) {
        const float dx = x - orbs[o].x, dy = y - orbs[o].y, dz = z - orbs[o].z;
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        float light = Animation::smoothPulse(dist, orbs[o].r);
        // Spiral comet wake trailing behind each orbiting orb.
        const float orbTurn = atan2f(orbs[o].z, orbs[o].x) / kTwoPi;
        const float trailAng = remainderf(turn - orbTurn, 1.f) * motion.spinDir;
        if (trailAng < 0.f && trailAng > -0.35f) {
          const float wake = (1.f + trailAng / 0.35f) * Animation::smoothPulse(y - orbs[o].y, orbs[o].r * 0.85f);
          light = fmaxf(light, wake * 0.65f);
        }
        const float bri = Animation::clamp01(light * orbs[o].bri * gain);
        if (bri > 0.008f) {
          color += ColorFromPalette(currentPalette, orbs[o].col, uint8_t(255.f * bri), LINEARBLEND);
        }
      }
      if (layers & Rings) {
        for (const BeatRing& ring : motion.rings) {
          if (ring.strength <= 0.f) continue;
          const float fadeTop = Animation::clamp01((1.22f - ring.height) / 0.35f);
          const float crest = Animation::smoothPulse(y - ring.height, 0.075f);
          const float bri = level[1] * hitScale * fadeTop * ring.strength * Animation::clamp01(crest * gain) * 0.75f;
          if (bri > 0.006f) {
            color += ColorFromPalette(currentPalette, ring.colorIndex, uint8_t(245.f * bri), LINEARBLEND);
          }
        }
      }
    } else if (style == StyleFireworks) {
      // Subtle starry ambient backdrop so fireworks explode with deep contrast.
      if (ambient > 0.01f && Animation::sparkleRank(i, 7) < 22) {
        const float tw = Animation::sineWave(motion.phase * kTwoPi * 2.f + i * 0.37f);
        color += ColorFromPalette(currentPalette, uint8_t(basePalette + i),
                                  uint8_t(160.f * ambient * tw), LINEARBLEND);
      }
      for (const Firework& fw : motion.fireworks) {
        if (!fw.active) continue;
        if (!fw.exploded) {
          // Rising glowing rocket head + vertical comet tail.
          const float dx = x - fw.x, dy = y - fw.y, dz = z - fw.z;
          const float horiz = hypotf(dx, dz);
          if (horiz < 0.14f && dy <= 0.06f && dy >= -0.22f) {
            const float head = Animation::smoothPulse(sqrtf(dx * dx + dy * dy + dz * dz), 0.09f);
            const float tail = dy < 0.f ? (1.f + dy / 0.22f) * Animation::smoothPulse(horiz, 0.065f) * 0.65f : 0.f;
            const float bri = Animation::clamp01(fmaxf(head, tail) * gain);
            if (bri > 0.01f) {
              color += blend(ColorFromPalette(currentPalette, fw.colorIndex, 255, LINEARBLEND),
                             CRGB::White, 120).nscale8(uint8_t(255.f * bri));
            }
          }
        } else {
          const float maxAge = 0.55f + 0.85f * (1.f - labDecay.load() * 0.007f);
          const float fade = Animation::clamp01(1.f - fw.age / maxAge);
          // Brief hot white-tinted core flash right at detonation.
          if (fw.age < 0.22f) {
            const float cdist = sqrtf((x - fw.x) * (x - fw.x) + (y - fw.y) * (y - fw.y) + (z - fw.z) * (z - fw.z));
            const float core = Animation::smoothPulse(cdist, 0.14f) * (1.f - fw.age / 0.22f);
            if (core > 0.01f) {
              color += blend(ColorFromPalette(currentPalette, fw.colorIndex, 255, LINEARBLEND),
                             CRGB::White, 200).nscale8(uint8_t(255.f * core));
            }
          }
          for (int k = 0; k < 6; ++k) {
            const auto& sp = fw.sparks[k];
            const float dy = fabsf(y - sp.y);
            if (dy > 0.12f) continue;
            const float dx = x - sp.x, dz = z - sp.z;
            const float d = sqrtf(dx * dx + dy * dy + dz * dz);
            const float light = Animation::smoothPulse(d, 0.11f) * fade;
            if (light > 0.01f) {
              const float bri = Animation::clamp01(light * gain);
              color += ColorFromPalette(currentPalette, uint8_t(fw.colorIndex + k * 14),
                                        uint8_t(255.f * bri), LINEARBLEND);
            }
          }
        }
      }
    } else if (style == StyleSpectralFountain) {
      // Mirrored 16-band 3D conical fountain (balanced on every side of the tree!) + peak caps.
      const float mirrored = fabsf(remainderf((turn - motion.phase * 0.5f) * 2.f, 1.f)) * 2.f;
      const float bandVal = Animation::clamp01(sampleBandInterpolated(punchedBands, mirrored) * gain);
      const float peakVal = fmaxf(bandVal, Animation::clamp01(sampleBandInterpolated(punchedPeaks, mirrored) * gain));
      const uint8_t colIdx = uint8_t(basePalette + mirrored * 180.f + y * 45.f);
      if (bandVal > 0.01f) {
        const float fill = Animation::clamp01((bandVal - y + 0.035f) / 0.07f);
        if (fill > 0.f) {
          color += ColorFromPalette(currentPalette, colIdx, uint8_t(240.f * fill), LINEARBLEND);
        }
      }
      if (peakVal > 0.03f) {
        const float cap = Animation::smoothPulse(y - peakVal, 0.03f);
        if (cap > 0.01f) {
          color += blend(ColorFromPalette(currentPalette, colIdx, 255, LINEARBLEND),
                         CRGB::White, 190).nscale8(uint8_t(255.f * cap));
        }
      }
      if (layers & Rings) {
        for (const BeatRing& ring : motion.rings) {
          if (ring.strength <= 0.f) continue;
          const float fadeTop = Animation::clamp01((1.22f - ring.height) / 0.35f);
          const float crest = Animation::smoothPulse(y - ring.height, 0.065f);
          const float bri = level[1] * hitScale * fadeTop * ring.strength * Animation::clamp01(crest * gain) * 0.7f;
          if (bri > 0.008f) {
            color += ColorFromPalette(currentPalette, ring.colorIndex, uint8_t(245.f * bri), LINEARBLEND);
          }
        }
      }
    } else if (style == StyleClubBeatSync) {
      // 4-Beat quadrant stepping around the cone locked to FastLED beatNumber (1-2-3-4) + downbeat sweep!
      const float slice = Animation::periodicPulse(turn - motion.quadrantAngle, 0.22f);
      const float opposite = Animation::periodicPulse(turn - (motion.quadrantAngle + 0.5f), 0.22f);
      const float qMask = fmaxf(slice, opposite * 0.55f);
      const float qBri = Animation::clamp01(qMask * motion.quadrantEnergy * gain * (0.45f + 0.65f * bassRaw));
      if (qBri > 0.008f) {
        color += ColorFromPalette(currentPalette,
                                  uint8_t(basePalette + audio.beatNumber * 48 + y * 70.f),
                                  uint8_t(255.f * qBri), LINEARBLEND);
      }
      // Full vertical sweep on Beat 1 (Downbeat).
      if (motion.downbeatFlash > 0.02f) {
        const float sweepY = 1.f - motion.downbeatFlash;
        const float bar = Animation::smoothPulse(y - sweepY, 0.14f);
        if (bar > 0.01f) {
          color += blend(ColorFromPalette(currentPalette, uint8_t(basePalette + 128), 255, LINEARBLEND),
                         CRGB::White, 140).nscale8(uint8_t(255.f * bar * motion.downbeatFlash));
        }
      }
      // Bass core glow near the base on every beat.
      const float basePulse = Animation::clamp01((1.f - y * 1.4f) * motion.beatPulse * gain);
      if (basePulse > 0.01f) {
        color += ColorFromPalette(currentPalette, basePalette, uint8_t(220.f * basePulse), LINEARBLEND);
      }
      if (layers & Treble) {
        const float rim = Animation::periodicPulse(turn * 3.f - motion.phase * 4.f, 0.12f) * highWash * gain;
        if (rim > 0.01f) {
          color += ColorFromPalette(currentPalette, uint8_t(basePalette + 160),
                                    uint8_t(210.f * Animation::clamp01(rim)), LINEARBLEND);
        }
      }
    }

    // Shared 3D Snare Burst Spheres (adds punch across all styles when Snare layer is on).
    if (layers & Snare) {
      float snareLight = 0.f;
      uint8_t snareCol = uint8_t(basePalette + 128);
      for (const SnareBurst& b : motion.bursts) {
        if (b.energy <= 0.02f) continue;
        const float dx = x - b.x, dy = y - b.y, dz = z - b.z;
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        const float radius = 0.20f + 0.34f * (1.f - b.energy);
        const float hit = Animation::smoothPulse(dist, radius) * b.energy;
        if (hit > snareLight) {
          snareLight = hit;
          snareCol = b.colorIndex;
        }
      }
      const float bri = level[3] * hitScale * Animation::clamp01(snareLight * gain);
      if (bri > 0.01f) {
        CRGB accent = blend(ColorFromPalette(currentPalette, snareCol, 255, LINEARBLEND),
                            CRGB::White, 165);
        accent.nscale8(uint8_t(245.f * bri));
        color += accent;
      }
    }

    // Shared Crown Hi-Hat Stardust.
    if ((layers & Hat) && motion.hat > 0.02f && y > 0.42f) {
      const uint8_t rank = Animation::sparkleRank(i, motion.hatSeed);
      if (rank < 28) {
        const float shimmer = (1.f - rank / 28.f) * motion.hat;
        const float bri = level[4] * hitScale * Animation::clamp01(shimmer * gain);
        if (bri > 0.01f) {
          CRGB spark = blend(ColorFromPalette(currentPalette, uint8_t(basePalette + 170), 255, LINEARBLEND),
                             CRGB::White, 200);
          spark.nscale8(uint8_t(240.f * bri));
          color += spark;
        }
      }
    }

    // Shared Buildup Spiral, Drop 3D Shockwave, and Beat Strobe overlay.
    addDropAndBuildupOverlay(color, x, y, z, turn, basePalette, dropImpact, strobeLevel);

    leds[i] = color;
  }
}
