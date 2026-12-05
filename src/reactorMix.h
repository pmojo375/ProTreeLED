#pragma once
#include <atomic>

// IDs also identify the controls in the Music Reactor mix panel.
enum ReactorControl { EnabledLayers, MusicInfluence, AuroraLevel, RingLevel,
                      TrebleLevel, SnareLevel, HatLevel, ReactorControlCount };
struct ReactorSetting {
  const char* key;
  int maximum;
  std::atomic<int> value;
};
extern ReactorSetting reactorMix[ReactorControlCount];
void saveReactorSetting(ReactorControl index, int value);
