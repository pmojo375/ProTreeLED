#pragma once
#include <stdint.h>
#include "spatialRotation.h"
#include "audioAnalysis.h"

namespace Stage {
enum Mode { Storm = 41, Globe = 45, Ignition, Wand, Frozen, Director, Blizzard };
enum Transition { Instant, Crossfade, Bottom, Rotating, Dissolve, Sphere, Spiral };
enum Overlay { Glitter = 1, Snow = 2, Stars = 4, Embers = 8, Bubbles = 16, Shock = 32 };
// Stable wire format shared by the device, editor and desktop replay.
enum Control {
  ModeId,
  Seconds,
  Primary,
  Secondary,
  Brightness,
  Speed,
  Reveal,
  FadeMs,
  Layers,
  Opacity,
  Density,
  Rate,
  Tint,
  Power,
  P0,
  P1,
  P2,
  P3,
  P4,
  P5,
  P6,
  P7,
  Count
};
struct Step {
  int32_t v[Count];
  int32_t& operator[](int i) { return v[i]; }
  int32_t operator[](int i) const { return v[i]; }
};
constexpr int Capacity = 20;
struct Show {
  uint8_t count, loop, shuffle;
  Step steps[Capacity];
};
struct Field {
  const char* name;
  int low, high, initial;
};
Field field(int mode, int key);
Step defaults(int mode);
void christmas(Show& show);
bool valid(const Step& step);
bool valid(const Show& show);
void describe(void (*write)(const char*, void*), void* context);

enum Command { Play, Pause, Resume, Next, Restart, Stop };
struct Status {
  int index;
  uint32_t elapsed;
  bool paused, finished;
};
Status status();
void load(const Show& show);
void command(Command cmd);
void configure(const Step& step);
Step configuration(int mode);
void activate(int mode);
bool needsAudio();
struct Touch {
  uint8_t id, action;
  float x, height, velocity;
};
enum Gesture { Down, Move, Up, Cancel };
bool touch(Touch event);
void prepare(const SpatialPoint* map);
void frame(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering);
SpatialRotation::EffectLook look(int mode);
int parameter(Control key, int fallback);
uint32_t primary();
uint32_t secondary();
} // namespace Stage
