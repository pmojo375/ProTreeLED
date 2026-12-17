#pragma once
#include <stdint.h>

void setupRingCalibration();
bool previewCalibration();
int copySideEnds(uint16_t* destination);
int copyMeasuredEnds(uint16_t* destination);

void drawSideEffect(bool zipper, uint32_t elapsedMs, bool entering = false);
