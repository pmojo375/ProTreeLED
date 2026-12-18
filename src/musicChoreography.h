#pragma once
#include <stdint.h>
#include "audioAnalysis.h"

enum ShowSection : uint8_t {
  SectionCalm = 0,
  SectionGroove = 1,
  SectionBuildup = 2,
  SectionPeak = 3,
  SectionDrop = 4,
};

struct ChoreographyParams {
  float speed;           // 0.5..2.5 free-run speed multiplier
  float bpmSync;         // 0..1 (0 = direct audio-reactive, 1 = strict tempo/phase-locked show)
  float colorJump;       // 0..1 palette step boldness on beats/bars
  float influence;       // 0..1 (0 = ambient, 1 = full music dynamics)
  float decayControl;    // 0..1 (higher = tighter decay, lower = longer deliberate trails)
  float leadSeconds = 0.f;  // Advance trusted visual cues only
  bool useSpectralRise = false;  // Reactor fallback when there is no trusted grid
  bool directMode;       // True for Mode 35 Audio Playground (always prefers direct hits)
};

struct ChoreographyFrame {
  bool bpmLocked;        // True when tempo engine has a valid locked tempo
  bool choreographed;    // True when running in beat/measure-locked choreography mode
  ShowSection section;   // Current musical section (Calm, Groove, Buildup, Peak, Drop)

  float beatPeriod;      // Seconds per beat (e.g. 0.50s at 120 BPM)
  float beatsPerSec;     // Active beats per second
  float beatPhase;       // 0..1 phase within current beat (phase-locked when choreographed)
  float measurePhase;    // 0..1 phase across 4-beat bar (phase-locked when choreographed)
  float phrasePhase;     // 0..1 phase across 4-bar musical phrase
  float orbitAngle;      // 0..2*PI primary spatial sweep angle (never bass-warped when locked)
  float spinDir;         // +1 or -1 (reverses cleanly on 2-bar/4-bar boundaries)
  uint32_t barCount;     // Monotonic measure counter

  // Clean, tempo-gated musical cues (true for 1 render frame when triggered)
  uint8_t beatNumber;    // Visual slot, including prediction
  bool barCue;           // Four-beat boundary for pacing, even with ambiguous accents
  float kickPulse;       // Fast bottom punch, independent of the tempo grid
  bool beatCue;          // Primary musical beat (locked BeatClock when choreographed)
  bool downbeatCue;      // Measure Beat 1 cue
  bool backbeatCue;      // Beats 2 & 4 accent cue
  bool snareCue;         // Deliberate snare burst cue (rate-limited by tempo)
  bool tomCue;           // Mid-tree tom ripple cue (rate-limited by tempo)
  bool glintCue;         // Unified hi-hat / bell / piano sparkle cue (rate-limited)
  bool dropCue;          // Explosive drop climax cue

  // Smooth envelopes & section contrast directors
  float beatPulse;       // 0..1 crisp beat envelope
  float beatBreath;      // 0..1 smooth tempo-shaped quarter-note breathing curve
  float downbeatSweep;   // 0..1 bar-1 vertical/architectural sweep progress (decays over ~1.5 beats)
  float backbeatEnv;     // 0..1 beats 2 & 4 crown accent envelope
  float tomEnv;          // 0..1 tom ripple envelope
  float glintEnv;        // 0..1 unified smooth twinkle envelope (no harsh static flicker)
  float strobeEnv;       // 0..1 deliberate downbeat/drop punch (never raw jitter)
  float buildupEnv;      // 0..1 smoothed buildup tension
  float dropFlash;       // 0..1 drop climax bloom
  float dropWave;        // 0..2.0 expanding 3D drop shell radius
  float sectionEnergy;   // 0..1 slow musical energy (separates calm verses from loud choruses)
  float showLevel;        // Fade to black after a sustained pause, before idle
  float baseDuck;        // 0.38..1.0 ducks competing base layers during buildups
  float accentBudget;    // 0.25..1.0 restrains secondary accents in calm passages
  float palettePos;      // 0..256 smoothly interpolated palette base
};

// Portable tempo-locked choreography brain (pure C++11, host-testable).
class MusicChoreographer {
 public:
  MusicChoreographer();
  void reset();
  ChoreographyFrame update(const AudioFrame& audio, float dtSeconds,
                           const ChoreographyParams& params);

 private:
  float beatPhase;
  float measurePhase;
  float orbitAngle;
  float spinDir;
  uint32_t barCount;

  bool predicted;
  uint8_t directSlot;
  float kickPulse;
  float sinceKick;
  float sinceBeat;
  float sinceSnare;
  float sinceBackbeat;
  float sinceTom;
  float sinceGlint;
  float sinceDrop;

  float beatPulse;
  float downbeatSweep;
  float backbeatEnv;
  float tomEnv;
  float glintEnv;
  float strobeEnv;
  float buildupEnv;
  float dropFlash;
  float dropWave;
  float sectionEnergy;
  float paletteTarget;
  float palettePos;
  bool phaseInitialized;
};
