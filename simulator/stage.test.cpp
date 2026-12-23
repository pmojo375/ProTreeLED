// Direct tests for frame state that cannot be driven from a prerecorded take.
#include "stageSpace.h"
#include "spatialMap.h"
#include "fl/stl/chrono.h"
#include <cassert>
#include <cstring>
#include <cstdio>

const int32_t* inputBlock;
uint64_t simulationUs = 100000;
void recordMicBlock(const int32_t*, unsigned) {
}
static SpatialPoint map[NUM_LEDS]{};
const SpatialPoint* renderMapPoints() {
  return map;
}
bool spatialPoint(int i, SpatialPoint& p) {
  if (i < 0 || i >= NUM_LEDS)
    return false;
  p = map[i];
  return p.valid();
}

using namespace Stage;
static AudioFrame audio{};
void tick(int mode, int ms = 33, bool enter = false) {
  simulationUs += ms * 1000;
  frame(mode, audio, ms, enter);
}
int energy(int begin = 0, int end = NUM_LEDS) {
  int total = 0;
  for (int i = begin; i < end; i++)
    total += leds[i].r + leds[i].g + leds[i].b;
  return total;
}
void geometry() {
  for (int i = 0; i < 11; i++)
    map[i] = {int16_t(100 * i), 5000, 2000, 2, 255, 0, 0};
  map[2].status = 0;
  prepare(map);
  assert(placed == 10 && fabsf(points[1].p.y - .5f) < .0001f);
  assert(neighbors[0][0] == 1 && neighbors[0][1] == 3 && neighbors[0][7] == 9);
  assert(neighbors[10][0] == 9);
  prepare(nullptr);
  assert(placed == NUM_LEDS);
}
void globeInput() {
  auto s = defaults(Globe);
  s[Reveal] = Instant;
  configure(s);
  tick(Globe, 33, true);
  for (int n = 0; n < 200; n++)
    tick(Globe);
  assert(energy(0, 80) > energy(420, 500) * 3);
  int before = energy(140, 400);
  triggerSloshImpulse(0, 2.6f, 0, 3.f);
  for (int n = 0; n < 15; n++)
    tick(Globe);
  assert(energy(140, 400) > before * 1.1f);
  for (int n = 0; n < 230; n++) {
    updateSloshMotion(0, 1, 0, 0, 0, 0, 0);
    tick(Globe);
  }
  assert(energy(420, 500) > energy(0, 80) * 3);
}
void wandInput() {
  auto s = defaults(Wand);
  s[P3] = s[P5] = s[P1] = 0;
  s[Reveal] = Instant;
  configure(s);
  tick(Wand, 33, true);
  assert(!energy());
  assert(!touch({5, Down, 0, .5f, 0}) && !touch({0, Move, NAN, .5f, 0}));
  touch({0, Down, 0, .24f, 0});
  tick(Wand);
  int uncharged = energy();
  assert(uncharged && !energy(350, 500));
  for (int i = 0; i < 45; i++) {
    touch({0, Move, 0, .24f, 0});
    tick(Wand);
  }
  assert(energy() > uncharged * 2);
  touch({0, Up, 0, .24f, 0});
  for (int i = 0; i < 12; i++)
    tick(Wand);
  assert(energy(320, 500) > 0);
  for (int i = 0; i < 45; i++)
    tick(Wand);
  assert(!energy());
  touch({0, Down, 0, .12f, 0});
  touch({0, Up, 0, .12f, 2.4f});
  for (int i = 0; i < 14; i++)
    tick(Wand);
  assert(energy(350, 500) > 0);
  tick(Wand, 33, true);
  touch({0, Down, 0, .32f, 0});
  touch({1, Down, 0, .8f, 0});
  tick(Wand);
  assert(energy(100, 200) && energy(375, 450));
  for (int i = 0; i < 12; i++) {
    touch({0, Move, 0, .58f, 0});
    touch({1, Move, 0, .58f, 0});
    tick(Wand);
  }
  assert(energy(0, 160) > 0); // collision expanding beyond either orb
}
void director() {
  Show show{};
  show.count = 2;
  for (int i = 0; i < 2; i++) {
    auto& s = show.steps[i];
    s = defaults(7);
    s[Seconds] = 2;
    s[Primary] = i ? 0x0000ff : 0xff0000;
    s[Reveal] = Instant;
  }
  for (int kind = Instant; kind <= Spiral; kind++) {
    show.steps[1][Reveal] = kind;
    load(show);
    command(Play);
    tick(Director, 33, true);
    assert(leds[0].r == 255);
    tick(Director, 170);
    command(Pause);
    tick(Director, 2500);
    assert(status().elapsed == 170 && status().paused && leds[0].r == 255);
    command(Resume);
    tick(Director, 1830);
    assert(status().index == 1 && !status().paused && status().elapsed == 0);
    assert(leds[0].r == (kind ? 255 : 0));
    tick(Director, 400);
    int sum = 0;
    for (int i = 0; i < NUM_LEDS; i++)
      sum += leds[i].r;
    if (kind)
      assert(sum > 0 && sum < 255 * NUM_LEDS);
    tick(Director, 400);
    assert(leds[0].b == 255 && leds[0].r == 0);
    tick(Director, 1300);
    assert(status().finished);
    command(Restart);
    tick(Director);
    assert(status().index == 0 && !status().finished);
    command(Next);
    tick(Director);
    assert(status().index == 1);
  }
  show.shuffle = show.loop = 1;
  load(show);
  command(Play);
  tick(Director);
  int first = status().index;
  tick(Director, 2010);
  assert(status().index != first && status().elapsed == 10);
  tick(Director, 2000);
  assert(!status().finished);
  command(Stop);
  assert(RuntimeSettings::frame().mode == 0);
}
void overlayIsolation() {
  // Glitter preserves its incoming framebuffer when fade is zero.
  fadeAmount = 0;
  auto s = defaults(0);
  s[Reveal] = Instant;
  s[Layers] = Shock;
  configure(s);
  tick(0, 33, true);
  assert(needsAudio());
  audio.silent = false;
  audio.hits = AudioHitKick;
  tick(0);
  audio.hits = 0;
  for (int n = 0; n < 12; n++)
    tick(0);
  const int on = energy();
  s[Layers] = 0;
  configure(s);
  tick(0);
  assert(!needsAudio() && on > energy());
}
int main() {
  fl::inject_time_provider([] { return uint32_t(simulationUs / 1000); });
  geometry();
  globeInput();
  wandInput();
  director();
  overlayIsolation();
  puts("Stage input, geometry, transitions, playback and layer tests passed.");
}
