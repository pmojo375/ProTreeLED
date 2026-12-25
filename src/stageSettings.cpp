#include "stage.h"
#include <stdio.h>
#include <string.h>

namespace Stage {
namespace {
constexpr Field common[] = {{"Effect", 0, EffectModes::kCount - 1, 0},
                            {"Duration (s)", 1, 600, 12},
                            {"Color 1", 0, 0xffffff, 0xe91631},
                            {"Color 2", 0, 0xffffff, 0x00a34e},
                            {"Brightness", 0, 100, 100},
                            {"Speed (%)", 25, 200, 100},
                            {"Transition", 0, 6, Crossfade},
                            {"Transition (ms)", 0, 5000, 800},
                            {"Overlays", 0, 63, 0},
                            {"Overlay opacity", 0, 100, 75},
                            {"Overlay density", 0, 100, 55},
                            {"Overlay speed", 10, 200, 100},
                            {"Overlay color", 0, 0xffffff, 0xffc460},
                            {"Overlay intensity", 0, 100, 90}};
constexpr Field globe[] = {{"Snow density", 1, 100, 76}, {"Gravity", 10, 200, 95},
                           {"Drag", 0, 100, 46},         {"Sensitivity", 0, 200, 100},
                           {"Accumulation", 0, 100, 76}, {"Auto demo", 0, 1, 0}};
constexpr Field ignition[] = {{"Sequence (s)", 4, 60, 14},
                              {"Destination", 0, EffectModes::kCount - 1, 44},
                              {"Intensity", 0, 100, 95},
                              {"Ember color", 0, 0xffffff, 0xff930e}};
constexpr Field wand[] = {{"Orb size", 10, 150, 70},           {"Trail persistence", 0, 100, 62},
                          {"Explosion intensity", 0, 100, 85}, {"Background brightness", 0, 100, 14},
                          {"View angle", -180, 180, 0},        {"Auto demo", 0, 1, 1}};
constexpr Field frozen[] = {{"Spread speed", 10, 200, 90},
                            {"Origins", 1, 8, 2},
                            {"Branching", 0, 100, 70},
                            {"Frozen hold (s)", 1, 20, 3},
                            {"Crystal sparkle", 0, 100, 53},
                            {"Shatter intensity", 0, 100, 85},
                            {"Ice color", 0, 0xffffff, 0x1052ff},
                            {"Crystal color", 0, 0xffffff, 0x33e8ff}};
constexpr Field blizzard[] = {{"Flake density", 0, 100, 68}, {"Wind", -100, 100, 76},
                              {"Gusts", 0, 100, 85}, {"Fall speed", 15, 180, 94},
                              {"Flake size", 10, 100, 58}, {"Sky glow", 0, 100, 49},
                              {"Ice glints", 0, 100, 68}, {"Snow trails", 0, 100, 67}};
constexpr Field storm[] = {{"Storm intensity", 0, 100, 90},  {"Strike frequency", 0, 100, 65},
                           {"Branching", 0, 100, 72},        {"Bolt width", 5, 100, 44},
                           {"Cloud brightness", 0, 100, 47}, {"Rainfall", 0, 100, 45},
                           {"Afterglow", 0, 100, 54}};
constexpr Field spatial[] = {
    {"Width", 1, 255, 16},           {"Turbulence", 0, 100, 40}, {"Persistence", 1, 100, 45},
    {"Density", 1, 100, 100},        {"Reverse", 0, 1, 0},       {"Background", 0, 255, 0},
    {"Audio influence", 0, 100, 50}, {"Intensity", 0, 255, 255}};
constexpr Field twinkle[] = {{"Twinkle speed", 0, 8, 4}, {"Twinkle density", 0, 8, 5}};
constexpr Field range[] = {{"First LED", 0, 499, 0}, {"End (exclusive)", 1, 500, 500}};
constexpr Field aurora[] = {{"Aurora speed", 1, 20, 3},
                            {"Curtain intensity", 50, 255, 200},
                            {"Wave count", 1, 10, 3},
                            {"Hue range", 0, 255, 60},
                            {"Reverse", 0, 1, 0}};
constexpr Field breath[] = {
    {"Breathing rate", 1, 100, 30}, {"Variability", 0, 50, 10}, {"Hold time", 0, 100, 20}};
constexpr Field lab[] = {
    {"Lab gain", 0, 300, 100}, {"Lab speed", 1, 100, 50}, {"Lab decay", 0, 100, 55}};
constexpr Field reactor[] = {lab[0], lab[1], lab[2], {"Reactor style", 0, 5, 0}};
constexpr Field slosh[] = {{"Fill", 15, 85, 50},
                           {"Viscosity", 0, 100, 22},
                           {"Motion gain", 20, 200, 100},
                           {"Liquid style", 0, 4, 0}};
constexpr Field segments[] = {{"Segment pairs", 1, 8, 2}};
constexpr Field flash[] = {{"Flash level", 0, 255, 255}};
template <size_t N> Field param(const Field (&f)[N], int i) {
  return i >= 0 && i < int(N) ? f[i] : Field{nullptr, 0, 0, 0};
}
} // namespace
Field field(int m, int key) {
  if (key < P0) {
    Field f = param(common, key);
    if (key == ModeId)
      f.initial = m;
    if (key == Seconds && m == Ignition)
      f.initial = 14;
    if (key == Primary || key == Secondary) {
      bool first = key == Primary;
      if (m == Blizzard)
        f.initial = first ? 0xc9faff : 0x1644ce;
      else if (m == Wand)
        f.initial = first ? 0x37ebff : 0xfa23ac;
      else if (m == Storm)
        f.initial = first ? 0xc9edff : 0x6525de;
      else if (m != Globe && m != Ignition && m != Frozen)
        f.initial = first ? 0x17cee3 : 0xfb145e;
    }
    return f;
  }
  int i = key - P0;
  switch (m) {
  case Globe:
    return param(globe, i);
  case Ignition:
    return param(ignition, i);
  case Wand:
    return param(wand, i);
  case Frozen:
    return param(frozen, i);
  case Blizzard:
    return param(blizzard, i);
  case Storm:
    return param(storm, i);
  case 5:
    return param(twinkle, i);
  case 7:
    return param(range, i);
  case 9:
    return param(aurora, i);
  case 17:
    return param(breath, i);
  case 35:
  case 37:
    return param(lab, i);
  case 36:
    return param(reactor, i);
  case 43:
    return param(slosh, i);
  case 33:
    return param(segments, i);
  case 44:
    return param(flash, i);
  default:
    return param(spatial, i);
  }
}
Step defaults(int mode) {
  Step s{};
  for (int i = 0; i < Count; ++i)
    s[i] = field(mode, i).initial;
  return s;
}
bool valid(const Step& s) {
  if (s[ModeId] == Director) return false; // No recursive sequences.
  for (int i = 0; i < Count; ++i) {
    Field f = field(s[ModeId], i);
    if (s[i] < f.low || s[i] > f.high)
      return false;
  }
  return s[ModeId] != Ignition || s[P1] != Ignition;
}
bool valid(const Show& s) {
  if (!s.count || s.count > Capacity || s.loop > 1 || s.shuffle > 1)
    return false;
  for (int i = 0; i < s.count; ++i)
    if (!valid(s.steps[i]))
      return false;
  return true;
}
void christmas(Show& show) {
  show.count = 0;
  show.loop = 1;
  show.shuffle = 0;
  auto add = [&](int m, int seconds, int reveal, int layers) -> Step& {
    Step& s = show.steps[show.count++];
    s = defaults(m);
    s[Seconds] = seconds;
    s[Reveal] = reveal;
    s[Layers] = layers;
    return s;
  };
  add(Ignition, 14, Instant, 0);
  add(25, 9, Spiral, Glitter);
  add(Globe, 14, Bottom, 0)[P5] = 1;
  add(38, 9, Rotating, Stars);
  add(Storm, 11, Dissolve, 0);
  add(Wand, 12, Sphere, 0);
  add(Frozen, 22, Crossfade, 0);
  add(44, 60, Crossfade, 0);
}

// Only compile-time names are emitted. Stream small pieces on the ESP.
void describe(void (*write)(const char*, void*), void* ctx) {
  char buf[160];
  write("{\"modes\":[", ctx);
  for (int m = 0; m < EffectModes::kCount; m++) {
    snprintf(buf, sizeof(buf), "%s[\"%s\",[", m ? "," : "", EffectModes::descriptors[m].name);
    write(buf, ctx);
    // Legacy modes share the same parameter layout as mode zero.
    if (!m || m == 5 || m == 7 || m == 9 || m == 17 || m == 33 || EffectModes::audioLab(m) ||
        m == Storm || m >= 43)
      for (int i = 0; i < Count; ++i) {
        Field f = field(m, i);
        if (!f.name)
          break;
        snprintf(buf, sizeof(buf), "%s[\"%s\",%d,%d,%d]", i ? "," : "", f.name, f.low, f.high,
                 f.initial);
        write(buf, ctx);
      }
    write("]]", ctx);
  }
  write("],\"demo\":[", ctx);
  Show demo;
  christmas(demo);
  for (int n = 0; n < demo.count; n++) {
    write(n ? ",[" : "[", ctx);
    for (int i = 0; i < Count; i++) {
      snprintf(buf, sizeof(buf), "%s%d", i ? "," : "", int(demo.steps[n][i]));
      write(buf, ctx);
    }
    write("]", ctx);
  }
  write("]}", ctx);
}
} // namespace Stage
