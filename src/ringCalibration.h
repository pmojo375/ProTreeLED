#pragma once
#include <stdint.h>

void setupRingCalibration();
bool previewCalibration();
int copyMeasuredEnds(uint16_t* destination);

void drawSideEffect(bool zipper, uint32_t elapsedMs, bool entering = false);
