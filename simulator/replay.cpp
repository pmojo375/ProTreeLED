// One process per take. All FastLED and firmware state starts cold.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "mic.h"
#include "audioLab.h"
#include "studio.h"
#include "stage.h"
#include "spatialCodec.h"
#include "fl/stl/chrono.h"

const int32_t* inputBlock;
uint64_t simulationUs;

void recordMicBlock(const int32_t*, unsigned) {}

static SpatialPoint points[NUM_LEDS]{};
const SpatialPoint* renderMapPoints() { return points; }
bool spatialPoint(int i, SpatialPoint& p) {
  if (i < 0 || i >= NUM_LEDS) return false;
  p = points[i];
  return p.valid();
}

namespace {
struct MapReader {
  size_t size() const { return 12 + 8 * NUM_LEDS; }
  size_t read(uint8_t* dst, size_t n) { return fread(dst, 1, n, stdin); }
};

// Give the spatial effects a virtual tree when there is no scan. For a
// partial scan keep missing points invalid, just as the hardware does.
void writePositions(bool generate) {
  for (int i = 0; i < NUM_LEDS; ++i) {
    const auto& p = points[i];
    const float y = p.valid() ? p.height() : float(i) / (NUM_LEDS - 1);
    const float radius = .34f * (1.f - .8f * y);
    const float angle = float(i % 24) / 24.f * 6.2831853f;
    const float xyz[] = {p.valid() ? p.x * .0001f : cosf(angle) * radius, y,
                         p.valid() ? p.z * .0001f : sinf(angle) * radius};
    if (generate) {
      points[i] = {int16_t(lroundf(xyz[0]*10000)), int16_t(lroundf(y*10000)),
                   int16_t(lroundf(xyz[2]*10000)), 2, 255,
                   uint16_t(lroundf(radius*10000)), uint16_t((i % 24) * 65536 / 24)};
    }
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
  if (mode == customMode) renderCustom(points, a, elapsed, first);
  else {
    if (mode == 43 && simulateMotion) {
      const float t = simulationUs * 1e-6f;
      const float tilt = .48f * sinf(2.2f * t);
      updateSloshMotion(sinf(tilt), -cosf(tilt), 0, 0, 0, 0, 0);
    }
    static int last=-1;
    int selected=RuntimeSettings::frame().mode;
    Stage::frame(selected,a,elapsed,first || last!=selected);
    last=selected;
  }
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
    describeModes();
    return 0;
  }
  if(argc==2 && !strcmp(argv[1],"--stage")) {
    Stage::describe([](const char* s,void*) { fputs(s,stdout); },nullptr);
    return 0;
  }
  // Mode, palette, FPS and flags, followed by this mode's controls,
  // optional T3D1 map and signed 32-bit I2S slots.
  const int mode = getchar(), palette = getchar(), fps = getchar(), flags = getchar();
  if ((!EffectModes::valid(mode) && mode != customMode) || palette < 0 || palette > 15 ||
      (fps != 15 && fps != 30 && fps != 60) || flags < 0 || flags > 7) return 1;
  if (!readSettings(mode)) return 1;
  if(flags&4) {
    if(mode!=Stage::Director) return 1;
    Stage::Show program{};
    program.count=getchar(); program.loop=getchar(); program.shuffle=getchar();
    if(program.count>Stage::Capacity ||
       fread(program.steps,sizeof(Stage::Step),program.count,stdin)!=program.count ||
       !Stage::valid(program)) return 1;
    Stage::load(program);
  }
  const bool mapped = flags & 1, silent = flags & 2;
  MapReader reader;
  if (mapped && !SpatialCodec::decode(reader, NUM_LEDS, points)) return 2;
  writePositions(!mapped && !EffectModes::audioLab(mode));
  Stage::prepare(renderMapPoints());
  if (EffectModes::needsRingMap(mode)) prepareRingMap();
  RuntimeSettings::setMode(mode == customMode ? 36 : mode);
  RuntimeSettings::setFps(fps);
  setPalette(palette);
  fl::inject_time_provider([] { return uint32_t(simulationUs / 1000); });
  if (!silent) setupI2S();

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
    if (!silent && n == SAMPLES) {
      simulationUs = samples * 1000000 / SAMPLE_RATE;
      noteChartPoll();  // supply telemetry even for effects that ignore audio
      captureAudio();
    }
  }
  return !samples || ferror(stdin) || ferror(stdout);
}
