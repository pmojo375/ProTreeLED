#pragma once
namespace EffectModes {
constexpr int kCount = 38;
constexpr int kLegacySpatialSettingsCount = 35;
constexpr bool valid(int id) { return id >= 0 && id < kCount; }
constexpr bool spatial(int id) { return id >= 25 && id <= 34; }
constexpr bool audioLab(int id) { return id >= 35 && id <= 37; }
constexpr bool needsRingMap(int id) { return (id >= 10 && id <= 16) || (id >= 21 && id <= 24); }
constexpr bool supportsBackgroundOverlay(int id) { return (id >= 9 && id <= 13) || id == 15 || (id >= 17 && id <= 22); }
}
