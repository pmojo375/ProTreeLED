#pragma once
#include <Arduino.h>
#include <atomic>
#include "ledFunctions.h"
#include "spatialMap.h"

extern std::atomic<int> labEngine, labLayers, labGain, labDecay, labSpeed;
void setupAudioLab();
void renderAudioLab(int selected, const AudioFrame& legacy, uint32_t elapsed, bool entering);

void loadAudioLabEngine();
void saveAudioLabEngine(int engine);
AudioFrame nativeLabFrame();
