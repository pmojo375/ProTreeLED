#pragma once
#include "audioAnalysis.h"
#include <stdint.h>

#include "spatialEffects.h"
void setupSpatialMap();
bool showScanLed();
void renderSpatial(int mode, const AudioFrame &audio, uint32_t elapsed);
// Snapshot API for consumers outside the spatial renderer (in the user frame).
bool spatialPoint(int index, SpatialPoint &point);
void recordSpatialFrame(uint32_t duration);

int getGlobalMappingRotation();
void setGlobalMappingRotation(int degrees, bool persist = true);
int getModeBaseRotation(int mode);
void setModeBaseRotation(int mode, int degrees, bool persist = true);
int getModeRotationSpeed(int mode);
void setModeRotationSpeed(int mode, int degPerSec, bool persist = true);
void resetModeRotation(int mode, bool persist = true);
