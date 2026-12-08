#pragma once
#include <atomic>
#include "audioAnalysis.h"

extern std::atomic<int> labLayers, labGain, labDecay, labSpeed;
void loadAudioLabSettings();
void renderAudioLab(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering);
