#include "luaEffect.h"
#include <initializer_list>
#include "animationPrimitives.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

namespace LuaEffects {
namespace {
constexpr size_t memoryLimit = 96 * 1024;
constexpr int instructionLimit = 120000;
constexpr int quantum = 500;
Effect& owner(lua_State* L) {
  return **static_cast<Effect**>(lua_getextraspace(L));
}
void text(lua_State* L, const char* key, char* out, size_t capacity, bool optional = false) {
  lua_getfield(L, -1, key);
  size_t n = 0;
  const char* s = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &n) : nullptr;
  if (optional && lua_isnil(L, -1)) out[0] = 0;
  else if (!s || !n || n >= capacity || memchr(s, 0, n)) luaL_error(L, "Invalid or missing %s", key);
  else memcpy(out, s, n + 1);
  lua_pop(L, 1);
}
int integer(lua_State* L, const char* key, int fallback) {
  lua_getfield(L, -1, key);
  if (!lua_isnil(L, -1) && !lua_isinteger(L, -1)) luaL_error(L, "Expected integer %s", key);
  int value = lua_isnil(L, -1) ? fallback : lua_tointeger(L, -1);
  lua_pop(L, 1);
  return value;
}
bool flag(lua_State* L, const char* key) {
  lua_getfield(L, -1, key);
  if (!lua_isnil(L, -1) && !lua_isboolean(L, -1)) luaL_error(L, "Expected boolean %s", key);
  bool value = lua_toboolean(L, -1);
  lua_pop(L, 1);
  return value;
}
void describe(lua_State* L, Description& info) {
  luaL_checktype(L, -1, LUA_TTABLE);
  text(L, "name", info.name, sizeof(info.name));
  info.audio = flag(L, "audio");
  info.needsMap = flag(L, "needsMap");
  lua_getfield(L, -1, "controls");
  if (!lua_isnil(L, -1)) {
    luaL_checktype(L, -1, LUA_TTABLE);
    info.count = lua_rawlen(L, -1);
    if (info.count > maxControls) luaL_error(L, "Too many controls");
    int keys = 0;
    lua_pushnil(L);
    while (lua_next(L, -2)) { ++keys; lua_pop(L, 1); }
    if (keys != info.count) luaL_error(L, "Controls must be a list");
  }
  for (int i = 0; i < info.count; ++i) {
    lua_rawgeti(L, -1, i+1);
    luaL_checktype(L, -1, LUA_TTABLE);
    Control& c = info.controls[i];
    text(L, "key", c.key, sizeof(c.key));
    text(L, "label", c.label, sizeof(c.label));
    text(L, "hint", c.hint, sizeof(c.hint), true);
    for (int j = 0; j < i; ++j)
      if (!strcmp(c.key, info.controls[j].key)) luaL_error(L, "Duplicate key %s", c.key);
    char type[12];
    text(L, "type", type, sizeof(type), true);
    c.low = 0;
    c.step = 1;
    if (!strcmp(type, "color")) {
      c.kind = Kind::Color;
      c.high = 0xffffff;
    } else if (!strcmp(type, "toggle")) {
      c.kind = Kind::Toggle;
      c.high = 1;
    } else if (!type[0] || !strcmp(type, "slider")) {
      c.kind = Kind::Slider;
      c.low = integer(L, "min", 0);
      c.high = integer(L, "max", 100);
      c.step = integer(L, "step", 1);
    } else luaL_error(L, "Unknown control type %s", type);
    c.initial = integer(L, "default", c.low);
    if (c.low < -1000000 || c.high > 0xffffff || c.high <= c.low ||
        c.step < 1 || (c.high-c.low) % c.step || !c.accepts(c.initial))
      luaL_error(L, "Invalid range or default for %s", c.key);
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
}

int indexOf(lua_State* L, int count) {
  int i = luaL_checkinteger(L, 1);
  if (i < 1 || i > count) luaL_error(L, "LED index out of bounds");
  return i - 1;
}
uint32_t color(lua_State* L, int arg) {
  return uint32_t(luaL_checkinteger(L, arg)) & 0xffffff;
}
// Packed RGB. scale and blend take fractions from zero to one.
int mix(lua_State* L) {
  uint32_t a = color(L, 1), b = color(L, 2), rgb = 0;
  float t = Animation::clamp01(luaL_checknumber(L, 3));
  for (int n = 0; n <= 16; n += 8) {
    float x = (a >> n) & 255, y = (b >> n) & 255;
    rgb |= uint32_t(x + (y-x)*t + .5f) << n;
  }
  lua_pushinteger(L, rgb);
  return 1;
}
int add(lua_State* L) {
  uint32_t a = color(L, 1), b = color(L, 2), rgb = 0;
  for (int n = 0; n <= 16; n += 8) {
    unsigned v = ((a >> n) & 255) + ((b >> n) & 255);
    rgb |= (v > 255 ? 255 : v) << n;
  }
  lua_pushinteger(L, rgb);
  return 1;
}
}

void* Effect::allocate(void* user, void* ptr, size_t before, size_t after) {
  auto& used = static_cast<Effect*>(user)->used;
  if (!ptr) before = 0; // Lua supplies a type tag on new allocations.
  if (!after) { free(ptr); used -= before; return nullptr; }
  if (after > memoryLimit - (used - before)) return nullptr;
  void* result = realloc(ptr, after);
  if (result) used = used - before + after;
  return result;
}

void Effect::close() {
  if (vm) lua_close(vm);
  vm = nullptr;
  used = 0;
}

bool Effect::call(int arguments) {
  budget = instructionLimit;
  lua_sethook(vm, [](lua_State* L, lua_Debug*) {
    if ((owner(L).budget -= quantum) <= 0) luaL_error(L, "Instruction limit exceeded");
  }, LUA_MASKCOUNT, quantum);
  if (lua_pcall(vm, arguments, 0, 0) == LUA_OK) return true;
  const char* error = lua_type(vm, -1) == LUA_TSTRING ? lua_tostring(vm, -1) : "Lua error";
  snprintf(message, sizeof(message), "%s", error);
  close();
  return false;
}

bool Effect::load(const char* source, size_t size, int count) {
  close();
  message[0] = 0;
  info.count = 0;
  pixels = count;
  output = nullptr;
  points = nullptr;
  if (!source || !size || size > maxSource || count < 1) {
    strcpy(message, "Expected a Lua source file of 1 to 12288 bytes");
    return false;
  }
  vm = lua_newstate(allocate, this);
  if (!vm) { strcpy(message, "No memory for Lua"); return false; }
  *static_cast<Effect**>(lua_getextraspace(vm)) = this;
  lua_pushcfunction(vm, init);
  lua_pushlightuserdata(vm, const_cast<char*>(source));
  lua_pushinteger(vm, size);
  return call(2);
}

// All allocating Lua API calls and user code run inside protected calls.
// No base, package, IO, OS, debug, coroutine, bytecode or external loaders.
int Effect::init(lua_State* L) {
  Effect& e = owner(L);
  const char* script = static_cast<const char*>(lua_touserdata(L, 1));
  size_t size = lua_tointeger(L, 2);
  lua_settop(L, 0);
  luaopen_math(L);
  lua_setglobal(L, "math");
  static const luaL_Reg api[] = {
    {"pixel", [](lua_State* s) {
      auto& f = owner(s);
      if (!f.output) return luaL_error(s, "Draw inside update");
      f.output[indexOf(s, f.pixels)] = color(s, 2);
      return 0;
    }},
    {"fill", [](lua_State* s) {
      auto& f = owner(s);
      if (!f.output) return luaL_error(s, "Draw inside update");
      if ((f.budget -= f.pixels) <= 0) return luaL_error(s, "Instruction limit exceeded");
      uint32_t rgb = color(s, 1);
      for (int i = 0; i < f.pixels; ++i) f.output[i] = rgb;
      return 0;
    }},
    {"height", [](lua_State* s) {
      auto& f = owner(s);
      const int i = indexOf(s, f.pixels);
      lua_pushnumber(s, f.points && f.points[i].valid() ? Animation::clamp01(f.points[i].height())
                      : (f.pixels == 1 ? 0.f : float(i) / (f.pixels - 1)));
      return 1;
    }},
    {"angle", [](lua_State* s) {
      auto& f = owner(s);
      const int i = indexOf(s, f.pixels);
      if (f.points && f.points[i].valid()) lua_pushnumber(s, f.points[i].angle / 65536.f);
      else lua_pushnil(s);
      return 1;
    }},
    {"blend", mix}, {"add", add},
    {"scale", [](lua_State* s) {
      lua_settop(s, 2);
      lua_pushinteger(s, 0);
      lua_insert(s, 1);
      return mix(s);
    }},
    {"pulse", [](lua_State* s) {
      lua_pushnumber(s, Animation::smoothPulse(luaL_checknumber(s,1), luaL_checknumber(s,2)));
      return 1;
    }},
    {nullptr, nullptr}
  };
  luaL_newlib(L, api);
  lua_pushinteger(L, e.pixels);
  lua_setfield(L, -2, "count");
  lua_setglobal(L, "tree");
  if (luaL_loadbufferx(L, script, size, "effect", "t") != LUA_OK) return lua_error(L);
  lua_call(L, 0, 1);
  describe(L, e.info);
  lua_getfield(L, -1, "update");
  if (!lua_isfunction(L, -1)) return luaL_error(L, "Expected update(dt, params, audio)");
  lua_setfield(L, LUA_REGISTRYINDEX, "update");
  for (const char* key : {"params", "audio", "bands"}) {
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, key);
  }
  return 0;
}

bool Effect::frame(uint32_t ms, const int* values, const AudioFrame& audio,
                   const SpatialPoint* map, uint32_t* rgb) {
  if (!vm) return false;
  if (info.needsMap && !map) {
    strcpy(message, "This effect needs a tree map. Open 3D Mapping first.");
    close();
    return false;
  }
  points = map;
  output = rgb;
  memset(rgb, 0, sizeof(*rgb) * pixels);
  settings = values;
  elapsed = ms;
  sound = &audio;
  lua_pushcfunction(vm, update);
  return call(0);
}

int Effect::update(lua_State* L) {
  auto& e = owner(L);
  lua_getfield(L, LUA_REGISTRYINDEX, "update");
  lua_pushnumber(L, e.elapsed * .001f);
  lua_getfield(L, LUA_REGISTRYINDEX, "params");
  for (int i = 0; i < e.info.count; ++i) {
    const Control& c = e.info.controls[i];
    int value = e.settings[i];
    if (!c.accepts(value)) return luaL_error(L, "Invalid %s", c.key);
    if (c.kind == Kind::Toggle) lua_pushboolean(L, value);
    else lua_pushinteger(L, value);
    lua_setfield(L, -2, c.key);
  }
  lua_getfield(L, LUA_REGISTRYINDEX, "audio");
  if (e.info.audio) {
    const auto& a = *e.sound;
    auto number = [L](const char* key, float value) { lua_pushnumber(L, value); lua_setfield(L, -2, key); };
    auto flag = [L](const char* key, bool value) { lua_pushboolean(L, value); lua_setfield(L, -2, key); };
    number("rms", a.rms);
    number("level", a.level);
    number("peakLevel", a.peakLevel);
    number("bass", a.bass);
    number("mid", a.mid);
    number("treble", a.treble);
    number("bpm", a.bpm);
    number("beatPhase", a.beatPhase);
    number("beatConfidence", a.beatConfidence);
    flag("silent", a.silent);
    flag("clockActive", a.clockActive);
    flag("kick", a.hits & AudioHitKick);
    flag("beat", a.hits & AudioHitBeat);
    flag("snare", a.hits & AudioHitSnare);
    flag("hihat", a.hits & AudioHitHiHat);
    flag("spectralRise", a.hits & AudioHitSpectralRise);
    lua_getfield(L, LUA_REGISTRYINDEX, "bands");
    for (int i = 0; i < FFT_BANDS; ++i) {
      lua_pushnumber(L, a.bands[i]);
      lua_rawseti(L, -2, i+1);
    }
    lua_setfield(L, -2, "bands");
  }
  lua_call(L, 3, 0);
  return 0;
}
}
