// Thin synchronous adapter for the same renderer and controls used by replay.
// Return memory offsets to JS so the per-frame RGB path requires no encoding.
#include "studio.h"
#include "mic.h"
#include "spatialCodec.h"
#include "stageSpace.h"

#define API(name) extern "C" __attribute__((export_name(#name)))
uint64_t simulationUs;
static int32_t samples[SAMPLES];
const int32_t* inputBlock = samples;
void recordMicBlock(const int32_t*, unsigned) {}

namespace {
SpatialPoint map[NUM_LEDS];
float xyz[NUM_LEDS][3];
constexpr int fileSize = 12 + 8*NUM_LEDS;
uint8_t scan[fileSize];
struct Reader {
  int pos = 0;
  size_t size() const { return fileSize; }
  size_t read(uint8_t* dest, size_t n) {
    if (n > fileSize - pos) return 0;
    memcpy(dest, scan + pos, n);
    pos += n;
    return n;
  }
};
int32_t inputs[128];
Stage::Show program{};
int previousMode = -1;
bool hasAudio = false;
}
const SpatialPoint* renderMapPoints() { return map; }
bool spatialPoint(int i, SpatialPoint& dest) {
  if (i < 0 || i >= NUM_LEDS) return false;
  dest = map[i];
  return dest.valid();
}
API(scanBuffer) void* scanBuffer() { return scan; }
API(positions) void* positions() { return xyz; }
API(mapTree) int mapTree(int useScan) {
  if (useScan) {
    Reader r;
    SpatialPoint temp[NUM_LEDS];
    if (!SpatialCodec::decode(r,NUM_LEDS,temp)) return 0;
    int n = 0;
    for (auto& p : temp) n += p.valid();
    if (!n) return 0;
    memcpy(map,temp,sizeof(map));
  } else {
    for (int i = 0; i < NUM_LEDS; ++i) {
      float y = float(i)/(NUM_LEDS-1), r = .34f*(1-.8f*y), a = (i%24)/24.f*Stage::tau;
      map[i] = {int16_t(lroundf(cosf(a)*r*10000)),int16_t(lroundf(y*10000)),
                int16_t(lroundf(sinf(a)*r*10000)),2,255,uint16_t(lroundf(r*10000)),
                uint16_t((i%24)*65536/24)};
    }
  }
  Stage::prepare(map);
  for (int i=0; i<NUM_LEDS; i++) {
    auto p = Stage::points[i].p;
    xyz[i][0] = p.x;
    xyz[i][1] = map[i].valid() ? p.y : NAN;
    xyz[i][2] = p.z;
  }
  return Stage::placed;
}

API(controls) void* controls() { return inputs; }
API(configure) int configure(int mode, int count, int reveal, int duration, int palette, int start) {
  if (!EffectModes::valid(mode) || count<0 || count>128 || palette<0 || palette>15) return 0;
  if (!readSettings(mode, inputs, count)) return 0;
  if (mode!=Stage::Director) {
    auto s = Stage::configuration(mode);
    s[Stage::Reveal] = reveal;
    s[Stage::FadeMs] = duration;
    if (!Stage::valid(s)) return 0;
    Stage::configure(s);
  }
  setPalette(palette);
  if (start) Stage::activate(mode);
  return 1;
}
API(showBuffer) void* showBuffer() { return program.steps; }
API(loadShow) int loadShow(int count, int loop, int shuffle) {
  if (count<0 || count>Stage::Capacity) return 0;
  if (!count) Stage::christmas(program);
  else {
    program.count = count;
    program.loop = loop;
    program.shuffle = shuffle;
    if (!Stage::valid(program)) return 0;
  }
  Stage::load(program);
  return 1;
}
API(nextStep) void nextStep() { Stage::command(Stage::Next); }
API(stepIndex) int stepIndex() { return Stage::status().index; }
API(showEnded) int showEnded() { return Stage::status().finished; }
API(motion) void motion(float x, float y, float z, float ax, float ay, float az, float yaw) {
  updateSloshMotion(x,y,z,ax,ay,az,yaw);
}
API(impulse) void impulse(float x,float y,float z,float spin) {
  triggerSloshImpulse(x,y,z,spin);
}
API(touch) void touch(int id, int action, float x, float h, float v) {
  Stage::touch({uint8_t(id),uint8_t(action),x,h,v});
}
API(audioBuffer) void* audioBuffer() { return samples; }
API(feed) void feed() {
  if (!hasAudio) { setupI2S(); hasAudio=true; }
  noteChartPoll();
  captureAudio();
}
API(active) int active() { return RuntimeSettings::frame().mode; }
API(tick) void* tick(int ms, int audio, int autoTilt) {
  simulationUs += ms*1000;
  int mode = active();
  if (mode==43 && simulateMotion && autoTilt) {
    float a = .48f*sinf(2.2e-6f*simulationUs);
    updateSloshMotion(sinf(a),-cosf(a),0,0,0,0,0);
  }
  if (EffectModes::needsRingMap(mode)) prepareRingMap();
  Stage::frame(mode,audio ? latestAudio() : AudioFrame{},ms,mode!=previousMode);
  previousMode=mode;
  static_assert(sizeof(CRGB)==3);
  return &leds[0];
}
