#pragma once
#include <stdint.h>

namespace ShowOff {
// Absolute cue times keep playback and the simulator's chapter buttons in sync.
enum class Scene { Embers, Ribbons, Fans, Mirrors, Lift, Fireworks, Chase, Finale, Snow };
struct Cue {
  unsigned start;   // seconds
  float fadeIn;     // seconds of overlap with the preceding scene
  Scene scene;
  const char* name;
};
constexpr Cue score[] = {
    { 0, 0.f,  Scene::Embers,    "First light"},
    { 8, .8f,  Scene::Ribbons,   "Twin ribbons"},
    {16, .6f,  Scene::Fans,      "Northern lights"},
    {24, .25f, Scene::Mirrors,   "Mirror drums"},
    {32, .4f,  Scene::Lift,      "Liftoff"},
    {36, 0.f,  Scene::Fireworks, "Fireworks"},
    {44, .35f, Scene::Chase,     "Color chase"},
    {52, 0.f,  Scene::Finale,    "Finale"},
    {56, .55f, Scene::Snow,      "Golden snow"},
};
constexpr unsigned duration = 60;

void render(uint32_t positionMs, uint8_t flashLevel);
} // namespace ShowOff
