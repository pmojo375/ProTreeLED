#pragma once
#include "audioAnalysis.h"
#include <stdint.h>

#include "spatialEffects.h"
#include "spatialRotation.h"
using EffectLook = SpatialRotation::EffectLook;
void setupSpatialMap();
bool showScanLed();
void renderSpatial(int mode, const AudioFrame &audio, uint32_t elapsed);
// LED task only: refresh once before rendering; point lookups use that snapshot.
void refreshRenderMap();
bool spatialPoint(int index, SpatialPoint &point);
void recordSpatialFrame(uint32_t duration);

int getGlobalMappingRotation();
void setGlobalMappingRotation(int degrees, bool persist = true);
int getModeBaseRotation(int mode);
void setModeBaseRotation(int mode, int degrees, bool persist = true);
int getModeRotationSpeed(int mode);
void setModeRotationSpeed(int mode, int degPerSec, bool persist = true);
void resetModeRotation(int mode, bool persist = true);
EffectLook getEffectLook(int mode);
void setEffectField(int mode, const char *field, int value, bool persist = true);
