#include "stageSpace.h"
#include "spatialMap.h"
#include "ringCalibration.h"
#include <atomic>

namespace Stage {
CRGB previous[NUM_LEDS];
const Step* directing = nullptr;
namespace {
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
constexpr int liveModes[] = {Storm, Globe, Ignition, Wand, Frozen, Blizzard};
Step live[sizeof(liveModes)/sizeof(liveModes[0])];
Step mixer{};
bool initialized = false;
Show saved{};
Status published{};
std::atomic<bool> audioNeeded{false};
std::atomic<int> request{-1};
std::atomic<int> retrigger{-1};
Step current;
uint32_t sceneMs = 0;
int liveIndex(int mode) {
  for (int i=0; i<int(sizeof(live)/sizeof(live[0])); ++i)
    if (liveModes[i] == mode) return i;
  return -1;
}
void init() {
  if (initialized)
    return;
  mixer = defaults(0);
  for (int m : liveModes) live[liveIndex(m)] = defaults(m);
  initialized = true;
}
struct Player {
  Show show{};
  Status state{};
  Random rng;
  uint8_t order[Capacity];
  void cycle() {
    for (int i = 0; i < show.count; i++)
      order[i] = i;
    if (show.shuffle)
      for (int i = show.count - 1; i > 0; i--) {
        int j = int(rng.unit() * (i + 1));
        uint8_t temp = order[i];
        order[i] = order[j];
        order[j] = temp;
      }
  }
  void start() {
    portENTER_CRITICAL(&lock);
    show = saved;
    portEXIT_CRITICAL(&lock);
    if (!show.count)
      christmas(show);
    state = {};
    cycle();
  }
  Step step() const { return show.steps[order[state.index]]; }
  bool advance(uint32_t elapsed, bool skip) {
    if (state.finished || (state.paused && !skip))
      return false;
    state.elapsed += elapsed;
    bool moved = false;
    while (skip || state.elapsed >= uint32_t(step()[Seconds]) * 1000) {
      if (state.index + 1 >= show.count && !show.loop) {
        state.finished = true;
        state.elapsed = step()[Seconds] * 1000;
        break;
      }
      state.elapsed = skip ? 0 : state.elapsed - step()[Seconds] * 1000;
      skip = false;
      if (++state.index >= show.count) {
        cycle();
        state.index = 0;
      }
      moved = true;
    }
    return moved;
  }
} player;
CRGB base[NUM_LEDS];
float transitionAt(int type, float u, int i) {
  if (type == Crossfade)
    return ease(u);
  Vec p = points[i].p;
  float start = clamp01(p.y);
  switch (type) {
  case Rotating:
    start = points[i].angle;
    break;
  case Dissolve:
    start = hash(i, 94);
    break;
  case Sphere:
    start = clamp01((p - Vec{0, .46f, .12f}).length() * 1.57f);
    break;
  case Spiral:
    start = fract(points[i].angle + 1.42f * p.y);
    break;
  }
  return ease((u * 1.22f - start) / .22f);
}
} // namespace
bool needsAudio() {
  return audioNeeded.load();
}
void load(const Show& show) {
  if (!valid(show))
    return;
  portENTER_CRITICAL(&lock);
  saved = show;
  portEXIT_CRITICAL(&lock);
}
Status status() {
  portENTER_CRITICAL(&lock);
  Status s = published;
  portEXIT_CRITICAL(&lock);
  return s;
}
void configure(const Step& step) {
  if (!valid(step))
    return;
  int index = liveIndex(step[ModeId]);
  portENTER_CRITICAL(&lock);
  init();
  if (index >= 0)
    live[index] = step;
  mixer = step;
  portEXIT_CRITICAL(&lock);
}
Step configuration(int m) {
  int index = liveIndex(m);
  Step step = defaults(m);
  portENTER_CRITICAL(&lock);
  init();
  if (index >= 0)
    step = live[index];
  for (int i = Reveal; i < P0; i++)
    step[i] = mixer[i];
  portEXIT_CRITICAL(&lock);
  return step;
}
void activate(int mode) {
  if (!EffectModes::valid(mode))
    return;
  retrigger = mode;
  RuntimeSettings::setMode(mode);
}
void command(Command cmd) {
  if (cmd != Play && cmd != Restart && RuntimeSettings::frame().mode != Director)
    return;
  if (cmd == Stop) {
    request = -1;
    activate(0);
    return;
  }
  request = cmd;
  if (cmd == Play || cmd == Restart)
    RuntimeSettings::setMode(Director);
}
int parameter(Control key, int fallback) {
  return directing ? (*directing)[key] : fallback;
}
uint32_t primary() {
  return directing ? (*directing)[Primary]
                   : uint32_t(color1.r) << 16 | uint32_t(color1.g) << 8 | color1.b;
}
uint32_t secondary() {
  return directing ? (*directing)[Secondary]
                   : uint32_t(color2.r) << 16 | uint32_t(color2.g) << 8 | color2.b;
}
SpatialRotation::EffectLook look(int mode) {
  if (!directing)
    return getEffectLook(mode);
  const Step& s = *directing;
  auto l = SpatialRotation::defaultEffectLook(mode);
  if (mode == 44)
    l.intensity = s[P0];
  else if (mode == 9)
    l.direction = s[P4] ? -1 : 1;
  else if (mode == 5 || mode == 7 || mode == 17 || EffectModes::audioLab(mode))
    return l;
  else if (mode != Storm && mode != 33 && mode != 43 && mode < Globe) {
    l.width = s[P0];
    l.turbulence = s[P1];
    l.persistence = s[P2];
    l.density = s[P3];
    l.direction = s[P4] ? -1 : 1;
    l.background = s[P5];
    l.audio = s[P6];
    l.intensity = s[P7];
  }
  return l;
}
void renderScene(int mode, uint32_t elapsed, bool entering) {
  if (entering)
    sceneMs = elapsed = 0;
  sceneMs += elapsed;
  const float scale = mode == Storm && !directing ? ringSpeed * .0002f : .001f;
  const float dt = elapsed * scale, sceneTime = sceneMs * scale;
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  if (mode == Storm)
    storm(current, sceneTime, dt, entering);
  else if (mode == Wand)
    wand(current, sceneTime, dt, entering);
  else
    winter(current, sceneTime, dt, entering);
}
void frame(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering) {
  static int last = -1;
  static uint32_t transition = 0, seenMap = 0;
  static uint32_t remainder = 0;
  if (!EffectModes::valid(selected))
    return;
  if (!revision)
    prepare(renderMapPoints());
  bool first = last < 0;
  bool changed = entering || first || seenMap != revision;
  seenMap = revision;
  int expected = selected;
  const bool restart = retrigger.compare_exchange_strong(expected, -1);
  if (restart)
    changed = true;
  const bool sequence = selected == Director;
  if (sequence) {
    const int cmd = request.exchange(-1);
    if (entering || first || restart || cmd == Play || cmd == Restart || !player.show.count) {
      player.start();
      changed = true;
    }
    if (cmd == Pause)
      player.state.paused = true;
    if (cmd == Resume)
      player.state.paused = false;
    if (player.advance(changed ? 0 : elapsed, cmd == Next))
      changed = true;
    portENTER_CRITICAL(&lock);
    published = player.state;
    published.index = player.order[player.state.index];
    portEXIT_CRITICAL(&lock);
    if (!changed && (player.state.paused || player.state.finished))
      return;
    current = player.step();
  } else {
    current = configuration(selected);
  }
  const int mode = current[ModeId];
  changed = changed || mode != last;
  audioNeeded = EffectModes::usesAudio(mode) || (current[Layers] & Shock);
  if (changed) {
    // Capture the displayed composite once. Never feed a transition or an
    // overlay back to a renderer that uses the framebuffer as trail history.
    for (int i = 0; i < NUM_LEDS; i++) {
      previous[i] = leds[i];
      leds[i] = CRGB::Black;
    }
    transition = (first || mode == Ignition || (sequence && player.state.paused)) ? 5001 : 0;
    remainder = 0;
  } else {
    for (int i = 0; i < NUM_LEDS; i++)
      leds[i] = base[i];
    if (transition <= 5000)
      transition += elapsed;
  }
  last = mode;
  directing = sequence ? &current : nullptr;
  if (sequence && EffectModes::needsRingMap(mode))
    prepareRingMap();
  uint32_t scaled = elapsed * current[Speed] + remainder;
  remainder = scaled % 100;
  renderEffect(mode, audio, scaled / 100, changed);
  directing = nullptr;
  for (int i = 0; i < NUM_LEDS; i++)
    base[i] = leds[i];
  if (mode != Ignition || sceneMs * 14 >= uint32_t(current[P0]) * 1000)
    composite(current, elapsed * .001f, audio);
  const float gain = current[Brightness] * .01f;
  const bool fading = current[Reveal] && transition < uint32_t(current[FadeMs]);
  const float u = fading ? float(transition) / current[FadeMs] : 1.f;
  for (int i = 0; i < NUM_LEDS; i++) {
    if (gain < 1)
      leds[i] = dim(leds[i], gain);
    if (fading)
      leds[i] = mix(previous[i], leds[i], transitionAt(current[Reveal], u, i));
  }
  if (!sequence && mode == Ignition && sceneMs >= uint32_t(current[P0]) * 1000)
    RuntimeSettings::replaceMode(Ignition, current[P1]);
}
} // namespace Stage
