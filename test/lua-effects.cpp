#include "luaEffect.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
using namespace LuaEffects;

constexpr int count = 500;
static SpatialPoint points[count];
static uint32_t rgb[count];
static int values[maxControls];
static Effect effect;
static AudioFrame audio;
static bool load(const std::string& source) {
  return effect.load(source.data(), source.size(), count);
}
static void script(const char* filename) {
  std::ifstream file(filename);
  std::string source((std::istreambuf_iterator<char>(file)), {});
  if (!load(source)) {
    fprintf(stderr, "%s: %s\n", filename, effect.error());
    abort();
  }
  const auto& info = effect.description();
  for (int i=0; i<info.count; ++i) values[i] = info.controls[i].initial;
}
static void draw(const SpatialPoint* map = points) {
  if (!effect.frame(33, values, audio, map, rgb)) {
    fprintf(stderr, "Render: %s\n", effect.error());
    abort();
  }
}
static void rejects(const std::string& code) {
  assert(!load(code));
  assert(strlen(effect.error()) && !effect.memory());
}

int main() {
  for (int i=0; i<count; ++i) {
    points[i].angle = uint16_t(i * 129);
    points[i].status = i == 12 ? 0 : 2;
    points[i].y = int16_t(10000 * i / (count - 1));
  }
  script("data/rotating-segments.lua");
  assert(!effect.frame(33, values, audio, nullptr, rgb));
  assert(strstr(effect.error(), "map"));
  script("data/rotating-segments.lua");
  const auto& d = effect.description();
  assert(d.needsMap && !d.audio && d.count == 8 && d.controls[0].accepts(8));
  assert(!d.controls[0].accepts(9) && !d.controls[2].accepts(-1));
  assert(d.controls[2].kind == Kind::Toggle && d.controls[4].kind == Kind::Color);
  SpatialEffects native;
  for (int frame=0; frame<160; ++frame) {
    values[0] = 1 + frame % 8;
    values[1] = frame > 140 ? 0 : 35;
    values[2] = frame > 80;
    native.advance(33,33,5,16,0,35,0,values[1],values[2] ? -1 : 1,1,1,1,1,values[0]*2);
    draw();
    for (int i=0; i<count; ++i) {
      const auto levels = native.sample(points[i]);
      assert(rgb[i] == (levels.first ? 0x006400u : levels.second ? 0xff0000u : 0u));
    }
  }
  printf("Rotating Segments: 80000 native comparisons passed, %zu VM bytes\n", effect.memory());
  values[0] = 9;
  assert(!effect.frame(33, values, audio, points, rgb));
  script("data/audio-amplitude.lua");
  assert(d.audio && !d.needsMap);
  draw(nullptr);
  for (auto c : rgb) assert(c == 0);
  audio.level = .4f;
  audio.peakLevel = .8f;
  audio.bass = .8f;
  audio.silent = false;
  draw(nullptr);
  assert(rgb[0] && rgb[199] && !rgb[300] && rgb[399] && !rgb[499]);
  values[1] = 0;
  draw();
  assert(!rgb[399] && rgb[0]);
  audio.level = audio.peakLevel = 1;
  for (int i=0; i<90; ++i) draw();
  assert(rgb[499] && rgb[12]);
  printf("Audio Amplitude: peak, level, map fallback and sustained fill passed, %zu VM bytes\n", effect.memory());

  rejects("return 1");
  rejects("return {name='bad'}");
  rejects("return {name='bad',update=function()end,controls={{key='x',label='X',step=0}}}");
  rejects("return {name='bad',update=function()end,controls={{key='x',label='X'},{key='x',label='Y'}}}");
  rejects("return {name='bad',update=function()end,controls={{key='x',label='X',type='color',default=-1}}}");
  rejects("return {name='bad',update=function()end,controls={{key='x',label='X',type='bad'}}}");
  rejects(std::string(maxSource+1,' '));
  rejects("\033Lua");
  rejects("while true do end");
  assert(strstr(effect.error(), "limit"));
  rejects("local t = 'abcdefghijklmnop' for i=1,20 do t=t..t end");
  assert(strstr(effect.error(), "memory"));
  rejects("return io.open('test')");
  rejects("return " + std::string(300,'(') + "0" + std::string(300,')'));
  for (auto code : {"while true do end", "tree.pixel(501,0)", "tree.pixel(-1,0)", "tree.pixel(1,nil)"}) {
    assert(load(std::string("return {name='test',update=function() ") + code + " end}"));
    assert(!effect.frame(33,values,audio,nullptr,rgb));
    assert(effect.error()[0] && !effect.memory());
  }
  // A new file with an unfamiliar key works without any firmware registration.
  assert(load(R"(return {name="New", audio=true, controls={{key="unseen",label="New value",step=5}},
    update=function(dt,p,a)
      if a.kick and a.bands[16] > 0 and dt > 0 then tree.fill(p.unseen) end
    end})"));
  audio.hits = AudioHitKick;
  audio.bands[15] = .5f;
  assert(!d.controls[0].accepts(2));
  values[0] = 75;
  draw();
  for (auto c : rgb) assert(c == 75);
  effect.close();
  puts("Lua limits, metadata validation and error recovery passed");
}
