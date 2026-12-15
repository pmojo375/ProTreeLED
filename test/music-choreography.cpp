#include "musicChoreography.h"
#include <cassert>
#include <cmath>

static float circleErr(float a, float b) {
  float d = std::fmod(a - b, 1.f);
  if (d < -0.5f) d += 1.f;
  if (d > 0.5f) d -= 1.f;
  return std::fabs(d);
}

// Run both the tempo tracker and the show, including the overlapping half
// window used on the device. Offset the start by eighth notes, not whole bars.
static void checkRhythm(int offset, bool steady, float sync) {
  AudioFrameTracker tracker;
  MusicChoreographer show;
  AudioFrame audio{};
  audio.silent = false;
  audio.level = 0.65f;
  audio.moodArousal = 0.6f;
  ChoreographyParams params{};
  params.speed = 1.275f;
  params.bpmSync = sync;
  params.influence = 0.85f;
  params.leadSeconds = 0.05f;
  int cues = 0, downbeats = 0;
  for (int ms = 0; ms < 24000; ms += 32) {
    const int time = 2000 + ms + offset;
    const bool kick = !steady && time % 500 < 32;
    auto pulse = [steady](int t) {
      return steady ? 0.f : std::exp(-(t % 500) / 65.f) * (t % 2000 < 500 ? 1.f : 0.7f);
    };
    float bands[FFT_BANDS], half[FFT_BANDS];
    for (int i = 0; i < FFT_BANDS; ++i) {
      const float scale = i < 4 ? 180.f : 65.f;
      bands[i] = 6.f + scale * pulse(time);
      half[i] = 6.f + scale * pulse(time - 16);
    }
    audio.bass = 0.2f + 0.7f * pulse(time);
    const auto clock = tracker.updateTempo(audio, kick, false, 0.032f, bands, half);
    audio.hits = (kick ? AudioHitKick : 0) | (clock.beatTick ? AudioHitBeatClock : 0) |
                 (clock.downbeatTick ? AudioHitDownbeat : 0);
    const auto c = show.update(audio, 0.032f, params);
    if (steady) {
      assert(!clock.beatTick && !c.beatCue && !c.downbeatCue);
      continue;
    }
    if (kick) assert(c.kickPulse > 0.5f);
    if (ms < 4000) assert(c.beatCue == kick);
    if (ms < 16000) continue;
    assert(c.choreographed);
    if (c.beatCue) {
      ++cues;
      assert(std::abs((time + 250) % 500 - 250) <= 64);
    }
    if (c.downbeatCue) {
      ++downbeats;
      assert(c.beatNumber == 1 && c.beatCue);
      assert(std::abs((time + 1000) % 2000 - 1000) <= 64);
    }
  }
  if (!steady) assert(cues == 16 && downbeats == 4);
}

static void checkPrediction() {
  MusicChoreographer show;
  ChoreographyParams params{};
  params.bpmSync = params.influence = 1.f;
  params.leadSeconds = 0.05f;
  AudioFrame audio{};
  audio.clockActive = audio.barAligned = true;
  audio.silent = false;
  audio.bpm = 120.f;
  audio.beatNumber = 4;
  audio.nextBeat = 1;
  audio.beatPhase = 0.88f;
  assert(!show.update(audio, 0.02f, params).beatCue);
  audio.beatPhase = 0.92f;
  auto cue = show.update(audio, 0.02f, params);
  assert(cue.beatCue && cue.downbeatCue && cue.beatNumber == 1);
  assert(!show.update(audio, 0.02f, params).beatCue); // repeated snapshot
  audio.beatPhase = 0.f;
  audio.beatNumber = 1;
  audio.nextBeat = 2;
  audio.hits = AudioHitDownbeat | AudioHitBeatClock | AudioHitKick;
  cue = show.update(audio, 0.02f, params);
  assert(!cue.beatCue && !cue.downbeatCue && cue.kickPulse > 0.6f);
  audio.hits = 0;
  for (int i = 0; i < 10; ++i) cue = show.update(audio, 0.032f, params);
  assert(cue.kickPulse < 0.03f);
  audio.silent = true;
  audio.silenceSeconds = 0.064f;
  audio.hits = AudioHitBeatClock;
  cue = show.update(audio, 0.032f, params);
  assert(cue.beatCue && cue.showLevel == 1.f); // short gate closure
  audio.clockActive = false;
  audio.silenceSeconds = 0.55f;
  cue = show.update(audio, 0.032f, params);
  assert(!cue.beatCue && cue.showLevel == 0.f);
  audio.silent = false;
  audio.silenceSeconds = 0.f;
  audio.clockActive = true;
  params.bpmSync = 0.2f;
  show.reset();
  assert(!show.update(audio, 0.032f, params).beatCue); // Direct ignores grid
}

int main() {
  checkRhythm(0, true, 0.85f);
  checkRhythm(0, true, 0.20f);
  for (int offset = 0; offset < 2000; offset += 250) checkRhythm(offset, false, 0.85f);
  checkPrediction();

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
    audio.clockActive = true;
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
    audio.clockActive = true;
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
    audio.clockActive = true;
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
    audio.clockActive = true;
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
    audio.clockActive = true;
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
    audio.clockActive = true;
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
    audio.clockActive = true;
    audio.beatConfidence = 0.90f;
    audio.level = 0.6f;
    audio.hits = AudioHitDownbeat | AudioHitBeatClock;
    const ChoreographyFrame f = choreo.update(audio, dt, params);
    audio.hits = 0;
    for (int i = 0; i < 60; ++i) choreo.update(audio, dt, params);
    if (bar == 1) dirAfterBar1 = f.spinDir;
    if (bar == 2) dirAfterBar2 = f.spinDir;
  }
  assert(dirAfterBar1 == startDir);
  assert(dirAfterBar2 == -startDir);
}
