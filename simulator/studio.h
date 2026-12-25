#pragma once
#include "ledFunctions.h"
#include "spatialMap.h"

// Desktop-only slot. It never indexes firmware settings arrays.
constexpr int customMode = EffectModes::kCount;
void renderCustom(const SpatialPoint* points, const AudioFrame& audio,
                  uint32_t elapsedMs, bool entering);
extern bool simulateMotion;
void describeModes();
bool readSettings(int mode, const int32_t* input = nullptr, int count = 0);
