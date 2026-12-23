#include "audioLab.h"
#include "stage.h"
#include "musicChoreography.h"
#include "reactorMix.h"
#include "effectInternals.h"
#include "ledFunctions.h"
#include "spatialMap.h"
#include "animationPrimitives.h"
#include <Preferences.h>
#include <math.h>

std::atomic<int> labLayers{31}, labGain{100}, labDecay{55}, labSpeed{50};

// All keys must stay <= 15 characters for ESP32 NVS Preferences.
ReactorSetting reactorMix[ReactorControlCount] = {
  {"Reactor Layers", 31, {31}},
  {"Music Influence", 100, {85}},
  {"Aurora Level", 100, {45}},
  {"Ring Level", 100, {90}},
  {"Treble Level", 100, {55}},
  {"Snare Level", 100, {70}},
  {"Hat Level", 100, {45}},
  {"Reactor Style", 5, {0}},
  {"Audio Punch", 100, {70}},
  {"BPM Sync", 100, {85}},
  {"Color Jump", 100, {55}},
  {"Drop Impact", 100, {90}},
  {"Beat Strobe", 100, {20}},
  {"Vocal Glow", 100, {60}},
  {"Bell Sparkle", 100, {55}},
  {"Crescendo Lift", 100, {70}},
  {"Backbeat Snap", 100, {65}},
  {"Auto Idle Sec", 30, {6}},
  {"Show Lead ms", 120, {50}},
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

void saveReactorPreset(const int* values, const bool* present) {
  bool anyChanged = false;
  int clamped[ReactorControlCount] = {};
  bool changed[ReactorControlCount] = {};
  for (int i = 0; i < ReactorControlCount; ++i) {
    if (!present[i]) continue;
    clamped[i] = constrain(values[i], 0, reactorMix[i].maximum);
    if (reactorMix[i].value.exchange(clamped[i]) != clamped[i]) {
      changed[i] = true;
      anyChanged = true;
    }
  }
  if (!anyChanged) return;
  Preferences prefs;
  if (prefs.begin("reactor-mix", false)) {
    for (int i = 0; i < ReactorControlCount; ++i) {
      if (changed[i]) prefs.putInt(reactorMix[i].key, clamped[i]);
    }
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
  StyleAutoMood = 5,
};

struct BeatRing {
  float height;
  float strength;
  float width;
  float speedMul;
  uint8_t colorIndex;
};

struct SnareBurst {
  float x, y, z;
  float age;
  float duration;
  float strength;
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
  float startY;
  float apex;
  float age;
  float climbDuration;
  float burstDuration;
  uint8_t colorIndex;
  FireworkSpark sparks[8];
};

struct ShowState {
  MusicChoreographer choreo;
  BeatRing rings[3];
  unsigned nextRing;
  SnareBurst bursts[2];
  unsigned nextBurst;
  Firework fireworks[3];
  unsigned nextFirework;

  float smoothBass, smoothMid, smoothHigh;
  float freqShift, idlePhase;
  float vocalGlow, smoothTrend, tomHeight;
  float smoothArousal, smoothValence, idleMix;
  float quadrantAngle, quadrantEnergy;
  int autoStyle;
  uint32_t lastStyleBar;
  uint16_t glintSeed;
  uint8_t lastBeatNum;
};
ShowState show;
std::atomic<uint32_t> cueCount{0};

void resetShow() {
  show = ShowState{};
  show.choreo.reset();
  show.tomHeight = 0.52f;
  show.autoStyle = StyleStageShow;
  show.lastStyleBar = 0;
  show.lastBeatNum = 1;
  for (BeatRing& r : show.rings) {
    r.height = 2.f;
    r.strength = 0.f;
    r.width = 0.14f;
    r.speedMul = 1.f;
    r.colorIndex = 0;
  }
  for (SnareBurst& b : show.bursts) {
    b.age = 10.f;
    b.duration = 0.5f;
    b.strength = 0.f;
  }
  for (Firework& fw : show.fireworks) {
    fw.active = false;
  }
}

inline float applyPunch(float x, float exponent) {
  const float c = Animation::clamp01(x);
  return c <= 0.0001f ? 0.f : powf(c, exponent);
}

inline float coneRadius(float y) {
  return 0.34f * (1.f - 0.80f * Animation::clamp01(y));
}

float sampleBandInterpolated(const float* bands, float norm) {
  const float pos = Animation::clamp01(norm) * (FFT_BANDS - 1);
  const int lo = int(pos);
  const int hi = lo + 1 < FFT_BANDS ? lo + 1 : FFT_BANDS - 1;
  const float frac = pos - lo;
  return bands[lo] + (bands[hi] - bands[lo]) * frac;
}

void spawnFirework(float startAngle, float apex, uint8_t colorIdx,
                   float beatPeriod, bool instantExplode) {
  Firework& fw = show.fireworks[show.nextFirework];
  show.nextFirework = (show.nextFirework + 1) % 3;
  fw.active = true;
  fw.exploded = instantExplode;
  fw.startY = 0.04f;
  fw.apex = apex;
  fw.age = 0.f;
  fw.climbDuration = fmaxf(0.28f, beatPeriod);
  fw.burstDuration = fmaxf(0.85f, beatPeriod * 2.2f);
  fw.colorIndex = colorIdx;
  const float y0 = instantExplode ? apex : fw.startY;
  const float r = coneRadius(y0) * 0.85f;
  fw.x = r * cosf(startAngle);
  fw.y = y0;
  fw.z = r * sinf(startAngle);
  for (int k = 0; k < 8; ++k) {
    const float elev = -0.45f + 1.05f * ((k & 1) ? 0.8f : 0.25f) + (random8() / 255.f - 0.5f) * 0.35f;
    const float az = (k / 8.f) * kTwoPi + (random8() / 255.f) * 0.35f;
    const float horiz = sqrtf(fmaxf(0.05f, 1.f - elev * elev));
    const float spd = 0.30f + 0.16f * (random8() / 255.f);
    fw.sparks[k].x = fw.x;
    fw.sparks[k].y = fw.y;
    fw.sparks[k].z = fw.z;
    fw.sparks[k].vx = spd * horiz * cosf(az);
    fw.sparks[k].vy = spd * elev + 0.08f;
    fw.sparks[k].vz = spd * horiz * sinf(az);
  }
}

void explodeFirework(Firework& fw) {
  fw.exploded = true;
  fw.age = 0.f;
  for (int k = 0; k < 8; ++k) {
    fw.sparks[k].x = fw.x;
    fw.sparks[k].y = fw.y;
    fw.sparks[k].z = fw.z;
  }
}

// Cozy slow-twinkling palette glow faded in smoothly after Auto Idle Sec of silence.
CRGB sampleCozyIdle(int index, float x, float y, float z, uint8_t basePalette) {
  const float glowWave = Animation::sineWave(x * 5.f + z * 5.f + y * 6.f - show.idlePhase * kTwoPi);
  const float baseBri = 0.22f + 0.26f * glowWave;
  CRGB pixel = ColorFromPalette(currentPalette,
                                uint8_t(basePalette + y * 90.f + glowWave * 28.f),
                                uint8_t(220.f * baseBri), LINEARBLEND);
  const uint8_t rank = Animation::sparkleRank(index, 41);
  if (rank < 38) {
    const float tw = Animation::sineWave(show.idlePhase * kTwoPi * 3.f + rank * 0.45f);
    const float star = tw * tw * tw;
    if (star > 0.05f) {
      CRGB warm = blend(CRGB(255, 224, 150),
                        ColorFromPalette(currentPalette, uint8_t(basePalette + rank * 4), 255, LINEARBLEND),
                        90);
      warm.nscale8(uint8_t(230.f * star));
      pixel += warm;
    }
  }
  return pixel;
}

void updateExpressiveState(const AudioFrame& audio, const ChoreographyFrame& c,
                           float dt, float idleDelaySec) {
  // Smooth Vocal Aura from VocalDetector.
  const float vocalTarget = audio.silent ? 0.f
      : (audio.vocalActive ? fmaxf(0.42f, audio.vocalConfidence) : audio.vocalConfidence * 0.45f);
  show.vocalGlow = Animation::approach(
      show.vocalGlow, vocalTarget,
      Animation::smoothingTimeConstant(dt, vocalTarget > show.vocalGlow ? 0.16f : 0.45f));

  // Smooth Crescendo / Diminuendo loudness trend from AudioTrend.
  show.smoothTrend = Animation::approach(
      show.smoothTrend, audio.silent ? 0.f : audio.dynamicTrend,
      Animation::smoothingTimeConstant(dt, 0.35f));

  // Refresh unified twinkle seed only on clean glint cues (never 15x/sec static).
  if (c.glintCue) {
    show.glintSeed = random16();
  }
  if (c.tomCue) {
    show.tomHeight = 0.38f + 0.28f * (random8() / 255.f);
  }

  if (!audio.silent) {
    const float moodBlend = Animation::smoothingTimeConstant(dt, 2.2f);
    show.smoothArousal = Animation::approach(show.smoothArousal, audio.moodArousal, moodBlend);
    show.smoothValence = Animation::approach(show.smoothValence, audio.moodValence, moodBlend);
  }

  // Auto-Idle crossfade after idleDelaySec of silence; snaps back cleanly when music returns.
  show.idlePhase = fmodf(show.idlePhase + dt * 0.07f, 1.f);
  const float idleTarget = (idleDelaySec > 0.5f && audio.silenceSeconds >= idleDelaySec)
      ? Animation::clamp01((audio.silenceSeconds - idleDelaySec) / 2.5f)
      : 0.f;
  const float idleTau = idleTarget > show.idleMix ? 0.65f : 0.12f;
  show.idleMix = Animation::approach(show.idleMix, idleTarget, Animation::smoothingTimeConstant(dt, idleTau));
}

// Focused, non-competing overlays: Vocal Aura, Unified Twinkle, Backbeat/Tom, Buildup & Drop.
void addChoreographedOverlays(CRGB& color, int index, float x, float y, float z, float turn,
                              const ChoreographyFrame& c, uint8_t basePalette, float gain,
                              float dropImpact, float strobeLevel,
                              float vocalLevel, float glintLevel,
                              float backbeatLevel, bool allowBackbeat, float kickLevel) {
  // Leave the canopy clear for the snare. A kick lights the foot of
  // the tree immediately, even while a slower ring is still climbing.
  if (kickLevel > 0.0f && c.kickPulse > 0.015f && y < 0.32f) {
    const float foot = Animation::smoothPulse(y - 0.075f, 0.24f);
    const float impact = Animation::clamp01(foot * c.kickPulse * kickLevel * gain);
    CRGB punch = blend(ColorFromPalette(currentPalette, basePalette, 255, LINEARBLEND),
                       CRGB(255, 212, 150), 64);
    color += punch.nscale8(uint8_t(255.f * impact));
  }

  // 1. Warm golden / palette Vocal Aura blooming across the canopy (shines in calm/vocal verses).
  if (show.vocalGlow > 0.03f && vocalLevel > 0.01f) {
    const float calmBoost = c.section == SectionCalm ? 1.15f : 0.80f;
    const float band = Animation::smoothPulse(y - 0.58f, 0.32f);
    const float shimmer = 0.72f + 0.28f * Animation::sineWave(turn * kTwoPi * 2.f + y * 4.f - c.measurePhase * kTwoPi);
    const float bri = Animation::clamp01(show.vocalGlow * vocalLevel * calmBoost * band * shimmer * gain * 0.65f * c.baseDuck);
    if (bri > 0.01f) {
      CRGB vocalTint = blend(
          ColorFromPalette(currentPalette, uint8_t(basePalette + 38), 255, LINEARBLEND),
          CRGB(255, 214, 130), 145);
      vocalTint.nscale8(uint8_t(230.f * bri));
      color += vocalTint;
    }
  }

  // 2. Unified Upper-Canopy Twinkle (Hi-Hat + Bell/Piano): smooth breathing glints, zero white static.
  if (c.glintEnv > 0.04f && glintLevel > 0.01f && y > 0.36f) {
    const uint8_t rank = Animation::sparkleRank(index, show.glintSeed);
    const uint8_t countCut = uint8_t(5 + 14 * c.glintEnv * c.accentBudget);
    if (rank < countCut) {
      const float local = (1.f - float(rank) / float(countCut)) * c.glintEnv;
      const float breathe = 0.60f + 0.40f * Animation::sineWave(c.beatPhase * kTwoPi + rank * 0.6f);
      const float bri = Animation::clamp01(local * breathe * glintLevel * c.accentBudget * gain * 0.85f);
      if (bri > 0.01f) {
        CRGB glint = blend(
            ColorFromPalette(currentPalette, uint8_t(basePalette + 184 + rank * 3), 255, LINEARBLEND),
            CRGB::White, 195);
        glint.nscale8(uint8_t(245.f * bri));
        color += glint;
      }
    }
  }

  // 3. Backbeat (Beats 2 & 4) opposing-side crown bloom + warm mid-tree Tom band.
  if (allowBackbeat && backbeatLevel > 0.01f) {
    if (c.backbeatEnv > 0.03f) {
      const float oppTurn = fmodf(c.orbitAngle / kTwoPi + 0.5f, 1.f);
      const float sideWave = Animation::periodicPulse(turn - oppTurn, 0.28f);
      const float crown = Animation::smoothPulse(y - 0.66f, 0.28f);
      const float bri = Animation::clamp01(c.backbeatEnv * backbeatLevel * c.accentBudget * sideWave * crown * gain * 0.90f);
      if (bri > 0.01f) {
        CRGB snap = blend(
            ColorFromPalette(currentPalette, uint8_t(basePalette + 144), 255, LINEARBLEND),
            CRGB::White, 110);
        snap.nscale8(uint8_t(245.f * bri));
        color += snap;
      }
    }
    if (c.tomEnv > 0.03f) {
      const float band = Animation::smoothPulse(y - show.tomHeight, 0.13f);
      const float bri = Animation::clamp01(c.tomEnv * backbeatLevel * c.accentBudget * band * gain * 0.80f);
      if (bri > 0.01f) {
        color += ColorFromPalette(currentPalette, uint8_t(basePalette + 96),
                                  uint8_t(235.f * bri), LINEARBLEND);
      }
    }
  }

  // 4. Dramatic Rising 3D Buildup Helix (commands the tree while base layers duck).
  if (c.buildupEnv > 0.14f && dropImpact > 0.01f) {
    const float targetY = 0.12f + 0.84f * c.buildupEnv;
    const float spiralPhase = c.measurePhase * (2.f + 3.f * c.buildupEnv);
    const float spiral = Animation::periodicPulse(
        turn * 2.f + y * (1.8f + 2.8f * c.buildupEnv) - spiralPhase, 0.19f);
    const float band = Animation::smoothPulse(y - targetY, 0.26f);
    const float bri = Animation::clamp01(c.buildupEnv * dropImpact * spiral * band * 1.15f);
    if (bri > 0.01f) {
      CRGB buildColor = blend(
          ColorFromPalette(currentPalette, uint8_t(basePalette + 160), 255, LINEARBLEND),
          CRGB::White, uint8_t(150.f * c.buildupEnv));
      buildColor.nscale8(uint8_t(245.f * bri));
      color += buildColor;
    }
  }

  // 5. Explosive 3D Drop Shockwave Shell expanding smoothly from the heart of the tree.
  if (c.dropWave < 1.65f && dropImpact > 0.01f) {
    const float dist = sqrtf(x * x + (y - 0.44f) * (y - 0.44f) + z * z);
    const float shell = Animation::smoothPulse(dist - c.dropWave, 0.18f);
    const float fade = Animation::clamp01(1.f - c.dropWave / 1.60f);
    const float bri = Animation::clamp01(shell * fade * dropImpact * 1.15f);
    if (bri > 0.01f) {
      CRGB waveColor = blend(
          ColorFromPalette(currentPalette, uint8_t(basePalette + 128), 255, LINEARBLEND),
          CRGB::White, 185);
      waveColor.nscale8(uint8_t(255.f * bri));
      color += waveColor;
    }
  }

  // 6. Clean Downbeat / Drop Accent Bloom (smooth, never high-frequency strobe static).
  const float flash = fmaxf(c.dropFlash * dropImpact * 0.75f,
                            c.strobeEnv * strobeLevel * 0.55f);
  if (flash > 0.025f) {
    CRGB bloom = blend(
        ColorFromPalette(currentPalette, uint8_t(basePalette + 64), 255, LINEARBLEND),
        CRGB::White, 190);
    bloom.nscale8(uint8_t(240.f * Animation::clamp01(flash)));
    color += bloom;
  }
}

void renderSpectrumAurora(const AudioFrame& audio, float dt, float gain, float speed,
                          float punchExp, float bpmSync, float colorJump,
                          float dropImpact, float strobeLevel, float vocalLevel,
                          float sparkleLevel, float crescendoLevel, float backbeatLevel,
                          float idleDelaySec, bool entering) {
  if (entering) resetShow();

  ChoreographyParams params;
  params.speed = speed;
  params.bpmSync = bpmSync;
  params.colorJump = colorJump;
  params.influence = 0.85f;
  params.decayControl = Stage::parameter(Stage::P2, labDecay.load()) * 0.01f;
  params.directMode = false;
  params.leadSeconds = reactorMix[ReactorShowLead].value.load() * 0.001f;
  const ChoreographyFrame c = show.choreo.update(audio, dt, params);
  if (c.beatCue) ++cueCount;
  updateExpressiveState(audio, c, dt, idleDelaySec);

  const float crescendoMul = 1.f + show.smoothTrend * crescendoLevel * 0.42f;
  const float effGain = gain * fmaxf(0.55f, crescendoMul);

  const float bassRaw = Animation::clamp01(audio.bass * 0.70f + fmaxf(0.f, audio.vibeBass - 0.55f) * 0.42f);
  const float highRaw = Animation::clamp01(audio.treble * 0.80f + fmaxf(0.f, audio.vibeTreble - 0.55f) * 0.38f);
  const float bass = applyPunch(bassRaw, punchExp * 0.85f);
  const float high = applyPunch(highRaw, punchExp * 0.85f);

  const float washAlpha = Animation::smoothingTimeConstant(dt, 0.16f);
  show.smoothBass = Animation::approach(show.smoothBass, bass, washAlpha);
  show.smoothHigh = Animation::approach(show.smoothHigh, high, washAlpha);

  const float domNorm = audio.dominantFreqHz > 0.f
      ? Animation::clamp01((log2f(fmaxf(55.f, audio.dominantFreqHz) / 55.f)) / 6.86f)
      : 0.25f;
  show.freqShift = Animation::approach(
      show.freqShift, domNorm * 72.f, Animation::smoothingTimeConstant(dt, 0.55f));

  float punchedBands[FFT_BANDS];
  for (int b = 0; b < FFT_BANDS; ++b) {
    punchedBands[b] = applyPunch(audio.bands[b], punchExp * 0.88f);
  }

  // Strictly tempo/measure phase-locked curtain sweep (bass modulates glow, NOT speed!).
  const float angle = c.orbitAngle;
  const uint8_t paletteBase = uint8_t(int(c.palettePos + show.freqShift));
  const float beatGlow = c.beatBreath * 0.34f;
  const float sectionScale = (0.55f + 0.55f * c.sectionEnergy) * c.baseDuck;

  for (int i = 0; i < NUM_LEDS; ++i) {
    SpatialPoint p{};
    const bool mapped = spatialPoint(i, p);
    const float y = mapped ? Animation::clamp01(p.height()) : float(i) / (NUM_LEDS - 1);
    const float turn = mapped ? p.angle / 65536.f : float(i % 24) / 24.f;
    const float x = mapped ? p.x * 0.0001f : cosf(turn * kTwoPi) * coneRadius(y);
    const float z = mapped ? p.z * 0.0001f : sinf(turn * kTwoPi) * coneRadius(y);

    if (show.idleMix >= 0.995f) {
      leds[i] = sampleCozyIdle(i, x, y, z, paletteBase);
      continue;
    }

    const float bandVal = sampleBandInterpolated(punchedBands, y);
    const float curtain = Animation::sineWave(
        x * 8.f + z * 8.f + y * 7.f - angle + 0.8f * sinf(y * 5.f + angle * 0.5f));
    const float energy = Animation::clamp01(
        effGain * sectionScale *
        (bandVal * (0.20f + 0.80f * curtain) +
         show.smoothBass * (1.f - y) * 0.35f +
         beatGlow * (1.f - 0.55f * y)));
    const uint8_t colorIdx = uint8_t(paletteBase + y * 130.f + curtain * 32.f);
    CRGB color = ColorFromPalette(currentPalette, colorIdx, uint8_t(255.f * energy), LINEARBLEND);

    const float ribbon = Animation::periodicPulse(turn + y * 1.2f - c.measurePhase * c.spinDir, 0.16f);
    const float shimmer = Animation::clamp01(effGain * show.smoothHigh * ribbon * c.baseDuck);
    if (shimmer > 0.01f) {
      color += ColorFromPalette(currentPalette, uint8_t(colorIdx + 96),
                                uint8_t(225.f * shimmer), LINEARBLEND);
    }

    addChoreographedOverlays(color, i, x, y, z, turn, c, paletteBase, effGain,
                             dropImpact, strobeLevel, vocalLevel, sparkleLevel, backbeatLevel, true, 1.f);
    if (c.showLevel < 1.f) color.nscale8(uint8_t(255.f * c.showLevel));
    if (show.idleMix > 0.005f) {
      color = blend(color, sampleCozyIdle(i, x, y, z, paletteBase), uint8_t(255.f * show.idleMix));
    }
    leds[i] = color;
  }
}
}  // namespace

uint32_t showCueCount() { return cueCount.load(); }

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

static void renderAudioMix(int selected, const AudioFrame& audio, uint32_t elapsed,
                           bool entering, float gain) {
  const float dt = fminf(0.15f, elapsed * 0.001f);
  const bool reactor = selected == 36;
  const float speed = (0.5f + Stage::parameter(Stage::P1, labSpeed.load()) * 0.02f) * (reactor ? 0.85f : 1.f);

  const int configuredStyle = reactor ? Stage::parameter(Stage::P3, reactorMix[ReactorStyle].value.load()) : StyleStageShow;
  const float contrast = reactorMix[ReactorContrast].value.load() * 0.01f;
  const float bpmSync = selected == 35 ? 0.25f : (reactorMix[ReactorBpmSync].value.load() * 0.01f);
  const float colorJump = reactorMix[ReactorColorJump].value.load() * 0.01f;
  const float dropImpact = reactorMix[ReactorDropImpact].value.load() * 0.01f;
  const float strobeLevel = reactorMix[ReactorStrobe].value.load() * 0.01f;
  const float vocalLevel = reactorMix[ReactorVocalGlow].value.load() * 0.01f;
  const float sparkleLevel = reactorMix[ReactorSparkle].value.load() * 0.01f;
  const float crescendoLevel = reactorMix[ReactorCrescendo].value.load() * 0.01f;
  const float backbeatLevel = reactorMix[ReactorBackbeat].value.load() * 0.01f;
  const float idleDelaySec = float(reactorMix[ReactorIdleDelay].value.load());

  if (selected == 37) {
    renderSpectrumAurora(audio, dt, gain, speed, 1.0f + 2.6f * contrast, bpmSync, colorJump,
                         dropImpact, strobeLevel, vocalLevel, sparkleLevel, crescendoLevel,
                         backbeatLevel, idleDelaySec, entering);
    return;
  }

  const float influence = reactor ? reactorMix[MusicInfluence].value.load() * 0.01f : 1.f;
  const float hitScale = reactor ? (influence <= 0.01f ? 0.f : 0.45f + 0.55f * influence) : 1.f;
  float level[5] = {1, 1, 1, 1, 1};
  if (reactor) {
    for (int i = 0; i < 5; ++i) level[i] = reactorMix[AuroraLevel + i].value.load() * 0.01f;
  }
  const int layers = selected == 35 ? labLayers.load()
                                    : reactorMix[EnabledLayers].value.load();

  if (entering) resetShow();

  ChoreographyParams params;
  params.speed = speed;
  params.bpmSync = bpmSync;
  params.colorJump = colorJump;
  params.influence = influence;
  params.decayControl = Stage::parameter(Stage::P2, labDecay.load()) * 0.01f;
  params.directMode = (selected == 35);
  params.useSpectralRise = reactor;
  params.leadSeconds = reactorMix[ReactorShowLead].value.load() * 0.001f;
  const ChoreographyFrame c = show.choreo.update(audio, dt, params);
  if (c.beatCue) ++cueCount;
  updateExpressiveState(audio, c, dt, idleDelaySec);

  // Bar-synchronized Mood-Adaptive Style Director (switches cleanly on Beat 1, min 4 bars).
  int style = configuredStyle;
  float effectiveContrast = contrast;
  if (configuredStyle == StyleAutoMood) {
    const bool barBoundary = c.barCue || c.dropCue;
    if (!audio.silent && barBoundary && (c.dropCue || (c.barCount - show.lastStyleBar) >= 4u)) {
      int desired = show.autoStyle;
      if (c.section == SectionCalm) {
        desired = StyleStageShow;
      } else if (c.section == SectionPeak || c.section == SectionDrop) {
        desired = show.smoothValence >= 0.05f ? StyleFireworks : StyleClubBeatSync;
      } else {
        desired = show.smoothValence >= 0.f ? StyleBpmOrbitals : StyleSpectralFountain;
      }
      if (desired != show.autoStyle) {
        show.autoStyle = desired;
        show.lastStyleBar = c.barCount;
      }
    }
    style = show.autoStyle;
    effectiveContrast = Animation::clamp01(contrast * (0.60f + 0.55f * c.sectionEnergy));
  }

  const float punchExp = 1.0f + 2.6f * effectiveContrast;
  const float crescendoMul = 1.f + show.smoothTrend * crescendoLevel * 0.45f;
  const float sectionBoost = c.section == SectionCalm ? 0.72f
                           : (c.section == SectionDrop ? 1.25f
                           : (c.section == SectionPeak ? 1.12f : 1.0f));
  const float effGain = gain * fmaxf(0.55f, crescendoMul) * sectionBoost;

  const float bassRaw = Animation::clamp01(audio.bass * 0.65f + fmaxf(0.f, audio.vibeBass - 0.55f) * 0.48f);
  const float midRaw = Animation::clamp01(audio.mid * 0.65f + fmaxf(0.f, audio.vibeMid - 0.55f) * 0.45f);
  const float highRaw = Animation::clamp01(audio.treble * 0.70f + fmaxf(0.f, audio.vibeTreble - 0.60f) * 0.42f);
  const float bass = applyPunch(bassRaw, punchExp);
  const float mid = applyPunch(midRaw, punchExp);
  const float high = applyPunch(highRaw, punchExp);

  const float washBlend = Animation::smoothingTimeConstant(dt, reactor ? 0.20f : 0.11f);
  show.smoothBass = Animation::approach(show.smoothBass, bass, washBlend);
  show.smoothMid = Animation::approach(show.smoothMid, mid, washBlend);
  show.smoothHigh = Animation::approach(show.smoothHigh, high, washBlend);

  // Advance beat-synchronized 3D spatial animations (travel times locked to beatPeriod!).
  for (BeatRing& ring : show.rings) {
    if (ring.strength > 0.f) {
      // Exact 2-beat climb bottom -> top (1.5 beats during peak/drop).
      const float climbRate = (1.f / (c.beatPeriod * 2.0f)) * ring.speedMul;
      ring.height += dt * climbRate;
      if (ring.height > 1.22f) ring.strength = 0.f;
    }
  }
  for (SnareBurst& b : show.bursts) {
    if (b.strength > 0.f) {
      b.age += dt;
      if (b.age >= b.duration) b.strength = 0.f;
    }
  }
  for (Firework& fw : show.fireworks) {
    if (!fw.active) continue;
    fw.age += dt;
    if (!fw.exploded) {
      const float prog = Animation::clamp01(fw.age / fw.climbDuration);
      // Smooth ease-out ascent so shell decelerates naturally into its apex right on the next beat!
      const float eased = 1.f - (1.f - prog) * (1.f - prog);
      fw.y = fw.startY + (fw.apex - fw.startY) * eased;
      const float r = coneRadius(fw.y) * 0.85f;
      const float ang = atan2f(fw.z, fw.x);
      fw.x = r * cosf(ang);
      fw.z = r * sinf(ang);
      if (prog >= 1.f) explodeFirework(fw);
    } else {
      const float drag = Animation::decayFactor(dt, 1.35f);
      for (FireworkSpark& sp : fw.sparks) {
        sp.vx *= drag;
        sp.vz *= drag;
        sp.vy = sp.vy * drag - 0.24f * dt;
        sp.x += sp.vx * dt;
        sp.y += sp.vy * dt;
        sp.z += sp.vz * dt;
      }
      if (fw.age >= fw.burstDuration) fw.active = false;
    }
  }

  // Primary Beat Cue -> Rings, Club Quadrants, and Choreographed Firework Launches.
  const bool calmSkipBackbeat = c.choreographed && audio.barAligned && c.section == SectionCalm &&
                               (c.beatNumber == 2 || c.beatNumber == 4);
  if (c.beatCue) {
    const uint8_t beatIdx = c.beatNumber - 1;
    show.lastBeatNum = c.beatNumber;
    show.quadrantAngle = beatIdx * 0.25f;
    show.quadrantEnergy = 1.f;

    if (!calmSkipBackbeat) {
      // Launch a bold, wide 3D beat ring (stronger & wider on Downbeat Beat 1).
      const bool spawnRing = (style == StyleStageShow) ||
                             (style == StyleSpectralFountain && c.downbeatCue) ||
                             (style == StyleBpmOrbitals && c.downbeatCue);
      if (spawnRing) {
        BeatRing& ring = show.rings[show.nextRing];
        ring.height = 0.f;
        ring.strength = Animation::clamp01((c.downbeatCue ? 0.90f : 0.68f) + 0.32f * bassRaw);
        ring.width = c.downbeatCue ? 0.15f : 0.10f;
        ring.speedMul = (c.section == SectionPeak || c.section == SectionDrop) ? 1.30f : 1.0f;
        ring.colorIndex = uint8_t(int(c.palettePos) + (c.downbeatCue ? 0 : 40));
        show.nextRing = (show.nextRing + 1) % 3;
      }

      if (style == StyleFireworks) {
        // Launch cleanly on Beat 1 & 3 (or every beat in Peak/Drop) -> bursts right on Beat 2 & 4!
        const bool launchNow = !c.choreographed || c.barCue || c.beatNumber == 3 ||
                               c.section == SectionPeak || c.section == SectionDrop;
        if (launchNow) {
          const float launchAngle = c.orbitAngle + (beatIdx * 1.5707963f);
          const float apex = 0.56f + 0.26f * (random8() / 255.f);
          spawnFirework(launchAngle, apex, uint8_t(int(c.palettePos) + beatIdx * 36),
                        c.beatPeriod, false);
        }
      }
    }
  } else {
    // Smooth 0.9-beat tail on Club Beat Sync wedges so each beat steps cleanly without flickering.
    show.quadrantEnergy *= Animation::decayFactor(dt, 1.55f / c.beatPeriod);
  }

  // Grand 3-shell synchronized burst on Drops in Fireworks style.
  if (c.dropCue && style == StyleFireworks) {
    for (int k = 0; k < 3; ++k) {
      spawnFirework(k * (kTwoPi / 3.f) + c.orbitAngle, 0.36f + 0.24f * k,
                    uint8_t(int(c.palettePos) + k * 64), c.beatPeriod, true);
    }
  }

  // Secondary Snare Accent -> Deliberate 3D upper-mid canopy bloom.
  const bool styleAllowsSnare = (style == StyleStageShow) || (style == StyleFireworks) ||
                                (style == StyleBpmOrbitals && c.section != SectionCalm);
  if (c.snareCue && styleAllowsSnare && !entering) {
    // Place burst cleanly in the upper-mid canopy on the opposing side from the primary beam.
    const float a = fmodf(c.orbitAngle + 3.1415926f + (random8() / 255.f - 0.5f) * 1.2f, kTwoPi);
    const float sy = 0.42f + 0.36f * (random8() / 255.f);
    const float sr = coneRadius(sy) * 0.88f;
    SnareBurst& b = show.bursts[show.nextBurst];
    b.x = sr * cosf(a);
    b.y = sy;
    b.z = sr * sinf(a);
    b.age = 0.f;
    b.duration = fmaxf(0.18f, c.beatPeriod * 0.55f);
    b.strength = Animation::clamp01(0.75f + 0.35f * midRaw) * c.accentBudget;
    b.colorIndex = uint8_t(int(c.palettePos) + 128);
    show.nextBurst = (show.nextBurst + 1) % 2;

    if (style == StyleFireworks) {
      // Detonate any climbing firework shell right on the snare hit for crisp visual sync!
      for (Firework& fw : show.fireworks) {
        if (fw.active && !fw.exploded && fw.y > 0.34f) {
          explodeFirework(fw);
          break;
        }
      }
    }
  }

  const float ambient = reactor ? (1.f - influence) * (1.f - influence) * 0.34f : 0.f;
  // Pull the continuous wash back on attacks and in verses. Preserve
  // negative space between hits without dimming rings or snare bursts.
  const float wash = (0.50f + 0.50f * c.sectionEnergy) * (1.f - 0.55f * c.kickPulse);
  const float lowWash = ambient + wash * show.smoothBass;
  const float midWash = ambient + wash * show.smoothMid;
  const float highWash = ambient + wash * show.smoothHigh;
  const uint8_t basePalette = uint8_t(int(c.palettePos + show.smoothValence * 16.f));
  const float angle = c.orbitAngle;
  const float beamTurn = c.orbitAngle / kTwoPi;

  float punchedBands[FFT_BANDS];
  float punchedPeaks[FFT_BANDS];
  if (style == StyleSpectralFountain) {
    for (int b = 0; b < FFT_BANDS; ++b) {
      punchedBands[b] = applyPunch(audio.bands[b], punchExp * 0.85f);
      punchedPeaks[b] = applyPunch(audio.bandPeaks[b], punchExp * 0.85f);
    }
  }

  // Strictly measure-phase-locked 3D comet orbitals (larger & clearer silhouettes).
  struct Orb { float x, y, z, r, tailSpan, dir; uint8_t col; float bri; };
  Orb orbs[3];
  int orbCount = 0;
  if (style == StyleBpmOrbitals) {
    orbCount = (c.section == SectionCalm && highWash < 0.25f) ? 2 : 3;
    const float y0 = 0.24f + 0.22f * sinf(angle);
    const float y1 = 0.56f + 0.22f * cosf(angle);
    const float y2 = 0.78f + 0.12f * sinf(angle * 2.f);
    const float r0 = coneRadius(y0) * (0.90f + 0.16f * c.beatBreath);
    const float r1 = coneRadius(y1) * 0.94f;
    const float r2 = coneRadius(y2) * 0.96f;

    // Orb 0: Primary Beat Comet (1 full revolution per measure, swells on every beat).
    orbs[0].x = r0 * cosf(angle); orbs[0].y = y0; orbs[0].z = r0 * sinf(angle);
    orbs[0].r = 0.21f + 0.10f * c.beatBreath; orbs[0].tailSpan = 0.42f; orbs[0].dir = c.spinDir;
    orbs[0].col = basePalette;
    orbs[0].bri = Animation::clamp01((0.45f + 0.85f * fmaxf(lowWash, c.beatBreath)) * c.baseDuck);

    // Orb 1: Counter-Orbit Harmony Comet (180 deg symmetry, flares on Beats 2 & 4 / mid).
    const float a1 = -angle + 3.1415926f;
    orbs[1].x = r1 * cosf(a1); orbs[1].y = y1; orbs[1].z = r1 * sinf(a1);
    orbs[1].r = 0.18f + 0.08f * fmaxf(midWash, c.backbeatEnv); orbs[1].tailSpan = 0.36f; orbs[1].dir = -c.spinDir;
    orbs[1].col = uint8_t(basePalette + 96);
    orbs[1].bri = Animation::clamp01((0.35f + 0.85f * fmaxf(midWash, c.backbeatEnv * 0.85f)) * c.baseDuck);

    // Orb 2: High Crown Comet (harmonic 2x measure orbit in energetic passages).
    const float a2 = angle * 2.f + 1.5707963f;
    orbs[2].x = r2 * cosf(a2); orbs[2].y = y2; orbs[2].z = r2 * sinf(a2);
    orbs[2].r = 0.15f + 0.06f * highWash; orbs[2].tailSpan = 0.30f; orbs[2].dir = c.spinDir;
    orbs[2].col = uint8_t(basePalette + 168);
    orbs[2].bri = Animation::clamp01((0.25f + 0.90f * highWash) * c.accentBudget * c.baseDuck);
  }

  // A muted mix includes the style-specific canvas, accents and idle lights.
  // Keep the beat clock and animation state advancing while the output is off.
  bool anyLayer = false;
  for (int j = 0; j < 5; ++j) {
    if ((layers & (1 << j)) && level[j] > 0.f) anyLayer = true;
  }
  if (!anyLayer) {
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    return;
  }

  // The short low sweep follows actual hit cues until the beat clock
  // can take over. Let the wash and previous ring recede between beats.
  const bool stage = reactor && style == StyleStageShow;
  const float ringLevel = (layers & Rings) ? level[1] : 0.f;
  const float pulse = stage ? ringLevel * hitScale * c.beatPulse : 0.f;
  const float depth = stage ? 0.78f * ringLevel * influence : 0.f;
  const uint8_t beatScale = uint8_t(255.f * (1.f - depth * (1.f - c.beatPulse)));
  const float lift = 0.09f + 0.24f * (1.f - c.beatPulse);
  // Secondary kick detections between beats still get a local response,
  // without hitting as hard as the main beat or retriggering the sweep.
  const float phaseDistance = fminf(audio.beatPhase, 1.f - audio.beatPhase);
  const float kickLevel = ringLevel * (stage && c.choreographed
      ? 0.20f + 0.80f * Animation::smoothPulse(phaseDistance, 0.28f) : 1.f);

  // Unified glint strength merges Hat layer + Bell Sparkle slider without double-layering.
  const float unifiedGlint = (layers & Hat)
      ? fmaxf(level[4] * 0.70f, sparkleLevel * 0.85f)
      : (sparkleLevel * 0.75f);
  const bool allowOverlayBackbeat = (style != StyleSpectralFountain);

  for (int i = 0; i < NUM_LEDS; ++i) {
    SpatialPoint p{};
    const bool mapped = spatialPoint(i, p);
    const float y = mapped ? Animation::clamp01(p.height()) : float(i) / (NUM_LEDS - 1);
    const float turn = mapped ? p.angle / 65536.f : float(i % 24) / 24.f;
    const float x = mapped ? p.x * 0.0001f : cosf(turn * kTwoPi) * coneRadius(y);
    const float z = mapped ? p.z * 0.0001f : sinf(turn * kTwoPi) * coneRadius(y);

    if (show.idleMix >= 0.995f) {
      leds[i] = sampleCozyIdle(i, x, y, z, basePalette);
      continue;
    }

    CRGB color = CRGB::Black;

    if (style == StyleStageShow) {
      // Base canvas: wide breathing 3D wave + tempo-locked sculptural spotlight sweep.
      if (layers & Aurora) {
        const float wave = Animation::sineWave(x * 7.f + z * 7.f + y * 6.f - angle);
        const float calmBreath = c.section == SectionCalm ? (0.45f + 0.35f * wave) : (0.14f + 0.65f * wave);
        const float energy = lowWash * (1.f - y * 0.8f) + midWash * (0.20f + 0.65f * y);
        const float beamWidth = c.section == SectionCalm ? 0.24f : 0.19f;
        const float beam = bpmSync > 0.05f
            ? Animation::periodicPulse(turn - beamTurn - y * 0.22f * c.spinDir, beamWidth) *
                  bpmSync * (0.30f + 0.85f * c.beatBreath) * (0.45f + 0.55f * c.sectionEnergy)
            : 0.f;
        const float bri = level[0] * c.baseDuck *
                          Animation::clamp01(effGain * (energy * calmBreath * 0.75f + beam * 0.95f));
        if (bri > 0.008f) {
          color += ColorFromPalette(currentPalette,
                                    uint8_t(basePalette + y * 96.f + wave * 28.f),
                                    uint8_t(240.f * bri), LINEARBLEND);
        }
      }
      if (pulse > 0.01f) {
        const float shape = Animation::smoothPulse(y - lift, 0.32f);
        const float strength = Animation::clamp01(pulse * shape * effGain);
        if (strength > 0.01f) {
          color += ColorFromPalette(currentPalette, basePalette, uint8_t(220.f * strength), LINEARBLEND);
        }
      }
      // Pronounced, wide 2-beat climbing 3D Beat Rings with crisp leading crest & soft wake.
      if (layers & Rings) {
        for (const BeatRing& ring : show.rings) {
          if (ring.strength <= 0.f) continue;
          const float dy = y - ring.height;
          if (dy > ring.width || dy < -ring.width * 1.9f) continue;
          const float fadeTop = Animation::clamp01((1.20f - ring.height) / 0.30f);
          const float shape = dy >= 0.f
              ? Animation::smoothPulse(dy, ring.width * 0.75f)
              : Animation::smoothPulse(dy, ring.width * 1.65f);
          const float bri = level[1] * hitScale * fadeTop * ring.strength * c.baseDuck *
                            Animation::clamp01(shape * effGain);
          if (bri > 0.008f) {
            CRGB ringCol = ColorFromPalette(currentPalette, ring.colorIndex, 255, LINEARBLEND);
            if (fabsf(dy) < ring.width * 0.28f) ringCol = blend(ringCol, CRGB::White, 80);
            ringCol.nscale8(uint8_t(255.f * bri));
            color += ringCol;
          }
        }
      }
      // Graceful measure-locked 3D treble ribbon (restrained so it frames rather than competes).
      if (layers & Treble) {
        const float helix = Animation::periodicPulse(turn * 2.f + y * 1.4f - c.measurePhase * 2.f * c.spinDir, 0.14f);
        const float bri = level[2] * c.baseDuck * c.accentBudget *
                          Animation::clamp01(highWash * effGain * helix * 0.85f);
        if (bri > 0.008f) {
          color += ColorFromPalette(currentPalette,
                                    uint8_t(basePalette + 128 + y * 64.f),
                                    uint8_t(225.f * bri), LINEARBLEND);
        }
      }
    } else if (style == StyleBpmOrbitals) {
      // Clean dark backdrop (only soft ambient if Music Influence < 100%) so 3D comets pop!
      if (ambient > 0.01f && (layers & Aurora)) {
        color += ColorFromPalette(currentPalette, uint8_t(basePalette + y * 70.f),
                                  uint8_t(120.f * ambient * level[0] * c.baseDuck), LINEARBLEND);
      }
      for (int o = 0; o < orbCount; ++o) {
        const float dx = x - orbs[o].x, dy = y - orbs[o].y, dz = z - orbs[o].z;
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        float light = Animation::smoothPulse(dist, orbs[o].r);
        // Long sweeping 3D comet wake around the tree cone.
        const float orbTurn = atan2f(orbs[o].z, orbs[o].x) / kTwoPi;
        const float trailAng = remainderf(turn - orbTurn, 1.f) * orbs[o].dir;
        if (trailAng < 0.f && trailAng > -orbs[o].tailSpan) {
          const float wake = (1.f + trailAng / orbs[o].tailSpan);
          const float wakeBand = Animation::smoothPulse(y - orbs[o].y, orbs[o].r * 0.78f);
          light = fmaxf(light, wake * wake * wakeBand * 0.80f);
        }
        const float bri = Animation::clamp01(light * orbs[o].bri * effGain);
        if (bri > 0.008f) {
          CRGB orbCol = ColorFromPalette(currentPalette, orbs[o].col, 255, LINEARBLEND);
          if (dist < orbs[o].r * 0.45f) orbCol = blend(orbCol, CRGB::White, 120);
          orbCol.nscale8(uint8_t(255.f * bri));
          color += orbCol;
        }
      }
      // Subtle Downbeat-only ring accent in Orbitals.
      if (layers & Rings) {
        for (const BeatRing& ring : show.rings) {
          if (ring.strength <= 0.f) continue;
          const float fadeTop = Animation::clamp01((1.20f - ring.height) / 0.30f);
          const float crest = Animation::smoothPulse(y - ring.height, ring.width * 0.85f);
          const float bri = level[1] * hitScale * fadeTop * ring.strength * c.baseDuck *
                            Animation::clamp01(crest * effGain) * 0.65f;
          if (bri > 0.008f) {
            color += ColorFromPalette(currentPalette, ring.colorIndex, uint8_t(235.f * bri), LINEARBLEND);
          }
        }
      }
    } else if (style == StyleFireworks) {
      // Quiet starry night backdrop between aerial bursts.
      if ((layers & Aurora) && ambient > 0.01f && Animation::sparkleRank(i, 7) < 20) {
        const float tw = Animation::sineWave(c.phrasePhase * kTwoPi * 2.f + i * 0.37f);
        color += ColorFromPalette(currentPalette, uint8_t(basePalette + i),
                                  uint8_t(140.f * level[0] * ambient * tw), LINEARBLEND);
      }
      for (const Firework& fw : show.fireworks) {
        if (!fw.active) continue;
        if (!fw.exploded) {
          const float dx = x - fw.x, dy = y - fw.y, dz = z - fw.z;
          const float horiz = hypotf(dx, dz);
          if (horiz < 0.18f && dy <= 0.08f && dy >= -0.28f) {
            const float head = Animation::smoothPulse(sqrtf(dx * dx + dy * dy + dz * dz), 0.11f);
            const float tail = dy < 0.f ? (1.f + dy / 0.28f) * Animation::smoothPulse(horiz, 0.085f) * 0.72f : 0.f;
            const float bri = Animation::clamp01(fmaxf(head, tail) * effGain);
            if (bri > 0.01f) {
              color += blend(ColorFromPalette(currentPalette, fw.colorIndex, 255, LINEARBLEND),
                             CRGB::White, 130).nscale8(uint8_t(255.f * bri));
            }
          }
        } else {
          const float ageFrac = Animation::clamp01(fw.age / fw.burstDuration);
          const float fade = (1.f - ageFrac) * (1.f - ageFrac * 0.45f);
          // Expanding volumetric core & shock ring right at detonation.
          if (ageFrac < 0.45f) {
            const float cdist = sqrtf((x - fw.x) * (x - fw.x) + (y - fw.y) * (y - fw.y) + (z - fw.z) * (z - fw.z));
            const float shellR = ageFrac * 0.55f;
            const float core = Animation::smoothPulse(cdist - shellR, 0.14f) * (1.f - ageFrac / 0.45f);
            if (core > 0.01f) {
              color += blend(ColorFromPalette(currentPalette, fw.colorIndex, 255, LINEARBLEND),
                             CRGB::White, 175).nscale8(uint8_t(255.f * core));
            }
          }
          for (int k = 0; k < 8; ++k) {
            const auto& sp = fw.sparks[k];
            const float dy = fabsf(y - sp.y);
            if (dy > 0.16f) continue;
            const float dx = x - sp.x, dz = z - sp.z;
            const float d = sqrtf(dx * dx + dy * dy + dz * dz);
            const float light = Animation::smoothPulse(d, 0.14f) * fade;
            if (light > 0.01f) {
              const float bri = Animation::clamp01(light * effGain);
              color += ColorFromPalette(currentPalette, uint8_t(fw.colorIndex + k * 12),
                                        uint8_t(255.f * bri), LINEARBLEND);
            }
          }
        }
      }
    } else if (style == StyleSpectralFountain) {
      // Clean 4-way symmetric 3D EQ rotating smoothly on measurePhase.
      const float mirrored = fabsf(remainderf((turn - c.measurePhase * 0.5f * c.spinDir) * 2.f, 1.f)) * 2.f;
      const float bandVal = Animation::clamp01(sampleBandInterpolated(punchedBands, mirrored) * effGain * c.baseDuck);
      const float peakVal = fmaxf(bandVal, Animation::clamp01(sampleBandInterpolated(punchedPeaks, mirrored) * effGain * c.baseDuck));
      const uint8_t colIdx = uint8_t(basePalette + mirrored * 165.f + y * 42.f);
      if (bandVal > 0.01f) {
        const float fill = Animation::clamp01((bandVal - y + 0.04f) / 0.08f);
        if (fill > 0.f) {
          color += ColorFromPalette(currentPalette, colIdx, uint8_t(240.f * fill), LINEARBLEND);
        }
      }
      if (peakVal > 0.03f) {
        const float cap = Animation::smoothPulse(y - peakVal, 0.035f);
        if (cap > 0.01f) {
          color += blend(ColorFromPalette(currentPalette, colIdx, 255, LINEARBLEND),
                         CRGB::White, 195).nscale8(uint8_t(255.f * cap));
        }
      }
      if (layers & Rings) {
        for (const BeatRing& ring : show.rings) {
          if (ring.strength <= 0.f) continue;
          const float fadeTop = Animation::clamp01((1.20f - ring.height) / 0.30f);
          const float crest = Animation::smoothPulse(y - ring.height, ring.width * 0.7f);
          const float bri = level[1] * hitScale * fadeTop * ring.strength * c.baseDuck *
                            Animation::clamp01(crest * effGain) * 0.65f;
          if (bri > 0.008f) {
            color += ColorFromPalette(currentPalette, ring.colorIndex, uint8_t(240.f * bri), LINEARBLEND);
          }
        }
      }
    } else if (style == StyleClubBeatSync) {
      // Bold, unmistakable 4-beat architectural 3D wedges stepping cleanly around the tree.
      const float activeAngle = c.choreographed
          ? (c.beatNumber - 1) * 0.25f
          : show.quadrantAngle;
      const float wedgeEnergy = c.choreographed
          ? fmaxf(show.quadrantEnergy, c.beatBreath * 0.85f)
          : show.quadrantEnergy;
      const float slice = Animation::periodicPulse(turn - activeAngle, 0.25f);
      const float opposite = Animation::periodicPulse(turn - (activeAngle + 0.5f), 0.20f);
      const float qMask = fmaxf(slice, opposite * 0.35f);
      const float qBri = Animation::clamp01(qMask * wedgeEnergy * c.baseDuck * effGain * (0.50f + 0.55f * bassRaw));
      if (qBri > 0.008f) {
        color += ColorFromPalette(currentPalette,
                                  uint8_t(basePalette + show.lastBeatNum * 56 + y * 55.f),
                                  uint8_t(255.f * qBri), LINEARBLEND);
      }
      // Grand top-to-bottom horizontal Bar-1 sweep plane across 1.6 beats.
      if (c.downbeatSweep > 0.02f) {
        const float sweepY = c.downbeatSweep;
        const float bar = Animation::smoothPulse(y - sweepY, 0.16f);
        if (bar > 0.01f) {
          color += blend(ColorFromPalette(currentPalette, uint8_t(basePalette + 128), 255, LINEARBLEND),
                         CRGB::White, 150).nscale8(uint8_t(255.f * bar * (0.4f + 0.6f * c.downbeatSweep)));
        }
      }
      // Solid tempo-locked base thump.
      const float basePulse = Animation::clamp01((1.f - y * 1.45f) * c.beatBreath * c.baseDuck * effGain);
      if (basePulse > 0.01f) {
        color += ColorFromPalette(currentPalette, basePalette, uint8_t(225.f * basePulse), LINEARBLEND);
      }
      if (layers & Treble) {
        const float rim = Animation::periodicPulse(turn * 2.f - c.measurePhase * 2.f * c.spinDir, 0.14f) *
                          highWash * c.accentBudget * c.baseDuck * effGain;
        if (rim > 0.01f) {
          color += ColorFromPalette(currentPalette, uint8_t(basePalette + 160),
                                    uint8_t(215.f * Animation::clamp01(rim)), LINEARBLEND);
        }
      }
    }

    // Deliberate 3D Snare Blooms (larger, smoother, upper-mid canopy, never rapid clutter).
    if ((layers & Snare) && styleAllowsSnare) {
      float snareLight = 0.f;
      uint8_t snareCol = uint8_t(basePalette + 128);
      for (const SnareBurst& b : show.bursts) {
        if (b.strength <= 0.01f) continue;
        const float prog = Animation::clamp01(b.age / b.duration);
        const float env = (1.f - prog) * (1.f - prog * 0.35f) * b.strength;
        if (env <= 0.02f) continue;
        const float dx = x - b.x, dy = y - b.y, dz = z - b.z;
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        const float radius = 0.22f + 0.28f * prog;
        const float hit = Animation::smoothPulse(dist, radius) * env;
        if (hit > snareLight) {
          snareLight = hit;
          snareCol = b.colorIndex;
        }
      }
      const float bri = level[3] * hitScale * Animation::clamp01(snareLight * effGain);
      if (bri > 0.01f) {
        CRGB accent = blend(ColorFromPalette(currentPalette, snareCol, 255, LINEARBLEND),
                            CRGB::White, 140);
        accent.nscale8(uint8_t(245.f * bri));
        color += accent;
      }
    }

    addChoreographedOverlays(color, i, x, y, z, turn, c, basePalette, effGain,
                             dropImpact, strobeLevel, vocalLevel, unifiedGlint,
                             backbeatLevel, allowOverlayBackbeat, kickLevel);

    if (beatScale < 255) color.nscale8(beatScale);
    if (c.showLevel < 1.f) color.nscale8(uint8_t(255.f * c.showLevel));
    if (show.idleMix > 0.005f) {
      color = blend(color, sampleCozyIdle(i, x, y, z, basePalette), uint8_t(255.f * show.idleMix));
    }

    leds[i] = color;
  }
}

void renderAudioLab(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering) {
  // Below unity, fade the finished frame so even saturated accents and
  // idle lights obey the fader. Above unity retain the per-layer boost.
  const int percent = Stage::parameter(Stage::P0, labGain.load());
  renderAudioMix(selected, audio, elapsed, entering, fmaxf(1.f, percent * 0.01f));
  if (percent < 100) {
    const uint8_t scale = uint8_t(255 * percent / 100);
    for (int i = 0; i < NUM_LEDS; ++i) leds[i].nscale8(scale);
  }
}
