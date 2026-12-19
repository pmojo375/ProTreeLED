#pragma once
#include "luaEffect.h"
#include <cstdio>

// The loopback server supplies a snapshot of a local file, never browser code.
// Use the firmware VM for metadata as well as animation.
namespace LuaReplay {
static LuaEffects::Effect effect;
static int values[LuaEffects::maxControls];
static bool active = false;

inline bool load() {
  uint32_t bytes;
  char source[LuaEffects::maxSource];
  if (fread(&bytes, sizeof(bytes), 1, stdin) != 1 || bytes > sizeof(source) ||
      fread(source, 1, bytes, stdin) != bytes) return false;
  if (!effect.load(source, bytes, NUM_LEDS)) {
    fprintf(stderr, "%s\n", effect.error());
    return false;
  }
  active = true;
  return true;
}

inline void describe() {
  const auto& d = effect.description();
  // Script strings have been checked for embedded NULs by the runtime.
  printf("%s%c%d%c", d.name, 0, d.audio, 0);
  for (int i = 0; i < d.count; ++i) {
    const auto& c = d.controls[i];
    printf("%s%c%s%c%s%c%d %d %d %d %s%c", c.key, 0, c.label, 0, c.hint, 0,
           c.low, c.high, c.initial, c.step,
           c.kind == LuaEffects::Kind::Color ? "color" :
           c.kind == LuaEffects::Kind::Toggle ? "toggle" : "slider", 0);
  }
}

inline bool settings() {
  const auto& d = effect.description();
  for (int i = 0; i < d.count; ++i) {
    if (fread(&values[i], sizeof(int), 1, stdin) != 1 ||
        !d.controls[i].accepts(values[i])) return false;
  }
  return true;
}

inline void draw(unsigned elapsed, const AudioFrame& audio, const SpatialPoint* map) {
  uint32_t rgb[NUM_LEDS];
  if (!effect.frame(elapsed, values, audio, map, rgb)) {
    fprintf(stderr, "%s\n", effect.error());
    exit(3);
  }
  for (int i = 0; i < NUM_LEDS; ++i) leds[i] = CRGB(rgb[i]);
}
}
