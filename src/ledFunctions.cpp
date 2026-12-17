#include "ledFunctions.h"

// Shared legacy settings and LED buffer. Effects live in dedicated modules.
CRGBArray<NUM_LEDS> leds;

CRGB effectBackgroundColor = CRGB(0, 0, 255);
uint8_t effectBackgroundLevels[EffectModes::kCount] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,5,0,0,0,0,0,0,0,0,22,22,0};

int twinkleSpeed = 4;
int twinkleDensity = 5;
int secondsPerPalette = 30;
int autoSelectBackgroundColor = 0;
int coolLikeIncandescentEn = 1;

// Aurora Borealis Parameters
int auroraSpeed = 3;
int auroraIntensity = 200;
int auroraWaveCount = 3;
int auroraColorRange = 60;

// Ring-based Pattern Parameters
int ringSpeed = 5;
int ringIntensity = 200;
float treeHeight = 84.0; // Tree height in inches (7 feet = 84 inches)
float treeTaperRatio = 0.3; // Top diameter is 30% of bottom diameter (typical tree taper)
int testRingNumber = 20; // Ring number to display for testing (middle ring)
int bottomRingLEDs = 75; // Target LEDs per ring in bottom zone (50-100)
int middleRingLEDs = 20; // Target LEDs per ring in middle zone (~20)
int topRingLEDs = 15; // Target LEDs per ring in top zone (~15)
float topZoneHeight = 0.25; // Height ratio for top zone (0.25 = top 25% of tree)

// Breathing Pattern Parameters
int breathingRate = 30; // Speed of breathing cycle (1-100, higher = faster)
int breathingVariability = 10; // Random variation in timing (0-50)
int breathHoldTime = 20; // Time to hold at peak brightness (0-100, higher = longer hold)

// Audio Visualization Parameters
int audioColorSpeed = 30; // Color shift speed for mode 20 (1-100)
int shockwaveSensitivity = 35;
int audioWaveSpeed = 50; // Wave speed multiplier for mode 20 (1-100)

// Auto Brightness Parameters
bool autoBrightnessEnabled = false; // Enable/disable auto brightness based on amplitude
uint8_t autoBrightnessMinBrightness = 50; // Minimum brightness value (0-255)
uint8_t autoBrightnessMaxBrightness = 255; // Maximum brightness value (0-255)
float autoBrightnessMinAmplitude = 10.0; // Amplitude threshold for minimum brightness
float autoBrightnessMaxAmplitude = 1000.0; // Amplitude threshold for maximum brightness

// Default Colors
CRGB color1 = CRGB::DarkGreen;
CRGB color2 = CRGB::Red;
CRGB color3 = CRGB::Blue;
CRGB color4 = CRGB::WhiteSmoke;

// Default Parameters
bool inc_gHueState = false;
uint8_t fadeAmount = 16;
bool setBrightness = false;
int startRange = 0;
int endRange = NUM_LEDS;

// Helper function that blends one uint8_t toward another by a given amount
void nblendU8TowardU8(uint8_t &cur, const uint8_t target, uint8_t amount)
{
  if (cur == target)
    return;

  if (cur < target)
  {
    uint8_t delta = target - cur;
    delta = scale8_video(delta, amount);
    cur += delta;
  }
  else
  {
    uint8_t delta = cur - target;
    delta = scale8_video(delta, amount);
    cur -= delta;
  }
}

// Blend one CRGB color toward another CRGB color by a given amount.
CRGB fadeTowardColor(CRGB &cur, const CRGB &target, uint8_t amount)
{
  nblendU8TowardU8(cur.red, target.red, amount);
  nblendU8TowardU8(cur.green, target.green, amount);
  nblendU8TowardU8(cur.blue, target.blue, amount);
  return cur;
}

// Fade an entire array of CRGBs toward a given background color by a given amount
void fadeTowardColor(CRGB *L, uint16_t N, const CRGB &bgColor, uint8_t fadeAmount)
{
  for (uint16_t i = 0; i < N; i++)
  {
    fadeTowardColor(L[i], bgColor, fadeAmount);
  }
}
