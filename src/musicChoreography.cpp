#include "musicChoreography.h"
#include "animationPrimitives.h"
#include <math.h>

namespace {
constexpr float kTwoPi = 6.2831853f;

inline float wrapUnit(float v) {
  v = fmodf(v, 1.f);
  return v < 0.f ? v + 1.f : v;
}

// Shortest signed distance on the [0, 1) circle, in [-0.5, +0.5].
inline float circleDelta(float target, float current) {
  float d = wrapUnit(target - current);
  if (d > 0.5f) d -= 1.f;
  return d;
}

inline float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}
}  // namespace

MusicChoreographer::MusicChoreographer() {
  reset();
}

void MusicChoreographer::reset() {
  beatPhase = 0.f;
  measurePhase = 0.f;
  orbitAngle = 0.f;
  spinDir = 1.f;
  barCount = 0;

  sinceBeat = 2.f;
  sinceSnare = 2.f;
  sinceBackbeat = 2.f;
  sinceTom = 2.f;
  sinceGlint = 2.f;
  sinceDrop = 4.f;

  beatPulse = 0.f;
  downbeatSweep = 0.f;
  backbeatEnv = 0.f;
  tomEnv = 0.f;
  glintEnv = 0.f;
  strobeEnv = 0.f;
  buildupEnv = 0.f;
  dropFlash = 0.f;
  dropWave = 5.f;
  sectionEnergy = 0.35f;
  paletteTarget = 0.f;
  palettePos = 0.f;
  phaseInitialized = false;
}

ChoreographyFrame MusicChoreographer::update(const AudioFrame& audio, float dtSeconds,
                                             const ChoreographyParams& params) {
  const float dt = clampf(dtSeconds, 0.001f, 0.15f);
  const float bpmSync = Animation::clamp01(params.bpmSync);
  const float colorJump = Animation::clamp01(params.colorJump);
  const float influence = Animation::clamp01(params.influence);
  const float decayCtrl = Animation::clamp01(params.decayControl);

  sinceBeat = fminf(10.f, sinceBeat + dt);
  sinceSnare = fminf(10.f, sinceSnare + dt);
  sinceBackbeat = fminf(10.f, sinceBackbeat + dt);
  sinceTom = fminf(10.f, sinceTom + dt);
  sinceGlint = fminf(10.f, sinceGlint + dt);
  sinceDrop = fminf(10.f, sinceDrop + dt);

  // 1. Determine tempo lock & choreographed vs direct reactive regime.
  const bool validBpm = !audio.silent && audio.bpm >= 50.f && audio.bpm <= 220.f;
  const bool bpmLocked = validBpm && (audio.tempoLocked || audio.beatConfidence >= 0.28f);
  const bool choreographed = !params.directMode && bpmLocked && bpmSync >= 0.45f;

  const float freeBps = clampf(params.speed * 1.15f, 0.45f, 3.0f);
  const float detectedBps = validBpm ? (audio.bpm / 60.f) : freeBps;
  const float beatsPerSec = choreographed
                                ? detectedBps
                                : (freeBps * (1.f - bpmSync) + detectedBps * bpmSync);
  const float beatPeriod = clampf(1.f / fmaxf(0.4f, beatsPerSec), 0.27f, 1.35f);

  // 2. Phase-lock beatPhase, measurePhase, and orbitAngle directly to the musical clock.
  //    Bass energy NEVER warps animation speed when BPM-synced.
  if (bpmLocked && bpmSync > 0.10f) {
    if (!phaseInitialized) {
      beatPhase = Animation::clamp01(audio.beatPhase);
      measurePhase = Animation::clamp01(audio.measurePhase);
      orbitAngle = measurePhase * kTwoPi;
      phaseInitialized = true;
    } else {
      // Advance nominally at exact tempo, then smoothly pull onto audio.beatPhase / measurePhase.
      // On a sudden Beat-1 phase jump (e.g. manual Tap Tempo), snap immediately.
      const bool phaseJump = (audio.hits & AudioHitDownbeat) != 0 &&
                             fabsf(circleDelta(audio.measurePhase, measurePhase)) > 0.14f;
      if (phaseJump) {
        beatPhase = Animation::clamp01(audio.beatPhase);
        measurePhase = Animation::clamp01(audio.measurePhase);
      } else {
        beatPhase = wrapUnit(beatPhase + dt * beatsPerSec);
        measurePhase = wrapUnit(measurePhase + dt * beatsPerSec * 0.25f);
        const float pull = Animation::smoothingTimeConstant(dt, 0.14f - 0.08f * bpmSync) * bpmSync;
        beatPhase = wrapUnit(beatPhase + circleDelta(audio.beatPhase, beatPhase) * pull);
        measurePhase = wrapUnit(measurePhase + circleDelta(audio.measurePhase, measurePhase) * pull);
      }

      // Orbit angle tracks measurePhase cleanly (respecting spinDir reversals on phrase boundaries).
      const float pull = Animation::smoothingTimeConstant(dt, 0.14f - 0.08f * bpmSync) * bpmSync;
      const float targetOrbit = wrapUnit(spinDir > 0.f ? measurePhase : (1.f - measurePhase));
      const float curOrbitNorm = wrapUnit(orbitAngle / kTwoPi);
      const float nextOrbitNorm = wrapUnit(
          curOrbitNorm + dt * beatsPerSec * 0.25f * spinDir +
          circleDelta(targetOrbit, curOrbitNorm) * pull * 0.65f);
      orbitAngle = nextOrbitNorm * kTwoPi;
    }
  } else {
    phaseInitialized = false;
    beatPhase = wrapUnit(beatPhase + dt * beatsPerSec);
    measurePhase = wrapUnit(measurePhase + dt * beatsPerSec * 0.25f);
    orbitAngle = wrapUnit(orbitAngle / kTwoPi + dt * beatsPerSec * 0.25f * spinDir) * kTwoPi;
  }

  // 3. Musical section energy & contrast director (Calm -> Groove -> Buildup -> Peak / Drop).
  const float energyTarget = audio.silent
      ? 0.f
      : Animation::clamp01(audio.moodArousal * 0.55f +
                           audio.level * 0.35f +
                           fmaxf(0.f, audio.dynamicTrend) * 0.22f);
  const float energyTau = energyTarget > sectionEnergy ? 0.55f : 1.90f;
  sectionEnergy = Animation::approach(sectionEnergy, energyTarget,
                                      Animation::smoothingTimeConstant(dt, energyTau));

  const float prevBuildupEnv = buildupEnv;
  const float buildupTarget = audio.silent ? 0.f : Animation::clamp01(audio.buildupProgress);
  buildupEnv = Animation::approach(
      buildupEnv, buildupTarget,
      Animation::smoothingTimeConstant(dt, buildupTarget > buildupEnv ? 0.18f : 0.45f));

  // 4. Quantized, tempo-rate-limited musical cues.
  const bool activeMusic = !audio.silent && influence > 0.01f;
  const bool hasSignal = audio.level > 0.05f || audio.bass > 0.07f || audio.mid > 0.08f;

  bool beatCue = false;
  bool downbeatCue = false;
  bool backbeatCue = false;
  bool snareCue = false;
  bool tomCue = false;
  bool glintCue = false;
  bool dropCue = false;

  if (activeMusic) {
    if (choreographed) {
      // Strictly 1x per locked musical beat (no mid-beat double triggers).
      if ((audio.hits & AudioHitBeatClock) && hasSignal && sinceBeat >= beatPeriod * 0.55f) {
        beatCue = true;
      }
      downbeatCue = (audio.hits & AudioHitDownbeat) != 0 && hasSignal;
    } else {
      // Direct audio-reactive mode (or unlocked tempo): onset-driven with sensible spacing.
      const float directGap = params.directMode ? 0.15f : clampf(0.38f - 0.18f * influence, 0.18f, 0.40f);
      if ((audio.hits & (AudioHitBeat | AudioHitKick | AudioHitBassSpike | AudioHitBeatClock)) &&
          sinceBeat >= directGap) {
        beatCue = true;
      }
      downbeatCue = (audio.hits & AudioHitDownbeat) != 0 && hasSignal;
    }

    // Backbeat cue (Beats 2 & 4 accent): separated cleanly from Beat 1/3 primary sweeps.
    const float backbeatMinGap = choreographed ? (beatPeriod * 0.72f) : 0.24f;
    const bool isBackbeatSlot = (audio.beatNumber == 2 || audio.beatNumber == 4);
    const bool rawBackbeat = (audio.hits & AudioHitBackbeat) != 0;
    const bool slotBackbeat = choreographed && beatCue && isBackbeatSlot &&
                              (audio.mid > 0.22f || (audio.hits & AudioHitSnare) != 0);
    if ((rawBackbeat || slotBackbeat) && sinceBackbeat >= backbeatMinGap) {
      backbeatCue = true;
    }

    // Snare burst cue: ignore noisy MidSpike in choreographed mode; rate-limit to tempo.
    const float snareMinGap = choreographed ? fmaxf(0.28f, beatPeriod * 0.75f) : 0.16f;
    const bool rawSnare = choreographed
        ? ((audio.hits & (AudioHitSnare | AudioHitBackbeat)) != 0)
        : ((audio.hits & (AudioHitSnare | AudioHitMidSpike)) != 0);
    // In calm passages, only let genuinely strong snares fire bursts.
    const bool snarePassesCalm = !choreographed || sectionEnergy >= 0.28f || audio.mid > 0.55f;
    if (rawSnare && snarePassesCalm && sinceSnare >= snareMinGap) {
      snareCue = true;
    }

    // Tom mid-tree ripple: deliberate spacing.
    const float tomMinGap = choreographed ? fmaxf(0.26f, beatPeriod * 0.65f) : 0.18f;
    if ((audio.hits & AudioHitTom) && sinceTom >= tomMinGap) {
      tomCue = true;
    }

    // Unified Hi-Hat + Bell/Transient glint cue: prevents dual white sparkle clutter/flicker.
    const float glintMinGap = choreographed ? fmaxf(0.20f, beatPeriod * 0.45f) : 0.11f;
    const bool rawGlint = choreographed
        ? ((audio.hits & (AudioHitHiHat | AudioHitTransient)) != 0 &&
           (audio.treble > 0.18f || audio.transientStrength > 0.30f))
        : ((audio.hits & (AudioHitHiHat | AudioHitTrebSpike | AudioHitTransient)) != 0);
    if (rawGlint && sinceGlint >= glintMinGap) {
      glintCue = true;
    }

    // Drop climax cue (from DropDetector OR a strong buildup actually releasing on Beat 1).
    const bool buildupReleased = prevBuildupEnv > 0.42f &&
                                 buildupTarget <= 0.35f &&
                                 (prevBuildupEnv - buildupTarget) >= 0.25f;
    const bool rawDrop = (audio.hits & AudioHitDrop) != 0 ||
                         (downbeatCue && buildupReleased);
    if (rawDrop && sinceDrop >= 2.2f) {
      dropCue = true;
    }
  }

  // 5. Update deliberate, tempo-scaled envelopes (no rapid flickering!).
  //    Slower decay control -> longer, smoother theatrical tails; higher -> crisper club hits.
  const float tailMul = 1.45f - 0.75f * decayCtrl;  // 0.70 .. 1.45

  if (beatCue) {
    sinceBeat = 0.f;
    beatPulse = 1.f;
    // Deliberate palette nudge on beats (small on beats 2-4, bold on downbeats).
    const float step = choreographed ? (colorJump * 10.f) : (colorJump * 22.f);
    paletteTarget += step;
  } else {
    beatPulse *= Animation::decayFactor(dt, (2.2f / beatPeriod) / tailMul);
  }

  if (downbeatCue) {
    ++barCount;
    downbeatSweep = 1.f;
    strobeEnv = fmaxf(strobeEnv, 0.78f * (0.45f + 0.55f * sectionEnergy));
    paletteTarget += colorJump * (choreographed ? 42.f : 56.f);
    // Flip sweep direction gracefully every 2 bars (on musical half-phrases) rather than every bar.
    if (bpmSync > 0.25f && (barCount % 2u) == 0u) {
      spinDir = -spinDir;
    }
  } else {
    // Downbeat sweep glides deliberately across ~1.6 beats.
    downbeatSweep = fmaxf(0.f, downbeatSweep - dt / (beatPeriod * 1.6f));
  }

  if (backbeatCue) {
    sinceBackbeat = 0.f;
    backbeatEnv = 1.f;
  } else {
    backbeatEnv *= Animation::decayFactor(dt, (2.5f / beatPeriod) / tailMul);
  }

  if (snareCue) {
    sinceSnare = 0.f;
  }

  if (tomCue) {
    sinceTom = 0.f;
    tomEnv = 1.f;
  } else {
    tomEnv *= Animation::decayFactor(dt, (2.8f / beatPeriod) / tailMul);
  }

  if (glintCue) {
    sinceGlint = 0.f;
    const float boost = Animation::clamp01(0.55f + 0.45f * fmaxf(audio.transientStrength, audio.treble));
    glintEnv = fmaxf(glintEnv, boost);
  } else {
    // Smooth musical twinkle release (~0.35s) instead of harsh 40ms static flicker.
    glintEnv *= Animation::decayFactor(dt, (3.2f / beatPeriod) / tailMul);
  }

  if (dropCue) {
    sinceDrop = 0.f;
    dropFlash = 1.f;
    dropWave = 0.f;
    buildupEnv = 0.f;
    strobeEnv = 1.f;
    paletteTarget += 112.f;
    sectionEnergy = fmaxf(sectionEnergy, 0.85f);
  } else {
    dropFlash *= Animation::decayFactor(dt, 2.4f);
    if (dropWave < 2.f) dropWave += dt * (1.25f / fmaxf(0.5f, beatPeriod * 1.4f));
  }

  // Deliberate beat strobe punch (180ms-scale smooth release, not harsh 55ms flicker).
  strobeEnv *= Animation::decayFactor(dt, 6.0f);

  // Smooth palette motion (never jittered by instantaneous bass in choreographed mode).
  if (!choreographed) {
    paletteTarget += dt * (5.f + 16.f * audio.bass) * (0.25f + 0.75f * colorJump);
  } else {
    // Very gentle phrase drift so colors stay rich and cohesive within a bar.
    paletteTarget += dt * (2.5f * beatsPerSec) * (0.15f + 0.45f * colorJump);
  }
  const float palAlpha = Animation::smoothingTimeConstant(dt, choreographed ? 0.28f : 0.14f);
  palettePos += (paletteTarget - palettePos) * palAlpha;
  if (palettePos > 1024.f && paletteTarget > 1024.f) {
    palettePos -= 1024.f;
    paletteTarget -= 1024.f;
  }

  // 6. Musical section classification & contrast ducking.
  ShowSection section = SectionGroove;
  if (dropWave < 1.35f || dropFlash > 0.25f) {
    section = SectionDrop;
  } else if (buildupEnv > 0.28f) {
    section = SectionBuildup;
  } else if (sectionEnergy < 0.34f) {
    section = SectionCalm;
  } else if (sectionEnergy > 0.66f) {
    section = SectionPeak;
  }

  // Duck competing base layers during a buildup so the rising buildup helix steals focus,
  // then release to 100% on the drop.
  const float buildupDuck = section == SectionBuildup
      ? (1.f - 0.55f * Animation::clamp01((buildupEnv - 0.20f) / 0.70f))
      : 1.f;
  const float accentBudget = section == SectionCalm
      ? (0.28f + 0.45f * (sectionEnergy / 0.34f))
      : (section == SectionBuildup ? 0.50f : 1.f);

  // Quarter-note musical breathing shape locked to beatPhase.
  const float phaseShape = powf(1.f - beatPhase, 2.2f);
  const float beatBreath = choreographed
      ? fmaxf(beatPulse * 0.85f, phaseShape * (0.35f + 0.65f * sectionEnergy))
      : beatPulse;

  ChoreographyFrame out;
  out.bpmLocked = bpmLocked;
  out.choreographed = choreographed;
  out.section = section;
  out.beatPeriod = beatPeriod;
  out.beatsPerSec = beatsPerSec;
  out.beatPhase = beatPhase;
  out.measurePhase = measurePhase;
  out.phrasePhase = wrapUnit((float(barCount & 3u) + measurePhase) * 0.25f);
  out.orbitAngle = orbitAngle;
  out.spinDir = spinDir;
  out.barCount = barCount;
  out.beatCue = beatCue;
  out.downbeatCue = downbeatCue;
  out.backbeatCue = backbeatCue;
  out.snareCue = snareCue;
  out.tomCue = tomCue;
  out.glintCue = glintCue;
  out.dropCue = dropCue;
  out.beatPulse = beatPulse;
  out.beatBreath = Animation::clamp01(beatBreath);
  out.downbeatSweep = downbeatSweep;
  out.backbeatEnv = backbeatEnv;
  out.tomEnv = tomEnv;
  out.glintEnv = glintEnv;
  out.strobeEnv = strobeEnv;
  out.buildupEnv = buildupEnv;
  out.dropFlash = dropFlash;
  out.dropWave = dropWave;
  out.sectionEnergy = sectionEnergy;
  out.baseDuck = buildupDuck;
  out.accentBudget = accentBudget;
  out.palettePos = fmodf(fmodf(palettePos, 256.f) + 256.f, 256.f);
  return out;
}
