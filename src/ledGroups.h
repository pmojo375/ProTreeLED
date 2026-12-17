#pragma once
#include "ledFunctions.h"
#include <bitset>

using LedGroup = std::bitset<NUM_LEDS>;
void copyGroups(LedGroup* snapshot);
