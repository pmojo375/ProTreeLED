#pragma once
#include "audioAnalysis.h"
#include "spatialEffects.h"
#include <stddef.h>

struct lua_State;
namespace LuaEffects {
constexpr size_t maxSource = 12288;
constexpr int maxControls = 12;
enum class Kind { Slider, Color, Toggle };
struct Control {
  char key[25], label[49], hint[121];
  Kind kind;
  int low, high, step, initial;
  bool accepts(int v) const { return v >= low && v <= high && (v - low) % step == 0; }
};
struct Description {
  char name[49];
  bool audio, needsMap;
  int count;
  Control controls[maxControls];
};

// One VM per selected effect. The LED task owns the VM and all its callbacks.
class Effect {
 public:
  Effect() = default;
  Effect(const Effect&) = delete;
  Effect& operator=(const Effect&) = delete;
  ~Effect() { close(); }
  bool load(const char* source, size_t size, int count);
  bool frame(uint32_t ms, const int* values, const AudioFrame& audio,
             const SpatialPoint* map, uint32_t* rgb);
  void close();
  const Description& description() const { return info; }
  const char* error() const { return message; }
  size_t memory() const { return used; }
 private:
  lua_State* vm = nullptr;
  size_t used = 0;
  int budget = 0, pixels = 0;
  Description info{};
  char message[160]{};
  const SpatialPoint* points = nullptr;
  uint32_t* output = nullptr;
  const AudioFrame* sound = nullptr;
  const int* settings = nullptr;
  uint32_t elapsed = 0;
  static void* allocate(void*, void*, size_t, size_t);
  static int init(lua_State*);
  static int update(lua_State*);
  bool call(int arguments);
};
}
