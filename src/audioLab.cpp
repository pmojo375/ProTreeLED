#include "audioLab.h"
#include "reactorMix.h"
#include "ledFunctions.h"
#include "spatialMap.h"
#include <Preferences.h>
#include "fl/audio/input.h"
#include "fl/audio/audio_processor.h"

std::atomic<int> labEngine{0}, labEngineChoice{0}, labLayers{31}, labGain{100}, labDecay{65}, labSpeed{50};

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
enum Layer { Aurora = 1, Rings = 2, Treble = 4, Snare = 8, Hat = 16 };
fl::shared_ptr<fl::audio::Processor> nativeAudio;
// FastLED fires callbacks synchronously on the capture task. Latch every kind
// of hit until the renderer takes it, even if several blocks arrive per frame.
std::atomic<unsigned> pendingHits{0};

float clamp01(float x) { return fminf(1.f, fmaxf(0.f, x)); }

float peakBand(const AudioFrame& audio, int first, int end) {
  float peak = 0;
  for (int i = first; i < end; ++i) peak = fmaxf(peak, audio.bands[i]);
  return peak;
}

// Hash the LED index with a per-hit seed so sparkles persist through the fade.
uint8_t sparkleRank(unsigned index, uint16_t seed) {
  uint32_t bits = (index + (uint32_t(seed) << 10)) * 0x9e3779b9u;
  bits ^= bits >> 16;
  return uint8_t((bits * 0x85ebca6bu) >> 24);
}

struct BeatRing {
  float height = 2;
  uint8_t hue = 0;
};

struct MusicMotion {
  BeatRing rings[3];
  unsigned nextRing = 0;
  uint32_t lastBeat = 0, lastSnare = 0, lastHat = 0;
  float smoothBass = 0, smoothMid = 0, smoothHigh = 0;
  float phase = 0, snare = 0, hat = 0;
  float previousBass = 0, previousMid = 0, previousHigh = 0;
  uint16_t snareSeed = 0, hatSeed = 0;
};
MusicMotion motion;
}

void loadAudioLabEngine() {
  Preferences prefs;
  int saved = 0;
  if (prefs.begin("audio-lab", true)) {
    saved = prefs.getInt("engine", 0) == 1;
    prefs.end();
  }
  if (prefs.begin("reactor-mix", true)) {
    for (auto& setting : reactorMix) {
      const int value = prefs.getInt(setting.key, setting.value.load());
      setting.value.store(constrain(value, 0, setting.maximum));
    }
    prefs.end();
  }
  labEngineChoice.store(saved);
  labEngine.store(saved);
  Serial.printf("audio engine: %s\n", saved ? "fastled" : "legacy");
}

void saveAudioLabEngine(int engine) {
  Preferences prefs;
  if (prefs.begin("audio-lab", false)) {
    const int saved = engine == 1;
    if (prefs.putInt("engine", saved)) labEngineChoice.store(saved);
    prefs.end();
  }
}

void setupAudioLab() {
  // Both engines use the existing 32-bit INMP441 capture driver.
  nativeAudio = fl::make_shared<fl::audio::Processor>();
  if (!nativeAudio) {
    labEngine.store(0);
    return;
  }
  nativeAudio->setSampleRate(SAMPLE_RATE);
  nativeAudio->onBeat([]() { pendingHits.fetch_or(Rings); });
  nativeAudio->onKick([]() { pendingHits.fetch_or(Rings); });
  nativeAudio->onSnare([]() { pendingHits.fetch_or(Snare); });
  nativeAudio->onHiHat([]() { pendingHits.fetch_or(Hat); });
}

void feedAudioLab(const int32_t* words, unsigned count) {
  if (!nativeAudio || !words || !count) return;
  if (count > SAMPLES) count = SAMPLES;
  fl::i16 samples[SAMPLES];
  makeDetectorSamples(words, samples, count, RuntimeSettings::audio().maximum);
  nativeAudio->update(fl::audio::Sample(fl::span<const fl::i16>(samples, count), millis()));
}

void renderAudioLab(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering) {
  unsigned hits = pendingHits.exchange(0);
  const uint32_t now = millis();
  const float dt = elapsed * .001f;
  const float gain = labGain.load() * .01f;
  const bool reactor = selected == 36;
  const float speed = (.5f + labSpeed.load() * .02f) * (reactor ? .48f : 1.f);
  const float influence = reactor ? reactorMix[MusicInfluence].value.load() * .01f : 1.f;
  const uint32_t beatGap = reactor ? uint32_t(650 - 370 * influence) : 150;
  float level[5] = {1, 1, 1, 1, 1};
  if (reactor) {
    for (int i = 0; i < 5; ++i) level[i] = reactorMix[AuroraLevel + i].value.load() * .01f;
  }
  const float decay = expf(-dt * (3.f + labDecay.load() * .08f));
  const int layers = selected == 35 ? labLayers.load() :
                     reactor ? reactorMix[EnabledLayers].value.load() : Aurora | Treble;
  const float bass = peakBand(audio, 0, 6);
  const float mid = peakBand(audio, 6, 12);
  const float high = peakBand(audio, 12, FFT_BANDS);
  if (entering) {
    motion = MusicMotion{};
    hits = 0;
    motion.lastBeat = now - beatGap;
    motion.lastSnare = motion.lastHat = now - 1000;
  } else if (!labEngine.load()) {
    if (bass - motion.previousBass > .10f) hits |= Rings;
    if (mid - motion.previousMid > .13f) hits |= Snare;
    if (high - motion.previousHigh > .10f) hits |= Hat;
  }
  motion.previousBass = bass;
  motion.previousMid = mid;
  motion.previousHigh = high;
  motion.phase = fmodf(motion.phase + dt * speed * .28f, 1.f);
  for (BeatRing& ring : motion.rings) ring.height = fminf(2.f, ring.height + dt * speed * 1.4f);
  // Gate detector events with the same microphone floor used by the meter.
  if (audio.rms <= RuntimeSettings::audio().minimum) hits = 0;
  if (reactor) {
    hits &= layers;
    if (influence == 0) hits = 0;
    if (now - motion.lastSnare < beatGap) hits &= ~Snare;
    if (now - motion.lastHat < beatGap / 2) hits &= ~Hat;
    if (hits & Snare) motion.lastSnare = now;
    if (hits & Hat) motion.lastHat = now;
  }
  if ((hits & Rings) && now - motion.lastBeat >= beatGap) {
    BeatRing& ring = motion.rings[motion.nextRing];
    ring.height = 0;
    ring.hue = uint8_t(4 + 30 * motion.phase);
    motion.nextRing = (motion.nextRing + 1) % 3;
    motion.lastBeat = now;
  }
  motion.snare = hits & Snare ? 1.f : motion.snare * decay;
  motion.hat = hits & Hat ? 1.f : motion.hat * decay * decay;
  if (hits & Snare) motion.snareSeed = random16();
  if (hits & Hat) motion.hatSeed = random16();

  // The moving wash provides continuity through rests. Smooth sustained bands
  // separately from percussion so short transients do not flash the whole tree.
  float lowWash = bass, midWash = mid, highWash = high;
  if (reactor) {
    const float blend = 1.f - expf(-dt / .32f);
    motion.smoothBass += blend * (bass - motion.smoothBass);
    motion.smoothMid += blend * (mid - motion.smoothMid);
    motion.smoothHigh += blend * (high - motion.smoothHigh);
    const float ambient = (1.f - influence) * .45f;
    lowWash = ambient + influence * motion.smoothBass;
    midWash = ambient + influence * motion.smoothMid;
    highWash = ambient + influence * motion.smoothHigh;
  }
  const float angle = motion.phase * 6.283185f;
  for (int i = 0; i < NUM_LEDS; ++i) {
    SpatialPoint p;
    const bool mapped = spatialPoint(i, p);
    const float y = mapped ? clamp01(p.height()) : float(i) / (NUM_LEDS - 1);
    const float turn = mapped ? p.angle / 65536.f : float(i % 23) / 23;
    CRGB color = CRGB::Black;
    if (layers & Aurora) {
      float wave = .5f + .5f * sinf(y * 13 + turn * 6.283185f - angle);
      float energy = lowWash * (1.f - y) + midWash * (.3f + .7f * y);
      color += CHSV(uint8_t(115 + 65 * y + 30 * wave), 230,
                    uint8_t(220 * level[0] * clamp01(gain * energy * (.18f + .82f * wave))));
    }
    if (layers & Rings) {
      for (const BeatRing& ring : motion.rings) {
        float crest = 1.f - fabsf(y - ring.height) / .11f;
        if (crest > 0) color += CHSV(ring.hue, 215, uint8_t(255 * level[1] * influence * clamp01(crest * gain)));
      }
    }
    if (layers & Treble) {
      float wave = .5f + .5f * sinf(turn * 12.566f + y * 8 - 2 * angle);
      color += CHSV(uint8_t(160 + highWash * 65), 220, uint8_t(180 * level[2] * clamp01(highWash * gain * wave)));
    }
    // A hit selects a fixed constellation. The same pixels then fade together.
    if ((layers & Snare) && sparkleRank(i, motion.snareSeed) < 24)
      color += CHSV(28, 55, uint8_t(235 * level[3] * influence * clamp01(motion.snare * gain)));
    if ((layers & Hat) && y > .55f && sparkleRank(i, motion.hatSeed) < 32)
      color += CHSV(150, 125, uint8_t(215 * level[4] * influence * clamp01(motion.hat * gain)));
    leds[i] = color;
  }
}
