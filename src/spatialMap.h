#pragma once
#include "audioAnalysis.h"
#include <stdint.h>

#include "spatialEffects.h"
#include "liquidSlosh.h"
#include "spatialRotation.h"
using EffectLook = SpatialRotation::EffectLook;
void setupSpatialMap();
bool showScanLed();
void renderSpatial(int mode, const AudioFrame &audio, uint32_t elapsed);
// LED task only: refresh once before rendering; point lookups use that snapshot.
void refreshRenderMap();
const SpatialPoint* renderMapPoints();
extern int rotatingSegmentCount;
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

struct SloshConfig {
  int fill;       // 15..85 (%)
  int viscosity;  // 0..100 (%)
  int gain;       // 20..200 (%)
  int style;      // 0..4
};
void updateSloshMotion(float gx, float gy, float gz, float ax, float ay, float az, float yawRate);
void triggerSloshImpulse(float ax, float ay, float az, float swirl);
void setSloshConfig(int fill, int viscosity, int gain, int style);
SloshConfig getSloshConfig();
SloshInput readSnowMotion();
