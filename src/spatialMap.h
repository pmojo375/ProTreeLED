#pragma once
#include "audioAnalysis.h"
#include <stdint.h>

#include "spatialEffects.h"
void setupSpatialMap();
bool showScanLed();
void renderSpatial(int mode, const AudioFrame &audio, uint32_t elapsed);
// Snapshot API for consumers outside the spatial renderer.
bool spatialPoint(int index, SpatialPoint &point);
void recordSpatialFrame(uint32_t duration);
