#pragma once
#include <stdint.h>

void setupRingCalibration();
bool previewCalibration();
int copyMeasuredEnds(uint16_t* destination);
