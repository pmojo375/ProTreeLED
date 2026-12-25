#pragma once
namespace EffectModes {
constexpr int kCount = 51;
constexpr int kLegacySpatialSettingsCount = 35;
constexpr bool valid(int id) { return id >= 0 && id < kCount; }
constexpr bool spatial(int id) { return (id >= 25 && id <= 34) || (id >= 38 && id <= 43); }
constexpr bool volumetric(int id) { return id >= 38 && id <= 42; }
constexpr bool audioLab(int id) { return id >= 35 && id <= 37; }
constexpr bool usesAudio(int id) {
  return (id >= 18 && id <= 20) || id == 22 || id == 29 || audioLab(id) || id == 39;
}
constexpr bool needsRingMap(int id) { return (id >= 10 && id <= 16) || (id >= 21 && id <= 24); }
constexpr bool supportsBackgroundOverlay(int id) { return (id >= 9 && id <= 13) || (id >= 15 && id <= 15) || (id >= 17 && id <= 22); }
// Stable IDs index this table; names and mapping capabilities are sent to the browser.
enum class Mapping { None, Optional, Required };
enum class Fallback { Standard, Ring, Side };
struct Descriptor { const char* name; Mapping mapping; Fallback fallback; };
constexpr Descriptor descriptors[] = {
  {"Normal", Mapping::None, Fallback::Standard}, // 0
  {"Color Waves", Mapping::None, Fallback::Standard}, // 1
  {"Twinkling Stars", Mapping::None, Fallback::Standard}, // 2
  {"Candy Cane", Mapping::Optional, Fallback::Standard}, // 3
  {"Rising Sparkles", Mapping::Optional, Fallback::Standard}, // 4
  {"Twinkle Fox", Mapping::None, Fallback::Standard}, // 5
  {"Fire", Mapping::Optional, Fallback::Standard}, // 6
  {"Set Range", Mapping::None, Fallback::Standard}, // 7
  {"Group Test", Mapping::None, Fallback::Standard}, // 8
  {"Aurora Borealis", Mapping::Optional, Fallback::Standard}, // 9
  {"Spiral Rings", Mapping::Optional, Fallback::Ring}, // 10
  {"Expanding Rings", Mapping::Optional, Fallback::Ring}, // 11
  {"Chasing Rings", Mapping::Optional, Fallback::Ring}, // 12
  {"Gradient Rings", Mapping::Optional, Fallback::Ring}, // 13
  {"Twinkling Rings", Mapping::Optional, Fallback::Ring}, // 14
  {"Wave Rings", Mapping::Optional, Fallback::Ring}, // 15
  {"Single Ring Test", Mapping::None, Fallback::Standard}, // 16
  {"Breathing", Mapping::None, Fallback::Standard}, // 17
  {"Audio Amplitude", Mapping::Optional, Fallback::Standard}, // 18
  {"FFT Equalizer", Mapping::Optional, Fallback::Standard}, // 19
  {"Audio Color Spectrum", Mapping::Optional, Fallback::Standard}, // 20
  {"Snowfall", Mapping::Optional, Fallback::Ring}, // 21
  {"Bass Ripples", Mapping::Optional, Fallback::Ring}, // 22
  {"Side Swap", Mapping::Optional, Fallback::Side}, // 23
  {"Zipper Chase", Mapping::Optional, Fallback::Side}, // 24
  {"Double Helix", Mapping::Required, Fallback::Standard}, // 25
  {"Rotating Plane", Mapping::Required, Fallback::Standard}, // 26
  {"Spatial Snowfall", Mapping::Required, Fallback::Standard}, // 27
  {"Spatial Fireworks", Mapping::Required, Fallback::Standard}, // 28
  {"Audio Shockwave", Mapping::Required, Fallback::Standard}, // 29
  {"Windy", Mapping::Required, Fallback::Standard}, // 30
  {"Tornado", Mapping::Required, Fallback::Standard}, // 31
  {"Rain", Mapping::Required, Fallback::Standard}, // 32
  {"Rotating Segments", Mapping::Required, Fallback::Standard}, // 33
  {"Vertical Pulse", Mapping::Required, Fallback::Standard}, // 34
  {"Audio Playground", Mapping::Optional, Fallback::Standard}, // 35
  {"Music Reactor", Mapping::Optional, Fallback::Standard}, // 36
  {"Spectrum Aurora", Mapping::Optional, Fallback::Standard}, // 37
  {"Orbital Energy", Mapping::Required, Fallback::Standard}, // 38
  {"Liquid Fill", Mapping::Required, Fallback::Standard}, // 39
  {"Gravity Well", Mapping::Required, Fallback::Standard}, // 40
  {"Lightning Storm", Mapping::Required, Fallback::Standard}, // 41
  {"Lava Lamp", Mapping::Required, Fallback::Standard}, // 42
  {"Liquid Slosh", Mapping::Required, Fallback::Standard}, // 43
  {"Show Off", Mapping::Optional, Fallback::Standard}, // 44
  {"Interactive Snow Globe", Mapping::Optional, Fallback::Standard}, // 45
  {"Christmas Tree Ignition", Mapping::Optional, Fallback::Standard}, // 46
  {"Interactive Magic Wand", Mapping::Optional, Fallback::Standard}, // 47
  {"Frozen Christmas", Mapping::Optional, Fallback::Standard}, // 48
  {"Show Director", Mapping::Optional, Fallback::Standard}, // 49
  {"Blizzard", Mapping::Optional, Fallback::Standard}, // 50
};
static_assert(sizeof(descriptors)/sizeof(descriptors[0]) == kCount, "Every effect needs metadata");
}
