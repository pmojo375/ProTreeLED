#include "effectModes.h"
#include <cassert>
#include <cstring>
int main() {
  static_assert(EffectModes::kCount == 43, "stable mode IDs");
  static_assert(EffectModes::kLegacySpatialSettingsCount == 35, "preserve flash layout");
  for (int id = 0; id < EffectModes::kCount; ++id) {
    const auto& d = EffectModes::descriptors[id];
    assert(d.name && std::strlen(d.name) > 0);
    assert((d.mapping == EffectModes::Mapping::Required) == EffectModes::spatial(id));
    if (d.fallback != EffectModes::Fallback::Standard)
      assert(d.mapping == EffectModes::Mapping::Optional);
    for (int j = 0; j < id; ++j)
      assert(std::strcmp(d.name, EffectModes::descriptors[j].name) != 0);
  }
  for (int id = -1; id <= 43; ++id) {
    assert(EffectModes::valid(id) == (id >= 0 && id <= 42));
    assert(EffectModes::spatial(id) == ((id >= 25 && id <= 34) || (id >= 38 && id <= 42)));
    assert(EffectModes::audioLab(id) == (id >= 35 && id <= 37));
    assert(EffectModes::usesAudio(id) == ((id >= 18 && id <= 20) || id == 22 || id == 29 || (id >= 35 && id <= 37) || id == 39));
    assert(EffectModes::needsRingMap(id) == ((id >= 10 && id <= 16) || (id >= 21 && id <= 24)));
    assert(EffectModes::supportsBackgroundOverlay(id) == ((id >= 9 && id <= 13) || id == 15 || (id >= 17 && id <= 22)));
  }
}
