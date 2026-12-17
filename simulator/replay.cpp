// One process per take. All FastLED and firmware state starts cold.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "mic.h"
#include "audioLab.h"
#include "ledFunctions.h"
#include "reactorMix.h"
#include "spatialCodec.h"
#include "fl/stl/chrono.h"

const int32_t* inputBlock;
uint64_t simulationUs;
bool autoBrightnessEnabled = false;
CRGBArray<NUM_LEDS> leds;
void recordMicBlock(const int32_t*, unsigned) {}

static SpatialPoint points[NUM_LEDS]{};
bool spatialPoint(int i, SpatialPoint& p) {
  p = points[i];
  return p.valid();
}

namespace {
struct MapReader {
  size_t size() const { return 12 + 8 * NUM_LEDS; }
  size_t read(uint8_t* dst, size_t n) { return fread(dst, 1, n, stdin); }
};

void controls() {
  printf("[");
  for (int i = 0; i < ReactorControlCount; ++i) {
    const auto& setting = reactorMix[i];
    printf("%s[\"%s\",%d,%d]", i ? "," : "", setting.key,
           setting.maximum, setting.value.load());
  }
  puts("]");
}

// Prefix each response with the positions actually used by renderAudioLab.
// Mirror its per-pixel fallback for missing or partially scanned maps.
void writePositions() {
  for (int i = 0; i < NUM_LEDS; ++i) {
    const auto& p = points[i];
    const float y = p.valid() ? p.height() : float(i) / (NUM_LEDS - 1);
    const float radius = .34f * (1.f - .8f * y);
    const float angle = float(i % 24) / 24.f * 6.2831853f;
    const float xyz[] = {p.valid() ? p.x * .0001f : cosf(angle) * radius, y,
                         p.valid() ? p.z * .0001f : sinf(angle) * radius};
    fwrite(xyz, sizeof(xyz), 1, stdout);
  }
}

uint8_t percent(float v) {
  return uint8_t(lroundf(std::clamp(v, 0.f, 1.f) * 255));
}

// Little-endian wire format, read by app.js. 32 bytes followed by RGB triples.
struct Telemetry {
  uint16_t bpm100;
  uint8_t confidence, beat, flags, cue;
  uint16_t hits;
  float rms, floor;
  uint8_t bands[FFT_BANDS];
};
static_assert(sizeof(Telemetry) == 32 && sizeof(CRGB) == 3 && NUM_LEDS == 500);

void render(int mode, unsigned elapsed, bool first) {
  const AudioFrame a = latestAudio();
  const auto before = showCueCount();
  renderAudioLab(mode, a, elapsed, first);
  Telemetry t{};
  t.bpm100 = uint16_t(lroundf(a.bpm * 100));
  t.confidence = percent(a.beatConfidence);
  t.beat = a.beatNumber;
  t.flags = a.silent | (a.clockActive << 1) | (a.barAligned << 2);
  t.cue = showCueCount() != before;
  t.hits = a.hits;
  t.rms = a.rms;
  t.floor = a.activeFloor;
  for (int i = 0; i < FFT_BANDS; ++i) t.bands[i] = percent(a.bands[i]);
  fwrite(&t, sizeof(t), 1, stdout);
  fwrite(&leds[0], sizeof(CRGB), NUM_LEDS, stdout);
}
} // namespace

int main(int argc, char** argv) {
  if (argc == 2 && !strcmp(argv[1], "--controls")) {
    controls();
    return 0;
  }
  // Request: four bytes of options, one byte per mix control, optional
  // T3D1, then signed 32-bit I2S slots. Reject invalid values before DSP.
  const int mode = getchar(), palette = getchar(), fps = getchar(), mapped = getchar();
  if (mode < 35 || mode > 37 || palette < 0 || palette > 15 ||
      (fps != 15 && fps != 30 && fps != 60) || mapped < 0 || mapped > 1) return 1;
  for (auto& setting : reactorMix) {
    int value = getchar();
    if (value < 0 || value > setting.maximum) return 1;
    setting.value.store(value);
  }
  MapReader reader;
  if (mapped && !SpatialCodec::decode(reader, NUM_LEDS, points)) return 2;
  writePositions();
  RuntimeSettings::setMode(mode);
  RuntimeSettings::setFps(fps);
  setPalette(palette);
  fl::inject_time_provider([] { return uint32_t(simulationUs / 1000); });
  setupI2S();

  // Schedule capture completions and LED draws from the same sample clock.
  // Never expose samples to an earlier frame, even when rendering at 60 Hz.
  std::array<int32_t, SAMPLES> block;
  inputBlock = block.data();
  uint64_t frame = 0, samples = 0, lastMs = 0;
  while (size_t n = fread(block.data(), sizeof(int32_t), SAMPLES, stdin)) {
    samples += n;
    while (frame * SAMPLE_RATE < samples * fps) {
      simulationUs = frame * 1000000 / fps;
      uint64_t ms = simulationUs / 1000;
      render(mode, frame ? ms - lastMs : 1000 / fps, frame == 0);
      lastMs = ms;
      ++frame;
    }
    if (n == SAMPLES) {
      simulationUs = samples * 1000000 / SAMPLE_RATE;
      captureAudio();
    }
  }
  return !samples || ferror(stdin) || ferror(stdout);
}
