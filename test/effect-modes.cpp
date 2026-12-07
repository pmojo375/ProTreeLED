#include "effectModes.h"
#include <cassert>
int main() {
  static_assert(EffectModes::kCount == 38, "stable mode IDs");
  static_assert(EffectModes::kLegacySpatialSettingsCount == 35, "preserve flash layout");
  for (int id = -1; id <= 38; ++id) {
    assert(EffectModes::valid(id) == (id >= 0 && id <= 37));
    assert(EffectModes::spatial(id) == (id >= 25 && id <= 34));
    assert(EffectModes::audioLab(id) == (id >= 35 && id <= 37));
    assert(EffectModes::needsRingMap(id) == ((id >= 10 && id <= 16) || (id >= 21 && id <= 24)));
    assert(EffectModes::supportsBackgroundOverlay(id) == ((id >= 9 && id <= 13) || id == 15 || (id >= 17 && id <= 22)));
  }
}
