#include "musicChoreography.h"
#include <cassert>
#include <cmath>

static float circleErr(float a, float b) {
  float d = std::fmod(a - b, 1.f);
  if (d < -0.5f) d += 1.f;
  if (d > 0.5f) d -= 1.f;
  return std::fabs(d);
}

int main() {
  MusicChoreographer choreo;
  ChoreographyParams params;
  params.speed = 1.0f;
  params.bpmSync = 0.90f;
  params.colorJump = 0.60f;
  params.influence = 0.90f;
  params.decayControl = 0.55f;
  params.directMode = false;

  // 1. Phase-locking at 120 BPM with wildly changing bass & noisy raw onset spam.
  const float dt = 0.032f;
  const float bpm = 120.f;
  const float beatPeriod = 60.f / bpm;  // 0.5s
  int beatCues = 0;
  int snareCues = 0;
  int glintCues = 0;
  int downbeats = 0;
  float maxMeasureErr = 0.f;
  int prevBeatSlot = -1;

  for (int hop = 0; hop < 188; ++hop) {  // ~6.0 seconds = 12 beats = 3 bars
    const float t = hop * dt;
    const float beats = t / beatPeriod;
    const int beatSlot = int(std::floor(beats));
    const uint8_t beatNum = uint8_t((beatSlot % 4) + 1);
    const float beatPhase = beats - float(beatSlot);
    const float measurePhase = (float(beatSlot % 4) + beatPhase) * 0.25f;

    AudioFrame audio{};
    audio.silent = false;
    audio.bpm = bpm;
    audio.beatConfidence = 0.92f;
    audio.beatNumber = beatNum;
    audio.beatPhase = beatPhase;
    audio.measurePhase = measurePhase;
    // Wildly fluctuating bass must NOT warp phase when BPM-locked.
    audio.bass = (hop % 3 == 0) ? 0.95f : 0.12f;
    audio.mid = 0.45f;
    audio.treble = 0.50f;
    audio.level = 0.55f;
    audio.moodArousal = 0.55f;
    audio.transientStrength = 0.50f;

    // Spam raw onset hits on every single 32ms hop to verify tempo gating!
    audio.hits = AudioHitBeat | AudioHitKick | AudioHitBassSpike |
                 AudioHitSnare | AudioHitMidSpike |
                 AudioHitHiHat | AudioHitTrebSpike | AudioHitTransient;
    if (beatSlot != prevBeatSlot) {
      prevBeatSlot = beatSlot;
      audio.hits |= AudioHitBeatClock;
      if (beatNum == 1) audio.hits |= AudioHitDownbeat;
    }

    const ChoreographyFrame f = choreo.update(audio, dt, params);
    assert(f.bpmLocked && f.choreographed);
    if (f.beatCue) ++beatCues;
    if (f.snareCue) ++snareCues;
    if (f.glintCue) ++glintCues;
    if (f.downbeatCue) ++downbeats;
    if (hop > 30) {
      const float err = circleErr(f.measurePhase, measurePhase);
      if (err > maxMeasureErr) maxMeasureErr = err;
    }
  }
  // 6.0s at 120 BPM = 12 beats: choreographed mode must NOT fire 188 chaotic cues!
  assert(beatCues >= 11 && beatCues <= 13);
  assert(downbeats == 3);
  assert(snareCues <= 16);   // Rate-limited to >= 0.75 * beatPeriod (never 188/6s!)
  assert(glintCues <= 27);   // Rate-limited to >= 0.45 * beatPeriod (never 188/6s!)
  assert(maxMeasureErr < 0.04f);

  // 2. Direct Reactive mode (low BPM Sync) responds directly to raw onset hits.
  choreo.reset();
  params.bpmSync = 0.15f;
  int directBeats = 0;
  for (int hop = 0; hop < 100; ++hop) {  // 3.2s
    AudioFrame audio{};
    audio.silent = false;
    audio.bpm = 120.f;
    audio.beatConfidence = 0.90f;
    audio.level = 0.6f;
    audio.bass = 0.7f;
    audio.hits = AudioHitBeat | AudioHitKick;  // Raw onset only (no BeatClock)
    const ChoreographyFrame f = choreo.update(audio, dt, params);
    assert(!f.choreographed);
    if (f.beatCue) ++directBeats;
  }
  assert(directBeats >= 8);

  // 3. Section contrast: Calm -> Buildup (ducks base) -> Drop (releases & expands shell).
  choreo.reset();
  params.bpmSync = 0.90f;
  ChoreographyFrame last{};
  for (int hop = 0; hop < 90; ++hop) {
    AudioFrame audio{};
    audio.silent = false;
    audio.bpm = 100.f;
    audio.beatConfidence = 0.85f;
    audio.level = 0.15f;
    audio.moodArousal = 0.15f;
    last = choreo.update(audio, dt, params);
  }
  assert(last.section == SectionCalm);
  assert(last.accentBudget < 0.65f);

  // Ramp into a strong buildup -> baseDuck pulls back below 0.70.
  for (int hop = 0; hop < 40; ++hop) {
    AudioFrame audio{};
    audio.silent = false;
    audio.bpm = 124.f;
    audio.beatConfidence = 0.90f;
    audio.level = 0.65f;
    audio.moodArousal = 0.70f;
    audio.buildupProgress = 0.85f;
    last = choreo.update(audio, dt, params);
  }
  assert(last.section == SectionBuildup);
  assert(last.baseDuck < 0.70f);

  // Sustained multi-bar buildup across downbeats must NOT fire a premature drop!
  for (int bar = 0; bar < 2; ++bar) {
    AudioFrame audio{};
    audio.silent = false;
    audio.bpm = 124.f;
    audio.beatConfidence = 0.90f;
    audio.level = 0.75f;
    audio.moodArousal = 0.78f;
    audio.buildupProgress = 0.85f;
    audio.hits = AudioHitDownbeat | AudioHitBeatClock;
    last = choreo.update(audio, dt, params);
    assert(!last.dropCue);
    assert(last.section == SectionBuildup);
    assert(last.baseDuck < 0.70f);
    for (int hop = 0; hop < 60; ++hop) {
      audio.hits = 0;
      last = choreo.update(audio, dt, params);
    }
  }

  // Downbeat when buildup actually releases triggers Drop climax -> full base release & expanding drop wave.
  {
    AudioFrame audio{};
    audio.silent = false;
    audio.bpm = 124.f;
    audio.beatConfidence = 0.90f;
    audio.level = 0.90f;
    audio.moodArousal = 0.90f;
    audio.buildupProgress = 0.0f;
    audio.hits = AudioHitDownbeat | AudioHitBeatClock;
    last = choreo.update(audio, dt, params);
    assert(last.dropCue && last.section == SectionDrop && last.baseDuck >= 0.99f);
    assert(last.dropWave < 0.05f);
    assert(last.buildupEnv < 0.01f);
  }

  // 4. Spin direction flips cleanly on 2-bar boundaries (never mid-bar).
  choreo.reset();
  const float startDir = 1.f;
  float dirAfterBar1 = startDir;
  float dirAfterBar2 = startDir;
  for (int bar = 1; bar <= 2; ++bar) {
    AudioFrame audio{};
    audio.silent = false;
    audio.bpm = 120.f;
    audio.beatConfidence = 0.90f;
    audio.level = 0.6f;
    audio.hits = AudioHitDownbeat | AudioHitBeatClock;
    const ChoreographyFrame f = choreo.update(audio, dt, params);
    if (bar == 1) dirAfterBar1 = f.spinDir;
    if (bar == 2) dirAfterBar2 = f.spinDir;
  }
  assert(dirAfterBar1 == startDir);
  assert(dirAfterBar2 == -startDir);
}
