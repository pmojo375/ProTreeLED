// Host regression test. Compile with src/audioAnalysis.cpp.
#include "audioAnalysis.h"
#include <algorithm>
#include <cassert>
#include <cmath>

static int32_t samples[SAMPLES];
static int16_t pcm[SAMPLES];

int main() {
  // DC offset removal, headroom scaling, and int16 clamping.
  const int32_t biased[] = {10000 * 256, 11500 * 256, 10000 * 256, 8500 * 256};
  auto prep = prepareDetectorSamples(biased, pcm, 4, 0.f, 1500.f);
  assert(!prep.silent);
  assert(std::abs(prep.rms - 1060.66f) < 1.f);
  assert(pcm[0] == 0 && pcm[1] == 4096 && pcm[2] == 0 && pcm[3] == -4096);

  prep = prepareDetectorSamples(biased, pcm, 4, 0.f, 1.f);
  assert(!prep.silent && pcm[1] == 32767 && pcm[3] == -32768);

  // Constant DC signal or below-floor signal gates cleanly to silence.
  std::fill_n(samples, SAMPLES, 12000 * 256);
  prep = prepareDetectorSamples(samples, pcm, SAMPLES, 80.f, 1500.f);
  assert(prep.silent && prep.rms == 0.f);
  for (int16_t s : pcm) assert(s == 0);

  for (int i = 0; i < SAMPLES; ++i) {
    double wave = std::sin(6.283185307179586 * 4 * i / SAMPLES);
    samples[i] = int32_t(12000 + 50 * wave) * 256;
  }
  prep = prepareDetectorSamples(samples, pcm, SAMPLES, 80.f, 1500.f);
  assert(prep.silent && prep.rms > 30.f && prep.rms < 40.f);
  for (int16_t s : pcm) assert(s == 0);

  // Above-floor tone passes smoothly with noise-floor attenuation and headroom.
  for (int i = 0; i < SAMPLES; ++i) {
    double wave = std::sin(6.283185307179586 * 8 * i / SAMPLES);
    samples[i] = int32_t(12000 + 2000 * wave) * 256;
  }
  prep = prepareDetectorSamples(samples, pcm, SAMPLES, 80.f, 1500.f);
  assert(!prep.silent && std::abs(prep.rms - 1414.2f) < 2.f);
  int16_t maxAbs = 0;
  for (int16_t s : pcm) maxAbs = std::max<int16_t>(maxAbs, std::abs(s));
  assert(maxAbs > 4500 && maxAbs < 6000);

  // Envelope smoothing and gravity-falling peak holds.
  AudioFrame frame{};
  AudioFrameTracker tracker;
  for (int b = 0; b < FFT_BANDS; ++b) frame.bands[b] = b == 2 ? 0.9f : 0.2f;
  for (int n = 0; n < 10; ++n) {
    tracker.update(frame, 1400.f, 0.85f, false, 0.7f, 0.016f);
  }
  assert(frame.smoothRms > 1000.f);
  assert(frame.level > 0.75f && frame.peakLevel >= frame.level);
  assert(frame.bandPeaks[2] > 0.89f);

  // During silence, level decays while peak holds briefly then falls smoothly.
  for (int b = 0; b < FFT_BANDS; ++b) frame.bands[b] = 0.f;
  const float peakBefore = frame.peakLevel;
  tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.05f);
  assert(frame.peakLevel == peakBefore);  // Still within hold window.
  for (int n = 0; n < 160; ++n) {
    tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.016f);
  }
  assert(frame.level < 0.02f && frame.peakLevel < 0.05f && frame.bandPeaks[2] < 0.05f);

  // Idle decay keeps raw RMS updated while clearing visual envelopes.
  frame.level = 0.8f;
  frame.bands[0] = 0.7f;
  for (int n = 0; n < 80; ++n) tracker.decayIdle(frame, 250.f, 0.016f);
  assert(frame.rms == 250.f && frame.level < 0.01f && frame.bands[0] < 0.01f);

  // Double-time and half-time BPM harmonics fold into [60, 160] BPM.
  assert(std::abs(normalizeTempoBpm(200.f) - 100.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(176.f) - 88.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(120.f) - 120.f) < 0.01f);
  assert(std::abs(normalizeTempoBpm(45.f) - 90.f) < 0.01f);
  assert(normalizeTempoBpm(0.f) == 0.f);

  // Raw-FFT SuperFlux + 8.2s Hybrid Fourier-Autocorrelation Tempogram + monotonic PLL
  // locks within +/-1.5 BPM across diverse genres (Hip-Hop, Acoustic Ballad, 3/4 Waltz,
  // Rock with 1-bar fill, EDM with breakdown, Fast Rock) while advancing 1->2->3->4->1.
  struct GenreCase {
    float bpm;
    int meter;
    bool acousticMid;
    float subAmp;
    bool midFill;
    float phaseOff;
  };
  const GenreCase genres[] = {
      {68.f, 4, false, 0.30f, false, 0.00f},   // Slow Hip-Hop / R&B
      {74.f, 4, true, 0.35f, false, 0.00f},    // Acoustic Ballad (no sub-bass + vibrato)
      {90.f, 3, true, 0.20f, false, 0.00f},    // 3/4 Waltz
      {108.f, 4, false, 0.35f, true, 0.26f},   // Rock + 1-bar fill, started out of phase
      {128.f, 4, false, 0.25f, true, 0.00f},   // EDM + breakdown
      {148.f, 4, false, 0.25f, false, 0.00f},  // Fast Rock / Pop
  };
  const float dt = 0.032f;  // 512 samples @ 16 kHz
  for (const auto& c : genres) {
    tracker.reset();
    AudioFrame song{};
    const float period = 60.f / c.bpm;
    uint8_t prevBeat = 1;
    int beatTransitions = 0;
    int downbeats = 0;
    int alignedKicks = 0;
    int lateKicks = 0;
    for (int hop = 0; hop < 460; ++hop) {
      const float t = hop * dt + c.phaseOff;
      const float beatPos = std::fmod(t, period) / period;
      const int beatIdx = int(std::floor(t / period)) % c.meter;
      const bool inBreak = c.midFill && (hop >= 280 && hop < 330);
      const float beatPulse = inBreak ? (0.25f + 0.15f * std::sin(t * 25.f))
                                      : (beatPos < 0.12f ? 1.f : std::exp(-beatPos * 10.f));
      const float eighthPos = std::fmod(t + period * 0.5f, period) / period;
      const float eighthPulse = inBreak ? 0.2f : (eighthPos < 0.09f ? c.subAmp : 0.f);
      const float accent = beatIdx == 0 ? 1.0f : (c.meter == 3 ? 0.60f : 0.78f);

      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        if (c.acousticMid) {
          const float vib = 0.12f * (1.f + std::sin(t * 36.f + b));
          if (b < 3) raw[b] = 5.f;
          else if (b < 11) raw[b] = 5.f + 120.f * (beatPulse * accent + eighthPulse * 0.45f) + 15.f * vib;
          else raw[b] = 5.f + 80.f * eighthPulse + 10.f * vib;
        } else {
          if (b < 4) raw[b] = 8.f + 180.f * beatPulse * accent;
          else if (b < 10) raw[b] = 6.f + 110.f * (beatPulse * 0.65f + eighthPulse * 0.40f);
          else raw[b] = 4.f + 90.f * eighthPulse;
        }
        // Heavily smoothed visual bands confirm SuperFlux ignores visual decay.
        song.bands[b] = song.bands[b] * 0.92f + std::min(1.f, raw[b] / 180.f) * 0.08f;
      }
      song.bass = song.bands[1];
      const bool kickHit = !inBreak && !c.acousticMid && beatPos < 0.06f;
      const TempoUpdateResult res = tracker.updateTempo(song, kickHit, false, dt, raw);
      if (res.beatTick) {
        ++beatTransitions;
        assert(song.beatNumber == uint8_t((prevBeat % 4) + 1));
        prevBeat = song.beatNumber;
      }
      if (res.downbeatTick) {
        assert(song.beatNumber == 1);
        ++downbeats;
      }
      if (hop > 350 && !inBreak && beatPos < 0.06f) {
        ++lateKicks;
        const float err = song.beatPhase >= 0.5f ? (1.f - song.beatPhase) : song.beatPhase;
        if (err < 0.20f) ++alignedKicks;
      }
      assert(song.beatNumber >= 1 && song.beatNumber <= 4);
      assert(song.beatPhase >= 0.f && song.beatPhase < 1.f);
    }
    assert(beatTransitions >= 14);
    assert(downbeats >= 3);
    assert(lateKicks > 0 && alignedKicks * 2 >= lateKicks);
    assert(song.beatConfidence > 0.50f);
    assert(std::abs(song.bpm - c.bpm) < 1.5f);
  }

  // Zero-silence song change (132 BPM -> 84 BPM) smoothly overtakes belief hysteresis.
  tracker.reset();
  AudioFrame trans{};
  for (int hop = 0; hop < 700; ++hop) {
    const float target = hop < 300 ? 132.f : 84.f;
    const float period = 60.f / target;
    const float t = hop * dt;
    const float beatPos = std::fmod(t, period) / period;
    const float pulse = beatPos < 0.12f ? 1.f : std::exp(-beatPos * 10.f);
    float raw[FFT_BANDS];
    for (int b = 0; b < FFT_BANDS; ++b) {
      raw[b] = b < 6 ? 6.f + 160.f * pulse : 5.f + 40.f * pulse;
      trans.bands[b] = std::min(1.f, raw[b] / 160.f);
    }
    trans.bass = trans.bands[1];
    tracker.updateTempo(trans, beatPos < 0.06f, false, dt, raw);
    if (hop == 299) assert(std::abs(trans.bpm - 132.f) < 2.0f);
  }
  assert(std::abs(trans.bpm - 84.f) < 2.0f);

  // Manual Tap Tempo (natural 1->2->3->4->1 progression across intervening hops, immediate pulse,
  // PLL immunity when locked), 1/2x, 2x, and Lock / Auto behavior.
  tracker.reset();
  AudioFrame tapped{};
  uint32_t tapMs = 1000;
  tracker.tapTempo(tapMs);
  TempoUpdateResult tr = tracker.updateTempo(tapped, false, false, dt);
  assert(tr.beatTick && tr.downbeatTick && tapped.beatNumber == 1);

  // Reproduces Codex PR #33 review finding: run 50 intervening 10 ms updates (500 ms total)
  // and also slightly late 515 ms intervals so clockBeat already wraps via updateTempo()
  // before tapTempo() fires; beat sequence must stay strictly 1 -> 2 -> 3 -> 4 -> 1.
  const int tapGapsMs[4] = {500, 500, 515, 490};
  const uint8_t expectedTapBeats[4] = {2, 3, 4, 1};
  for (int ti = 0; ti < 4; ++ti) {
    const int stepMs = 10;
    for (int elapsed = stepMs; elapsed <= tapGapsMs[ti]; elapsed += stepMs) {
      tracker.updateTempo(tapped, false, false, 0.010f);
    }
    tapMs += uint32_t(tapGapsMs[ti]);
    tracker.tapTempo(tapMs);
    tr = tracker.updateTempo(tapped, false, false, 0.010f);
    assert(tr.beatTick);
    assert(tapped.tempoLocked);
    assert(tapped.beatNumber == expectedTapBeats[ti]);
    assert(tr.downbeatTick == (expectedTapBeats[ti] == 1));
  }
  assert(std::abs(tapped.bpm - 119.7f) < 1.2f);

  // Also test standard 476 ms (~126 BPM) taps with 15 intervening 32 ms hops.
  tracker.reset();
  tapped = AudioFrame{};
  tracker.tapTempo(1000);
  tr = tracker.updateTempo(tapped, false, false, dt);
  assert(tr.beatTick && tr.downbeatTick && tapped.beatNumber == 1);
  for (int ti = 0; ti < 4; ++ti) {
    for (int hop = 0; hop < 15; ++hop) tracker.updateTempo(tapped, false, false, dt);
    tracker.tapTempo(uint32_t(1000 + (ti + 1) * 476));
    tr = tracker.updateTempo(tapped, false, false, dt);
    assert(tr.beatTick && tapped.beatNumber == uint8_t((ti + 1) % 4 + 1));
    assert(tr.downbeatTick == (tapped.beatNumber == 1));
  }
  assert(tapped.tempoLocked && std::abs(tapped.bpm - 126.05f) < 0.6f);

  // When manually locked, heavy off-beat syncopated audio onsets must NOT drag phase off the crystal clock.
  const float lockedBpm = tapped.bpm;
  const float lockedPeriod = 60.f / lockedBpm;
  float elapsedLocked = 0.f;
  for (int hop = 0; hop < 125; ++hop) {  // 4.0 seconds
    elapsedLocked += dt;
    const float expectedPhase = std::fmod(elapsedLocked + dt, lockedPeriod) / lockedPeriod;
    const bool offbeatSpike = std::fabs(expectedPhase - 0.5f) < 0.08f;
    float raw[FFT_BANDS];
    for (int b = 0; b < FFT_BANDS; ++b) raw[b] = offbeatSpike ? 220.f : 10.f;
    tapped.bass = offbeatSpike ? 0.95f : 0.10f;
    tracker.updateTempo(tapped, offbeatSpike, false, dt, raw);
  }
  const float expectedFinalPhase = std::fmod(elapsedLocked + dt, lockedPeriod) / lockedPeriod;
  float phaseDiff = std::fabs(tapped.beatPhase - expectedFinalPhase);
  if (phaseDiff > 0.5f) phaseDiff = 1.f - phaseDiff;
  assert(phaseDiff < 0.03f);

  // Single tap after >2.2s pause snaps Beat 1 without changing locked BPM.
  tracker.tapTempo(9000);
  tr = tracker.updateTempo(tapped, false, false, dt);
  assert(tr.beatTick && tr.downbeatTick && tapped.beatNumber == 1 &&
         std::abs(tapped.bpm - lockedBpm) < 0.1f);

  tracker.scaleTempo(0.5f);
  tracker.updateTempo(tapped, false, false, dt);
  assert(std::abs(tapped.bpm - lockedBpm * 0.5f) < 0.5f);
  tracker.scaleTempo(2.f);
  tracker.updateTempo(tapped, false, false, dt);
  assert(std::abs(tapped.bpm - lockedBpm) < 0.5f);
  tracker.setTempoLocked(false);
  tracker.updateTempo(tapped, false, false, dt);
  assert(!tapped.tempoLocked);

  // Dense four-on-the-floor EDM (Levels-style: 126 BPM kick + 2&4 claps + off-beat sidechain +
  // syncopated dotted-eighth synth riff + loud floor) locks accurately at 126 BPM with high confidence.
  {
    tracker.reset();
    AudioFrame edm{};
    const float bpm = 126.f;
    const float period = 60.f / bpm;
    for (int hop = 0; hop < 550; ++hop) {
      const float t = hop * dt;
      const float beatPos = std::fmod(t, period) / period;
      const int beatIdx = int(std::floor(t / period)) % 4;
      const float eighthPos = std::fmod(t + period * 0.5f, period) / period;
      const float sixteenthPos = std::fmod(t, period * 0.25f) / (period * 0.25f);
      const int step16 = int(std::floor(t / (period * 0.25f))) % 16;
      const float kick = beatPos < 0.14f ? 1.f : std::exp(-beatPos * 7.f);
      const float clap = (beatIdx == 1 || beatIdx == 3) ? (beatPos < 0.14f ? 1.f : std::exp(-beatPos * 9.f)) : 0.f;
      const float sidechain = 0.15f + 0.85f * std::pow(std::sin(3.1415926f * beatPos), 1.5f);
      const bool synthStep = (step16 == 0 || step16 == 3 || step16 == 6 ||
                              step16 == 8 || step16 == 11 || step16 == 14);
      const float synth = synthStep ? std::exp(-sixteenthPos * 4.f) : 0.f;
      const float hat = eighthPos < 0.10f ? 0.8f : 0.f;
      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        if (b < 4) raw[b] = 55.f + 120.f * kick + 70.f * sidechain;
        else if (b < 11) raw[b] = 55.f + 95.f * synth + 90.f * clap + 55.f * sidechain;
        else raw[b] = 35.f + 85.f * hat + 75.f * clap + 50.f * synth;
        edm.bands[b] = std::min(1.f, raw[b] / 220.f);
      }
      edm.bass = edm.bands[1];
      tracker.updateTempo(edm, beatPos < 0.08f, false, dt, raw);
    }
    assert(std::abs(edm.bpm - 126.f) < 1.5f);
    assert(edm.beatConfidence >= 0.75f);
  }

  // Real-world degraded room-mic EDM (1/f^1.5 pink spectral tilt, empty bin 1 matching
  // FastLED 16kHz/512 LOG_REBIN, small-speaker 0.15x bass roll-off, Rayleigh bin variance,
  // and heavy continuous background flux) still locks at 126 BPM with >= 65% confidence.
  {
    tracker.reset();
    AudioFrame roomEdm{};
    const float bpm = 126.f;
    const float period = 60.f / bpm;
    uint32_t rng = 0x9E3779B9u;
    auto rand01 = [&]() -> float {
      rng = rng * 1664525u + 1013904223u;
      return float(rng >> 8) / 16777216.f;
    };
    for (int hop = 0; hop < 650; ++hop) {
      const float t = hop * dt;
      const float beatPos = std::fmod(t, period) / period;
      const int beatIdx = int(std::floor(t / period)) % 4;
      const float sixteenthPos = std::fmod(t, period * 0.25f) / (period * 0.25f);
      const int step16 = int(std::floor(t / (period * 0.25f))) % 16;
      const float kick = beatPos < 0.14f ? 1.f : std::exp(-beatPos * 7.f);
      const float clap = (beatIdx == 1 || beatIdx == 3) ? std::exp(-beatPos * 10.f) : 0.f;
      const bool synthStep = (step16 == 0 || step16 == 3 || step16 == 6 ||
                              step16 == 8 || step16 == 11 || step16 == 14);
      const float synth = synthStep ? std::exp(-sixteenthPos * 3.5f) : 0.f;
      const float hat = (std::fmod(t + period * 0.5f, period) / period < 0.12f) ? 0.7f : 0.f;
      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        if (b == 1) {
          raw[b] = 0.f;
          roomEdm.bands[b] = 0.f;
          continue;
        }
        const float tilt = std::pow(1.f / (1.f + b * 0.65f), 1.5f);
        const float base = (35.f + 0.90f * 90.f * rand01()) * tilt;
        float sig = 0.f;
        if (b < 4) sig = 0.15f * 110.f * kick * tilt;
        else if (b < 11) sig = (75.f * synth + 65.f * clap + 45.f * kick) * tilt;
        else sig = (60.f * hat + 55.f * clap + 40.f * synth) * tilt;
        const float rayleigh = 0.55f + 0.90f * rand01();
        raw[b] = (base + sig) * rayleigh;
        roomEdm.bands[b] = std::min(1.f, raw[b] / 150.f);
      }
      roomEdm.bass = roomEdm.bands[0];
      tracker.updateTempo(roomEdm, false, false, dt, raw);
    }
    assert(std::abs(roomEdm.bpm - 126.f) < 1.5f);
    assert(roomEdm.beatConfidence >= 0.65f);
  }

  // Random unpitched noise (<15%) and random mid-band speech bursts (<30%) must NOT lock high.
  {
    tracker.reset();
    AudioFrame noise{};
    uint32_t rng = 0x12345678u;
    for (int hop = 0; hop < 420; ++hop) {
      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        rng = rng * 1664525u + 1013904223u;
        raw[b] = 20.f + float((rng >> 16) & 0xFFu) * 0.6f;
        noise.bands[b] = raw[b] / 255.f;
      }
      noise.bass = noise.bands[1];
      tracker.updateTempo(noise, false, false, dt, raw);
    }
    assert(noise.beatConfidence < 0.15f);

    tracker.reset();
    AudioFrame speech{};
    float maxSpeechConf = 0.f;
    for (int hop = 0; hop < 550; ++hop) {
      rng = rng * 1664525u + 1013904223u;
      const float u0 = float(rng >> 8) / 16777216.f;
      const float burst = u0 < 0.18f ? (0.5f + u0) : 0.f;
      float raw[FFT_BANDS];
      for (int b = 0; b < FFT_BANDS; ++b) {
        rng = rng * 1664525u + 1013904223u;
        const float u = float(rng >> 8) / 16777216.f;
        const float tilt = 1.f / (1.f + b * 0.65f);
        const float base = (35.f + 36.f * u) * tilt;
        const float sig = (b >= 4 && b < 11) ? (90.f * burst * tilt) : 0.f;
        raw[b] = (base + sig) * (0.55f + 0.90f * u);
        speech.bands[b] = std::min(1.f, raw[b] / 150.f);
      }
      speech.bass = speech.bands[0];
      tracker.updateTempo(speech, false, false, dt, raw);
      if (hop > 200 && speech.beatConfidence > maxSpeechConf) {
        maxSpeechConf = speech.beatConfidence;
      }
    }
    assert(maxSpeechConf < 0.30f);
  }

  // AudioAutoGain: quiet room -> loud EDM (clipping guard) -> quiet breakdown -> steady fan -> quiet again,
  // plus booting into loud music with a stale high manualFloor & kick transient dynamics preservation.
  {
    const RawAudioStats rs = measureRawAudioStats(biased, 4);
    assert(std::abs(rs.rms - 1060.66f) < 1.f && std::abs(rs.peakAbs - 1500.f) < 1.f);

    // Booting directly into 4000 RMS music with stale manualFloor = 800 still caps floorEst <= 120
    // so music is not silenced, and kick peaks (5x RMS) don't spike reference unnecessarily while
    // true clipping peaks (12x RMS) are clamped safely below int16 max (32767).
    {
      AudioAutoGain bootAg;
      AutoGainResult r0 = bootAg.update(4000.f, 8000.f, dt, true, 800.f, 1500.f);
      assert(!r0.silent && r0.floor < 220.f);

      AudioAutoGain kickAg;
      for (int i = 0; i < 60; ++i) kickAg.update(1000.f, 2000.f, dt, true, 80.f, 1500.f);
      const AutoGainResult baseRes = kickAg.update(1000.f, 2000.f, dt, true, 80.f, 1500.f);
      const AutoGainResult kickRes = kickAg.update(1000.f, 5000.f, dt, true, 80.f, 1500.f);
      assert(std::abs(kickRes.reference - baseRes.reference) < 20.f);  // 5x kick peak preserved!
      const AutoGainResult clipRes = kickAg.update(1000.f, 12000.f, dt, true, 80.f, 1500.f);
      assert(clipRes.reference > baseRes.reference);
      assert(12000.f * (4096.f / clipRes.reference) < 32767.f);
    }

    AudioAutoGain ag;
    AutoGainResult st{};
    // 1. Quiet room (~45 RMS) -> gates silent.
    for (int i = 0; i < 60; ++i) st = ag.update(45.f, 70.f, dt, true, 80.f, 1500.f);
    assert(st.silent && st.floor > 65.f && st.floor < 100.f);

    // 2. Sudden loud EDM (4500 RMS, 16000 peak, modulated 2200..6500) -> opens immediately, prevents clipping,
    //    and does NOT let noise floor creep up during rhythmic music.
    for (int i = 0; i < 300; ++i) {
      const bool beat = (i % 15) < 4;
      const float r = beat ? 6200.f : 2200.f;
      const float p = beat ? 16500.f : 5000.f;
      st = ag.update(r, p, dt, true, 80.f, 1500.f);
      assert(!st.silent);
      assert(p * (4096.f / st.reference) <= 31500.f);  // Clamped safely below int16 max (32767)!
    }
    assert(st.floor < 140.f);  // Floor stayed anchored low during loud music!
    const float loudRef = st.reference;

    // 3. Quiet vocal breakdown (260 RMS) immediately after loud EDM -> stays active!
    st = ag.update(260.f, 520.f, dt, true, 80.f, 1500.f);
    assert(!st.silent);

    // 4. Silence freezes reference level (no gain pumping in silence).
    for (int i = 0; i < 120; ++i) st = ag.update(45.f, 70.f, dt, true, 80.f, 1500.f);
    assert(st.silent);
    assert(st.reference >= loudRef * 0.85f);

    // 5. Steady HVAC/fan turns on (190 RMS, flat low-modulation) -> floor adapts up and silences fan.
    for (int i = 0; i < 900; ++i) {  // ~29 seconds of steady fan
      const float r = 190.f + (i % 2 == 0 ? 8.f : -8.f);
      st = ag.update(r, r * 1.4f, dt, true, 80.f, 1500.f);
    }
    assert(st.silent && st.floor > 195.f);

    // 6. Fan turns off -> floor quickly drops back down.
    for (int i = 0; i < 90; ++i) st = ag.update(45.f, 70.f, dt, true, 80.f, 1500.f);
    assert(st.silent && st.floor < 105.f);

    // 7. Disabling Auto Gain immediately uses manual floor/reference.
    st = ag.update(120.f, 200.f, dt, false, 80.f, 1500.f);
    assert(!st.autoActive && !st.silent && st.floor == 80.f && st.reference == 1500.f);
  }

  // Silence duration accumulates while quiet and resets immediately when audio returns.
  frame.silenceSeconds = 0.f;
  for (int n = 0; n < 50; ++n) tracker.update(frame, 10.f, 0.f, true, 0.7f, 0.1f);
  assert(frame.silenceSeconds > 4.9f);
  tracker.update(frame, 1200.f, 0.7f, false, 0.7f, 0.016f);
  assert(frame.silenceSeconds == 0.f);
}
