#pragma once
#include <atomic>

// IDs also identify the controls in the Music Reactor / Audio Lab panel.
enum ReactorControl {
  EnabledLayers,
  MusicInfluence,
  AuroraLevel,
  RingLevel,
  TrebleLevel,
  SnareLevel,
  HatLevel,
  ReactorStyle,
  ReactorContrast,
  ReactorBpmSync,
  ReactorColorJump,
  ReactorDropImpact,
  ReactorStrobe,
  ReactorVocalGlow,
  ReactorSparkle,
  ReactorCrescendo,
  ReactorBackbeat,
  ReactorIdleDelay,
  ReactorShowLead,
  ReactorControlCount
};
struct ReactorSetting {
  const char* key;
  int maximum;
  std::atomic<int> value;
};
extern ReactorSetting reactorMix[ReactorControlCount];
void saveReactorSetting(ReactorControl index, int value);
void saveReactorPreset(const int* values, const bool* present);
