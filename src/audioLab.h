#pragma once
#include <atomic>
#include "audioAnalysis.h"

extern std::atomic<int> labEngine, labEngineChoice, labLayers, labGain, labDecay, labSpeed;
void loadAudioLabEngine();
void saveAudioLabEngine(int engine);
void setupAudioLab();
void feedAudioLab(const int32_t* words, unsigned count);
void renderAudioLab(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering);
