#include "ringCalibration.h"
#include "spatialMap.h"
#include "spatialRotation.h"
#include <ledFunctions.h>
#include <atomic>
#include <math.h>

namespace {
float motionFrames(uint32_t elapsedMs) {
  return (elapsedMs * 30.0f / 1000.0f) * (ringSpeed / 5.0f);
}
float effectDirection(int mode) {
  return getEffectLook(mode).direction < 0 ? -1.0f : 1.0f;
}
} // namespace

CRGBPalette16 currentPalette = RainbowColors_p;
//CRGB leds[NUM_LEDS];
CRGBArray<NUM_LEDS> leds;

CRGB effectBackgroundColor = CRGB(0, 0, 255);
uint8_t effectBackgroundLevels[35] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,5,0,0,0,0,0,0,0,0,22,22,0};
CRGB gBackgroundColor = CRGB::Black; 
bool gReverseDirection = false;
CRGBPalette16 gPal = HeatColors_p;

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
float audioMinAmplitude = 80.0; // Minimum amplitude threshold
float audioMaxAmplitude = 1500.0; // Maximum amplitude threshold
float audioSmoothing = 0.7; // Smoothing factor (0.0-1.0, higher = more smoothing)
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
int fpsVariability = 0;
int fps = 30;
bool inc_gHueState = false;
uint8_t fadeAmount = 16;
int mode = 0;
bool setBrightness = false;
uint8_t brightness = 255;
CRGBPalette16 gCurrentPalette = RainbowColors_p;
CRGBPalette16 gTargetPalette = RainbowColors_p;
int startRange = 0;
int endRange = NUM_LEDS;

void Fire2012WithPalette(uint32_t elapsedMs, bool entering) {
// Array of temperature readings at each simulation cell
  static uint8_t heat[NUM_LEDS];
  const EffectLook look = getEffectLook(6);
  const float dir = effectDirection(6);
  gReverseDirection = dir < 0;
  static SpatialRotation::RotationTracker rot;
  const float rad = rot.advance(elapsedMs, float(getModeBaseRotation(6)),
      float(getModeRotationSpeed(6)) * dir, entering) * SpatialRotation::kDegToRad;
  const float cosR = cosf(rad), sinR = sinf(rad);
  const float turb = look.turbulence / 40.0f;
  const float widthMul = fmaxf(0.25f, look.width / 16.0f);

  // Run the classic heat step once per 30 fps frame so FPS does not change the rise.
  static float simDebt = 0;
  simDebt += motionFrames(elapsedMs);
  int steps = int(simDebt);
  if (steps > 3) steps = 3;
  simDebt -= steps;
  const int coolMax = int((((COOLING * 10) / NUM_LEDS) + 2) *
                          (45.0f / fmaxf(1.0f, float(look.persistence))));
  const uint8_t sparking = uint8_t(constrain(SPARKING * look.density / 100, 0, 255));
  for (int step = 0; step < steps; ++step) {
    for (int i = 0; i < NUM_LEDS; i++)
      heat[i] = qsub8(heat[i], random8(0, max(1, coolMax) + 1));
    for (int k = NUM_LEDS - 1; k >= 2; k--)
      heat[k] = (heat[k - 1] + heat[k - 2] + heat[k - 2]) / 3;
    if (random8() < sparking) {
      int y = random8(7);
      heat[y] = qadd8(heat[y], random8(160, 255));
    }
  }

    // Step 4.  Map from heat cells to LED colors
    for( int j = 0; j < NUM_LEDS; j++) {
      uint8_t colorindex = scale8(heat[j], 240);
      CRGB color = ColorFromPalette( gPal, colorindex);
      color.nscale8(look.intensity);
      int pixelnumber = gReverseDirection ? (NUM_LEDS - 1) - j : j;
      leds[pixelnumber] = color;
    }

    static uint32_t lastFireMs = millis();
    static uint32_t fireTravel = 0;
    static uint32_t fireRemainder = 0;
    const uint32_t now = millis();
    const uint32_t dt = min(now - lastFireMs, uint32_t(100));
    lastFireMs = now;
    // Fixed-point advection. At the default speed this is one noise cell
    // about every 0.4 seconds; the speed slider scales that rate.
    fireRemainder += dt * (250 + ringSpeed * 80);
    fireTravel += fireRemainder / 1000;
    fireRemainder %= 1000;
    const uint16_t travel = uint16_t(fireTravel);
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        if (!spatialPoint(i, p)) continue;
        const float y = constrain(dir < 0 ? 1.f - p.height() : p.height(), 0.f, 1.f);
        const float px = p.x / 10000.0f, pz = p.z / 10000.0f;
        const float rx = px * cosR - pz * sinR;
        const float rz = px * sinR + pz * cosR;
        const uint16_t x = uint16_t(16000 + int32_t(lroundf(rx * 1800)));
        const uint16_t z = uint16_t(24000 + int32_t(lroundf(rz * 1800)));
        const uint16_t vertical = uint16_t(12000 + int(y * 1850) - travel);
        const float base = inoise8(x / 2, z / 2, uint16_t(travel / 3)) / 255.f;
        const float noise = inoise8(x, vertical, z) / 255.f;
        const float detail = inoise8(uint16_t(x * 2), uint16_t(vertical * 2), uint16_t(z * 2)) / 255.f;
        // Broad hot coals, narrowing flame tongues and a dark upper region.
        // Width 16 keeps this height; the width slider scales it.
        const float flameHeight = (.55f + 1.0f * base) * widthMul;
        const float envelope = constrain(1.f - y / flameHeight, 0.f, 1.f);
        const float noisy = constrain((noise - .30f) * 2.3f, 0.f, 1.f);
        float tongue = constrain(noisy * turb + 0.62f * (1.f - fminf(turb, 1.f)), 0.f, 1.f);
        if (look.density < 100)
          tongue *= 0.35f + 0.65f * (look.density / 100.f);
        const float coal = constrain(1.f - y / (.16f * widthMul), 0.f, 1.f);
        const float hot = fmaxf(coal * (.70f + .30f * detail),
            envelope * (.30f + .70f * tongue) * 1.65f);
        const uint8_t temperature = uint8_t(constrain(hot, 0.f, 1.f) * 255);
        CRGB flame = HeatColor(temperature);
        flame.nscale8(look.intensity);
        CRGB bg = color1;
        bg.nscale8(look.background);
        leds[i] = bg + flame;
    }

}

void drawTwinkles( CRGBSet& L)
{
  // "PRNG16" is the pseudorandom number generator
  // It MUST be reset to the same starting value each time
  // this function is called, so that the sequence of 'random'
  // numbers that it generates is (paradoxically) stable.
  uint16_t PRNG16 = 11337;
  
  uint32_t clock32 = millis();

  // Set up the background color, "bg".
  // if AUTO_SELECT_BACKGROUND_COLOR == 1, and the first two colors of
  // the current palette are identical, then a deeply faded version of
  // that color is used for the background color
  CRGB bg;
  if( (autoSelectBackgroundColor == 1) &&
      (gCurrentPalette[0] == gCurrentPalette[1] )) {
    bg = gCurrentPalette[0];
    uint8_t bglight = bg.getAverageLight();
    if( bglight > 64) {
      bg.nscale8_video( 16); // very bright, so scale to 1/16th
    } else if( bglight > 16) {
      bg.nscale8_video( 64); // not that bright, so scale to 1/4th
    } else {
      bg.nscale8_video( 86); // dim, scale to 1/3rd.
    }
  } else {
    bg = gBackgroundColor; // just use the explicitly defined background color
  }
  bg.nscale8(getEffectLook(5).background);

  uint8_t backgroundBrightness = bg.getAverageLight();
  
  for( CRGB& pixel: L) {
    PRNG16 = (uint16_t)(PRNG16 * 2053) + 1384; // next 'random' number
    uint16_t myclockoffset16= PRNG16; // use that number as clock offset
    PRNG16 = (uint16_t)(PRNG16 * 2053) + 1384; // next 'random' number
    // use that number as clock speed adjustment factor (in 8ths, from 8/8ths to 23/8ths)
    uint8_t myspeedmultiplierQ5_3 =  ((((PRNG16 & 0xFF)>>4) + (PRNG16 & 0x0F)) & 0x0F) + 0x08;
    uint32_t myclock30 = (uint32_t)((clock32 * myspeedmultiplierQ5_3) >> 3) + myclockoffset16;
    uint8_t  myunique8 = PRNG16 >> 8; // get 'salt' value for this pixel

    // We now have the adjusted 'clock' for this pixel, now we call
    // the function that computes what color the pixel should be based
    // on the "brightness = f( time )" idea.
    CRGB c = computeOneTwinkle( myclock30, myunique8);

    uint8_t cbright = c.getAverageLight();
    int16_t deltabright = cbright - backgroundBrightness;
    if( deltabright >= 32 || (!bg)) {
      // If the new pixel is significantly brighter than the background color, 
      // use the new color.
      pixel = c;
    } else if( deltabright > 0 ) {
      // If the new pixel is just slightly brighter than the background color,
      // mix a blend of the new color and the background color
      pixel = blend( bg, c, deltabright * 8);
    } else { 
      // if the new pixel is not at all brighter than the background color,
      // just use the background color.
      pixel = bg;
    }
  }
}

CRGB computeOneTwinkle( uint32_t ms, uint8_t salt)
{
  uint16_t ticks = ms >> (8-twinkleSpeed);
  uint8_t fastcycle8 = ticks;
  uint16_t slowcycle16 = (ticks >> 8) + salt;
  slowcycle16 += sin8( slowcycle16);
  slowcycle16 =  (slowcycle16 * 2053) + 1384;
  uint8_t slowcycle8 = (slowcycle16 & 0xFF) + (slowcycle16 >> 8);
  
  uint8_t bright = 0;
  if( ((slowcycle8 & 0x0E)/2) < twinkleDensity) {
    bright = attackDecayWave8( fastcycle8);
  }

  uint8_t hue = slowcycle8 - salt;
  CRGB c;
  if( bright > 0) {
    c = ColorFromPalette( gCurrentPalette, hue, bright, NOBLEND);
    if( coolLikeIncandescentEn == 1 ) {
      coolLikeIncandescent( c, fastcycle8);
    }
  } else {
    c = CRGB::Black;
  }
  return c;
}

uint8_t attackDecayWave8( uint8_t i)
{
  if( i < 86) {
    return i * 3;
  } else {
    i -= 86;
    return 255 - (i + (i/2));
  }
}

void coolLikeIncandescent( CRGB& c, uint8_t phase)
{
  if( phase < 128) return;

  uint8_t cooling = (phase - 128) >> 4;
  c.g = qsub8( c.g, cooling);
  c.b = qsub8( c.b, cooling * 2);
}

// A mostly red palette with green accents and white trim.
// "CRGB::Gray" is used as white to keep the brightness more uniform.
const TProgmemRGBPalette16 RedGreenWhite_p FL_PROGMEM =
{  CRGB::Red, CRGB::Red, CRGB::Red, CRGB::Red, 
   CRGB::Red, CRGB::Red, CRGB::Red, CRGB::Red, 
   CRGB::Red, CRGB::Red, CRGB::Gray, CRGB::Gray, 
   CRGB::Green, CRGB::Green, CRGB::Green, CRGB::Green };

// A mostly (dark) green palette with red berries.
#define Holly_Green 0x00580c
#define Holly_Red   0xB00402
const TProgmemRGBPalette16 Holly_p FL_PROGMEM =
{  Holly_Green, Holly_Green, Holly_Green, Holly_Green, 
   Holly_Green, Holly_Green, Holly_Green, Holly_Green, 
   Holly_Green, Holly_Green, Holly_Green, Holly_Green, 
   Holly_Green, Holly_Green, Holly_Green, Holly_Red 
};

// A red and white striped palette
// "CRGB::Gray" is used as white to keep the brightness more uniform.
const TProgmemRGBPalette16 RedWhite_p FL_PROGMEM =
{  CRGB::Red,  CRGB::Red,  CRGB::Red,  CRGB::Red, 
   CRGB::Gray, CRGB::Gray, CRGB::Gray, CRGB::Gray,
   CRGB::Red,  CRGB::Red,  CRGB::Red,  CRGB::Red, 
   CRGB::Gray, CRGB::Gray, CRGB::Gray, CRGB::Gray };

// A mostly blue palette with white accents.
// "CRGB::Gray" is used as white to keep the brightness more uniform.
const TProgmemRGBPalette16 BlueWhite_p FL_PROGMEM =
{  CRGB::Blue, CRGB::Blue, CRGB::Blue, CRGB::Blue, 
   CRGB::Blue, CRGB::Blue, CRGB::Blue, CRGB::Blue, 
   CRGB::Blue, CRGB::Blue, CRGB::Blue, CRGB::Blue, 
   CRGB::Blue, CRGB::Gray, CRGB::Gray, CRGB::Gray };

// A pure "fairy light" palette with some brightness variations
#define HALFFAIRY ((CRGB::FairyLight & 0xFEFEFE) / 2)
#define QUARTERFAIRY ((CRGB::FairyLight & 0xFCFCFC) / 4)
const TProgmemRGBPalette16 FairyLight_p FL_PROGMEM =
{  CRGB::FairyLight, CRGB::FairyLight, CRGB::FairyLight, CRGB::FairyLight, 
   HALFFAIRY,        HALFFAIRY,        CRGB::FairyLight, CRGB::FairyLight, 
   QUARTERFAIRY,     QUARTERFAIRY,     CRGB::FairyLight, CRGB::FairyLight, 
   CRGB::FairyLight, CRGB::FairyLight, CRGB::FairyLight, CRGB::FairyLight };

// A palette of soft snowflakes with the occasional bright one
const TProgmemRGBPalette16 Snow_p FL_PROGMEM =
{  0x304048, 0x304048, 0x304048, 0x304048,
   0x304048, 0x304048, 0x304048, 0x304048,
   0x304048, 0x304048, 0x304048, 0x304048,
   0x304048, 0x304048, 0x304048, 0xE0F0FF };

// A palette reminiscent of large 'old-school' C9-size tree lights
// in the five classic colors: red, orange, green, blue, and white.
#define C9_Red    0xB80400
#define C9_Orange 0x902C02
#define C9_Green  0x046002
#define C9_Blue   0x070758
#define C9_White  0x606820
const TProgmemRGBPalette16 RetroC9_p FL_PROGMEM =
{  C9_Red,    C9_Orange, C9_Red,    C9_Orange,
   C9_Orange, C9_Red,    C9_Orange, C9_Red,
   C9_Green,  C9_Green,  C9_Green,  C9_Green,
   C9_Blue,   C9_Blue,   C9_Blue,
   C9_White
};

// A cold, icy pale blue palette
#define Ice_Blue1 0x0C1040
#define Ice_Blue2 0x182080
#define Ice_Blue3 0x5080C0
const TProgmemRGBPalette16 Ice_p FL_PROGMEM =
{
  Ice_Blue1, Ice_Blue1, Ice_Blue1, Ice_Blue1,
  Ice_Blue1, Ice_Blue1, Ice_Blue1, Ice_Blue1,
  Ice_Blue1, Ice_Blue1, Ice_Blue1, Ice_Blue1,
  Ice_Blue2, Ice_Blue2, Ice_Blue2, Ice_Blue3
};

// Add or remove palette names from this list to control which color
// palettes are used, and in what order.
const TProgmemRGBPalette16* ActivePaletteList[] = {
  &RetroC9_p,
  &BlueWhite_p,
  &RainbowColors_p,
  &FairyLight_p,
  &RedGreenWhite_p,
  &PartyColors_p,
  &RedWhite_p,
  &Snow_p,
  &Holly_p,
  &Ice_p  
};

// Advance to the next color palette in the list (above).
void chooseNextColorPalette( CRGBPalette16& pal)
{
  const uint8_t numberOfPalettes = sizeof(ActivePaletteList) / sizeof(ActivePaletteList[0]);
  static uint8_t whichPalette = -1; 
  whichPalette = addmod8( whichPalette, 1, numberOfPalettes);

  pal = *(ActivePaletteList[whichPalette]);
}
void setPalette(int i) {
  switch (i) {
    case 0:
      currentPalette = RainbowColors_p;
      break;
    case 1:
      currentPalette = RainbowStripeColors_p;
      break;
    case 2:
      currentPalette = CloudColors_p;
      break;
    case 3:
      currentPalette = LavaColors_p;
      break;
    case 4:
      currentPalette = OceanColors_p;
      break;
    case 5:
      currentPalette = ForestColors_p;
      break;
    case 6:
      currentPalette = PartyColors_p;
      break;
    case 7:
      currentPalette = HeatColors_p;
      break;
    case 8:
      currentPalette = RetroC9_p;
      break;
    case 9:
      currentPalette = BlueWhite_p;
      break;
    case 10:
      currentPalette = FairyLight_p;
      break;
    case 11:
      currentPalette = RedGreenWhite_p;
      break;
    case 12:
      currentPalette = RedWhite_p;
      break;
    case 13:
      currentPalette = Snow_p;
      break;
    case 14:
      currentPalette = Holly_p;
      break;
    case 15:
      currentPalette = Ice_p;
      break;
  }
}

// Function to convert a CRGB value to a hex color string
String CRGBToHex(const CRGB& color) {
    char hexColor[8]; // Buffer to hold the resulting hex string

    sprintf(hexColor, "#%02X%02X%02X", color.r, color.g, color.b);
    return String(hexColor);
}

int getPalette() {
  if (currentPalette == CRGBPalette16(RainbowColors_p)) {
    return 0;
  } else if (currentPalette == CRGBPalette16(RainbowStripeColors_p)) {
    return 1;
  } else if (currentPalette == CRGBPalette16(CloudColors_p)) {
    return 2;
  } else if (currentPalette == CRGBPalette16(LavaColors_p)) {
    return 3;
  } else if (currentPalette == CRGBPalette16(OceanColors_p)) {
    return 4;
  } else if (currentPalette == CRGBPalette16(ForestColors_p)) {
    return 5;
  } else if (currentPalette == CRGBPalette16(PartyColors_p)) {
    return 6;
  } else if (currentPalette == CRGBPalette16(HeatColors_p)) {
    return 7;
  } else if (currentPalette == CRGBPalette16(RetroC9_p)) {
    return 8;
  } else if (currentPalette == CRGBPalette16(BlueWhite_p)) {
    return 9;
  } else if (currentPalette == CRGBPalette16(FairyLight_p)) {
    return 10;
  } else if (currentPalette == CRGBPalette16(RedGreenWhite_p)) {
    return 11;
  } else if (currentPalette == CRGBPalette16(RedWhite_p)) {
    return 12;
  } else if (currentPalette == CRGBPalette16(Snow_p)) {
    return 13;
  } else if (currentPalette == CRGBPalette16(Holly_p)) {
    return 14;
  } else if (currentPalette == CRGBPalette16(Ice_p)) {
    return 15;
  } else {
    return 0;
  }
}

void colorWaves(bool increment_gHue, uint32_t elapsedMs) {
  static float hue = 0;
  const EffectLook look = getEffectLook(1);
  if (increment_gHue)
    hue += effectDirection(1) * motionFrames(elapsedMs);
  fill_palette(leds, NUM_LEDS, uint8_t(int(floorf(hue))), 7, currentPalette,
               look.intensity, LINEARBLEND);
}

void twinklingStars(CRGB color1, uint32_t elapsedMs) {
  const EffectLook look = getEffectLook(2);
  static float fadeDebt = 0;
  static float sparkDebt = 0;
  const float frames = motionFrames(elapsedMs);
  fadeDebt += 20.f * frames * (45.f / fmaxf(1.f, float(look.persistence)));
  uint8_t fade = fadeDebt > 255.f ? 255 : uint8_t(fadeDebt);
  fadeDebt -= fade;
  if (fade)
    fadeToBlackBy(leds, NUM_LEDS, fade);
  sparkDebt += frames * (look.density / 100.f);
  if (sparkDebt < 1.f)
    return;
  sparkDebt -= 1.f;
  int pos = random(NUM_LEDS);
  if (pos < 0) pos = 0;
  if (pos >= NUM_LEDS) pos = NUM_LEDS - 1;
  CRGB spark = color1;
  spark.nscale8(look.intensity);
  leds[pos] += spark;
}

void candyCane(CRGB color1, CRGB color2, uint32_t elapsedMs, bool entering) {
  static SpatialRotation::RotationTracker rot;
  const EffectLook look = getEffectLook(3);
  const float totalDeg = rot.advance(
      elapsedMs, float(getModeBaseRotation(3)),
      float(getModeRotationSpeed(3)) * effectDirection(3), entering);
  const float rotTurns = totalDeg / 360.0f;
  const int fallbackOffset = int(lroundf(rotTurns * 16.0f));

  for (int i = 0; i < NUM_LEDS; i++) {
    SpatialPoint p{};
    CRGB color;
    if (spatialPoint(i, p)) {
        // Two broad helical stripes, independent of the wiring route.
        const float phase = p.angle / 65536.0f + rotTurns + p.height() * 2.5f;
        color = (phase - floorf(phase)) < 0.5f ? color1 : color2;
    } else {
        const int cell = ((i + fallbackOffset) % 4 + 4) % 4;
        color = cell < 2 ? color1 : color2;
    }
    color.nscale8(look.intensity);
    leds[i] = color;
  }
}

void risingSparklesEffect(uint32_t elapsedMs, bool entering) {
    const EffectLook look = getEffectLook(4);
    const float dir = effectDirection(4);
    static SpatialRotation::RotationTracker rot;
    const float rotTurns = rot.advance(
        elapsedMs, float(getModeBaseRotation(4)),
        float(getModeRotationSpeed(4)) * dir, entering) / 360.0f;
    const int sparkCount = max(1, int(16 * look.density / 100));
    const float speed = 0.35f * (ringSpeed / 5.0f);
    const float body = 0.09f * (look.width / 16.0f);
    const float tail = 0.12f * (look.persistence / 45.0f);
    struct Spark { float y; float angle; uint8_t hue; bool active; };
    static Spark sparks[16]{};
    static unsigned next = 0;
    static float spawnDebt = 0;
    spawnDebt += motionFrames(elapsedMs) * (look.density / 100.0f);
    while (spawnDebt >= 1.0f && sparkCount > 0) {
        spawnDebt -= 1.0f;
        sparks[next] = {dir < 0 ? 1.05f : 0, random16() / 65536.0f, random8(160, 200), true};
        next = (next + 1) % sparkCount;
    }
    const float dt = fminf(elapsedMs * 0.001f, 0.1f);
    for (int s = 0; s < sparkCount; ++s) {
        auto& spark = sparks[s];
        if (!spark.active) continue;
        spark.y += dir * dt * speed;
        if (dir >= 0 ? spark.y > 1.12f : spark.y < -0.08f) spark.active = false;
    }
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? p.height() : float(i) / NUM_LEDS;
        const float angle = mapped ? p.angle / 65536.0f : float(i % 24) / 24.0f;
        for (int s = 0; s < sparkCount; ++s) {
            const auto& spark = sparks[s];
            if (!spark.active) continue;
            const float dy = spark.y - height;
            const float behind = dir >= 0 ? dy : -dy;
            if (behind < -0.035f * (look.width / 16.0f) || behind > tail) continue;
            const float heading = spark.angle + rotTurns;
            const float da = fabsf(remainderf(angle - heading, 1.0f));
            const float light = fmaxf(0, 1 - da / fmaxf(0.02f, body)) *
                fmaxf(0, 1 - fabsf(dy) / (behind < 0 ? 0.035f : tail));
            CRGB color = CHSV(spark.hue, 255, uint8_t(constrain(light * look.intensity, 0.0f, 255.0f)));
            leds[i] += color;
        }
    }
}

void auroraBorealis(uint32_t elapsedMs, bool entering) {
    static float timeOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(9);
    const float dir = effectDirection(9);
    const float totalDeg = rot.advance(
        elapsedMs, float(getModeBaseRotation(9)),
        float(getModeRotationSpeed(9)) * dir, entering);
    const float rad = totalDeg * SpatialRotation::kDegToRad;
    const float cosR = cosf(rad), sinR = sinf(rad);
    const float turb = look.turbulence / 40.0f;
    
    // One auroraSpeed step per 30 fps frame, so the curtains keep the same pace at any FPS.
    timeOffset += dir * auroraSpeed * (elapsedMs * 30.0f / 1000.0f);
    
    // Base hue for Aurora (green-blue-purple range)
    // Typical Aurora colors: green (~96), cyan (~128), blue (~160), purple (~192)
    uint8_t baseHue = rgb2hsv_approximate(color1).hue; // Start with green
    
    // Create multiple wave layers for depth
    for (int i = 0; i < NUM_LEDS; i++) {
        float ledPosition = (float)i / NUM_LEDS;
        SpatialPoint p{};
        if (spatialPoint(i, p)) {
            const float y = constrain(p.height(), 0.0f, 1.0f);
            const float px = p.x / 10000.0f, pz = p.z / 10000.0f;
            const float x = px * cosR - pz * sinR;
            const float z = px * sinR + pz * cosR;
            const float t = timeOffset * 0.001f;
            // Curved curtains travel across the physical tree, not the wire.
            const float bend = 0.13f * sinf(y * 5.0f + t * 0.7f);
            const float w = sinf((x + bend) * auroraWaveCount * 8.0f + z * 4.0f + t);
            const float detail = sinf(z * 9.0f - y * 5.0f + t * 0.65f);
            const float curtain = 0.5f + 0.35f * w + 0.15f * detail * turb;
            const float glow = curtain * curtain * (0.55f + 0.45f * sinf(y * PI));
            leds[i] = CHSV(uint8_t(baseHue + curtain * auroraColorRange), 240,
                           uint8_t(constrain(glow * auroraIntensity, 0.0f, 255.0f)));
            continue;
        }
        
        // Combine multiple sine waves for organic, flowing motion
        float wave1 = sin((ledPosition * PI * 2 * auroraWaveCount) + (timeOffset * 0.001));
        float wave2 = sin((ledPosition * PI * 2 * auroraWaveCount * 1.5) + (timeOffset * 0.0015));
        float wave3 = sin((ledPosition * PI * 2 * auroraWaveCount * 0.7) + (timeOffset * 0.0007));
        
        // Combine waves with different weights for natural variation
        float combinedWave = (wave1 * 0.5) + (wave2 * 0.3) + (wave3 * 0.2);
        
        // Normalize to 0-1 range
        combinedWave = (combinedWave + 1.0) * 0.5;
        
        // Create vertical variation (height-based intensity)
        float verticalIntensity = sin(ledPosition * PI) * 0.5 + 0.5; // Stronger in middle
        
        // Calculate hue variation across the color range
        uint8_t hue = baseHue + (combinedWave * auroraColorRange);
        
        // Calculate brightness based on wave intensity and vertical position
        uint8_t waveBrightness = combinedWave * auroraIntensity * verticalIntensity;

        
        // Create the color with high saturation for vibrant Aurora
        leds[i] = CHSV(hue, 255, waveBrightness);
    }
}

// LEDs are wound monotonically from the base to the tip. Boundaries give
// constant-time first-index and ring-size lookups, including the last ring.
static uint16_t ringMap[NUM_LEDS];
static uint16_t ringStart[NUM_LEDS + 1];
static int ringCount = 0;
static std::atomic<bool> ringMapDirty{true};

float getLEDHeight(int index) {
    float position = constrain(index, 0, NUM_LEDS - 1) / float(NUM_LEDS - 1);
    float taper = treeTaperRatio;
    // Invert the integrated circumference, normalized by the entire cone.
    return treeHeight * position * (1 + taper) /
           (1 + sqrtf(fmaxf(0, 1 - position * (1 - taper * taper))));
}

void prepareRingMap() {
    if (!ringMapDirty.exchange(false)) return;
    ringStart[0] = 0;
    ringCount = copyMeasuredEnds(ringStart + 1);
    if (ringCount) {
        for (int r = 0; r < ringCount; ++r)
            for (int i = ringStart[r]; i < ringStart[r + 1]; ++i) ringMap[i] = r;
        return;
    }
    int previousZone = -1;
    for (int i = 0; i < NUM_LEDS; ++i) {
        float height = getLEDHeight(i) / treeHeight;
        int zone = height >= 1 - topZoneHeight ? 2 : (height < 0.5f ? 0 : 1);
        int size = zone == 2 ? topRingLEDs : (zone == 1 ? middleRingLEDs : bottomRingLEDs);
        if (zone != previousZone || i - ringStart[ringCount - 1] >= size) {
            ringStart[ringCount++] = i;
            previousZone = zone;
        }
        ringMap[i] = ringCount - 1;
    }
    ringStart[ringCount] = NUM_LEDS;
}

void invalidateRingMap() { ringMapDirty.store(true); }
int getRingCount() { return ringCount; }
int getRingForLED(int i) { return i >= 0 && i < NUM_LEDS ? ringMap[i] : -1; }
int getLEDsInRing(int r) { return r >= 0 && r < ringCount ? ringStart[r + 1] - ringStart[r] : 0; }
int getFirstLEDInRing(int r) { return r >= 0 && r < ringCount ? ringStart[r] : -1; }

// Spiral Rings - rotating pattern that spirals up the tree
void spiralRings(uint32_t elapsedMs, bool entering) {
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(10);
    const float totalDeg = rot.advance(
        elapsedMs, float(getModeBaseRotation(10)),
        float(getModeRotationSpeed(10)) * effectDirection(10), entering);
    const float rotTurns = totalDeg / 360.0f;
    const uint8_t colorShift = uint8_t(int(lroundf(rot.phaseDeg * (255.0f / 360.0f))));
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int ledsInRing = getLEDsInRing(ring);
        if (ledsInRing == 0) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int firstLED = getFirstLEDInRing(ring);
        int positionInRing = i - firstLED;
        
        // Create rotating pattern within each ring
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float angle = ((mapped ? p.angle / 65536.0f : float(positionInRing) / ledsInRing) + rotTurns) * TWO_PI;
        float spiral = height * maxRings * 0.3f;
        
        // Calculate brightness based on sine wave
        float wave = sinf(angle + spiral) * 0.5f + 0.5f;
        wave = powf(wave, 16.0f / fmaxf(1.0f, float(look.width)));
        uint8_t waveBrightness = wave * ringIntensity;

        
        // Use palette for color variation based on ring position
        uint8_t colorIndex = uint8_t(int(height * 255) + colorShift);
        CRGB color = ColorFromPalette(currentPalette, colorIndex, waveBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

// Expanding Rings - pulses that expand from bottom to top
void expandingRings(uint32_t elapsedMs, bool entering) {
    static float pulseOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(11);
    const float dir = effectDirection(11);
    const float turns = rot.advance(elapsedMs, float(getModeBaseRotation(11)),
        float(getModeRotationSpeed(11)) * dir, entering) / 360.0f;
    const float period = 1000.0f * 6.2831853f;
    pulseOffset = fmodf(pulseOffset + dir * ringSpeed * 2.0f * (elapsedMs * 30.0f / 1000.0f), period);
    if (pulseOffset < 0) pulseOffset += period;
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float pulsePhase = (pulseOffset / 1000.0) - (height * 3.0);
        float pulse = sin(pulsePhase) * 0.5 + 0.5;
        pulse = powf(fmaxf(0.0f, pulse), 16.0f / fmaxf(1.0f, float(look.width)));
        if (fabsf(turns) > 0.001f) {
            int ledsInRing = max(1, getLEDsInRing(ring));
            float ang = mapped ? p.angle / 65536.0f : float(i - getFirstLEDInRing(ring)) / ledsInRing;
            pulse *= 0.65f + 0.35f * (0.5f + 0.5f * sinf((ang + turns) * TWO_PI));
        }
        
        uint8_t pulseBrightness = pulse * ringIntensity;
        uint8_t colorIndex = uint8_t(height * 255);
        CRGB color = ColorFromPalette(currentPalette, colorIndex, pulseBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

void chasingRings(uint32_t elapsedMs, bool entering) {
    static float chaseOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(12);
    const float dir = effectDirection(12);
    const float turns = rot.advance(elapsedMs, float(getModeBaseRotation(12)),
        float(getModeRotationSpeed(12)) * dir, entering) / 360.0f;
    chaseOffset = fmodf(chaseOffset + dir * ringSpeed * 3.0f * (elapsedMs * 30.0f / 1000.0f), 1000.0f);
    if (chaseOffset < 0) chaseOffset += 1000.0f;
    const float reach = fmaxf(0.08f, 0.5f * (look.width / 16.0f));
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        float chasePhase = chaseOffset / 1000.0;
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float distance = fabs(height - fmod(chasePhase, 1.0));
        if (distance > 0.5) distance = 1.0 - distance;
        
        float intensity = 1.0 - (distance / reach);
        if (intensity < 0) intensity = 0;
        intensity = intensity * intensity;
        if (fabsf(turns) > 0.001f) {
            int ledsInRing = max(1, getLEDsInRing(ring));
            float ang = mapped ? p.angle / 65536.0f : float(i - getFirstLEDInRing(ring)) / ledsInRing;
            intensity *= 0.65f + 0.35f * (0.5f + 0.5f * sinf((ang + turns) * TWO_PI));
        }
        
        uint8_t ringBrightness = intensity * ringIntensity;
        CRGB color = color1;
        color.nscale8_video(ringBrightness);
        leds[i] = color;
    }
}

// Gradient Rings - smooth color gradient from bottom to top
void gradientRings(uint32_t elapsedMs, bool entering) {
    static float gradientOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(13);
    const float dir = effectDirection(13);
    const float rotTurns = rot.advance(
        elapsedMs, float(getModeBaseRotation(13)),
        float(getModeRotationSpeed(13)) * dir, entering) / 360.0f;
    gradientOffset = fmodf(gradientOffset + dir * ringSpeed * (elapsedMs * 30.0f / 1000.0f), 65535.0f);
    if (gradientOffset < 0) gradientOffset += 65535.0f;
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int ledsInRing = getLEDsInRing(ring);
        if (ledsInRing == 0) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int firstLED = getFirstLEDInRing(ring);
        int positionInRing = i - firstLED;
        
        // Gradient within ring
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float rawGrad = (mapped ? p.angle / 65536.0f : float(positionInRing) / ledsInRing) + rotTurns;
        float ringGradient = rawGrad - floorf(rawGrad);
        
        // Overall gradient from bottom to top
        float verticalGradient = height;
        
        // Use palette for gradient - perfect match!
        float huePosition = verticalGradient + ((float)gradientOffset / 65535.0);
        uint8_t colorIndex = int(huePosition * 255 + ringGradient * 30);
        
        uint8_t ringBrightness = ringIntensity;

        
        CRGB color = ColorFromPalette(currentPalette, colorIndex, ringBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

// Twinkling Rings - random rings twinkle
void twinklingRings() {
    static uint32_t lastUpdate = 0;
    static bool ringStates[100] = {false}; // Support up to 100 rings
    const int maxStoredRings = sizeof(ringStates) / sizeof(ringStates[0]);
    
    // Update ring states periodically
    int updateInterval = (ringSpeed > 0) ? (1000 / ringSpeed) : 1000;
    if (millis() - lastUpdate > updateInterval) {
        lastUpdate = millis();
        
        int maxRings = getRingCount();
        int ringsToProcess = min(maxRings, maxStoredRings);
        // Randomly toggle rings
        for (int r = 0; r < ringsToProcess; r++) {
            if (random8() < max(1, int(15 * getEffectLook(14).density / 100))) { // density scales how many rings toggle
                ringStates[r] = !ringStates[r];
            }
        }
    }
    
    // Fade all LEDs
    fadeToBlackBy(leds, NUM_LEDS, 20);
    
    // Light up active rings
    int maxRings = getRingCount();
    int ringsToRender = min(maxRings, maxStoredRings);
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        SpatialPoint p{};
        if (spatialPoint(i, p) && maxRings > 0)
            ring = min(maxRings - 1, int(constrain(p.height(), 0.0f, 1.0f) * maxRings));
        if (ring >= 0 && ring < ringsToRender && ringStates[ring]) {
            uint8_t ringBrightness = ringIntensity;

            
            // Use palette with random variation for twinkling effect
            uint8_t colorIndex = (ring * 255 / maxRings) + random8(30);
            CRGB color = ColorFromPalette(currentPalette, colorIndex, ringBrightness, LINEARBLEND);
            leds[i] = color;
        }
    }
}

// Wave Rings - wave traveling up or down the tree
void waveRings(uint32_t elapsedMs, bool entering) {
    static float waveOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(15);
    const float dir = effectDirection(15);
    const float rotTurns = rot.advance(
        elapsedMs, float(getModeBaseRotation(15)),
        float(getModeRotationSpeed(15)) * dir, entering) / 360.0f;
    const float period = 1000.0f * 6.2831853f;
    waveOffset = fmodf(waveOffset + dir * ringSpeed * 2.0f * (elapsedMs * 30.0f / 1000.0f), period);
    if (waveOffset < 0) waveOffset += period;
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int ledsInRing = getLEDsInRing(ring);
        if (ledsInRing == 0) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int firstLED = getFirstLEDInRing(ring);
        int positionInRing = i - firstLED;
        
        // Wave traveling through rings
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float ringPosition = height;
        float wavePhase = ((float)waveOffset / 1000.0) - (ringPosition * 4.0);
        float wave = sin(wavePhase) * 0.5 + 0.5;
        wave = powf(fmaxf(0.0f, wave), 16.0f / fmaxf(1.0f, float(look.width)));
        
        // Add rotation within ring
        float rotation = ((mapped ? p.angle / 65536.0f : float(positionInRing) / ledsInRing) + rotTurns) * TWO_PI;
        float ringWave = sin(rotation + wavePhase) * 0.3 + 0.7;
        
        float combinedWave = wave * ringWave;
        uint8_t waveBrightness = combinedWave * ringIntensity;

        
        // Use palette for color based on ring and wave position
        uint8_t colorIndex = int(height * 255) + (waveOffset / 256);
        CRGB color = ColorFromPalette(currentPalette, colorIndex, waveBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

// Single Ring Test - displays only one ring for testing tree parameters
void singleRingTest() {
    // Clear all LEDs
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    
    int maxRings = getRingCount();
    int ringToShow = testRingNumber;
    if (ringToShow < 0) ringToShow = 0;
    if (ringToShow >= maxRings) ringToShow = maxRings - 1;
    
    // Light up only the selected ring
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        if (ring == ringToShow) {
            // Use palette for color variation around the ring
            int ledsInRing = getLEDsInRing(ring);
            int firstLED = getFirstLEDInRing(ring);
            int positionInRing = i - firstLED;
            
            uint8_t colorIndex = (positionInRing * 255 / ledsInRing);
            uint8_t ringBrightness = ringIntensity;

            
            CRGB color = ColorFromPalette(currentPalette, colorIndex, ringBrightness, LINEARBLEND);
            leds[i] = color;
        }
    }
}

// Breathing Effect - smooth fade in/out using palette colors
void breathingEffect(uint32_t elapsedMs) {
    static uint32_t cycleMs = 0;
    static float tempo = 1;
    // Half-cycle from 5 s to 0.5 s; vary the next breath once per cycle.
    uint32_t ramp = (5000 - 45 * breathingRate) * tempo;
    uint32_t hold = breathHoldTime * 20;
    cycleMs += elapsedMs;
    if (cycleMs >= 2 * ramp + hold) {
        cycleMs %= 2 * ramp + hold;
        tempo = 1 + (int(random8()) - 128) * breathingVariability / 25600.0f;
    }
    float phase = cycleMs < ramp ? cycleMs / float(ramp) :
        (cycleMs < ramp + hold ? 1.0f : (2 * ramp + hold - cycleMs) / float(ramp));
    float breathBrightness = 0.5f - 0.5f * cosf(PI * phase);

    // Apply to all LEDs using palette
    for (int i = 0; i < NUM_LEDS; i++) {
        // Use palette with position-based color variation
        uint8_t colorIndex = (i * 255 / NUM_LEDS);
        uint8_t ledBrightness = breathBrightness * ringIntensity;

        
        CRGB color = ColorFromPalette(currentPalette, colorIndex, ledBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

void setAll(CRGB color) {
    for(int i = 0; i < NUM_LEDS; i++) {
        leds[i] = color;
    }
    FastLED.show();
}

void fadeToBlack(int ledNo, byte fadeValue) {
    leds[ledNo].fadeToBlackBy(fadeValue);
}

void meteorRain(CRGB color, byte meteorSize, byte meteorTrailDecay, bool meteorRandomDecay, int SpeedDelay) {
    setAll(CRGB::Black);

    for(int i = 0; i < NUM_LEDS + meteorSize; i++) {
        // Fade brightness all LEDs one step
        for(int j = 0; j < NUM_LEDS; j++) {
            if((!meteorRandomDecay) || (random(10) > 5)) {
                fadeToBlack(j, meteorTrailDecay);        
            }
        }
        
        // Draw meteor
        for(int j = 0; j < meteorSize; j++) {
            if((i - j < NUM_LEDS) && (i - j >= 0)) {
                leds[i - j] = color;
            } 
        }
   
        FastLED.show();
        delay(SpeedDelay);
    }
}

// Set three random LEDs to the specified colors
void glitter(CRGB color1, CRGB color2, CRGB color3){
  // set random LED to white
  int pos1 = random16(NUM_LEDS);
  if (pos1 >= 0 && pos1 < NUM_LEDS) {
    leds[pos1] = color1;
  }

  // set random LED to red
  int pos2 = random16(NUM_LEDS);
  if (pos2 >= 0 && pos2 < NUM_LEDS) {
    leds[pos2] = color2;
  }

  // set random LED to red
  int pos3 = random16(NUM_LEDS);
  if (pos3 >= 0 && pos3 < NUM_LEDS) {
    leds[pos3] = color3;
  }
}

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

// Function to convert a single hexadecimal character to an integer
uint8_t hexCharToUint(char hexChar)
{
  if (hexChar >= '0' && hexChar <= '9')
  {
    return hexChar - '0';
  }
  else if (hexChar >= 'A' && hexChar <= 'F')
  {
    return 10 + (hexChar - 'A');
  }
  else if (hexChar >= 'a' && hexChar <= 'f')
  {
    return 10 + (hexChar - 'a');
  }
  else
  {
    return 0;
  }
}

// Function to convert a two-character hexadecimal string to an unsigned byte (uint8_t)
uint8_t hexStringToUint8(String hexString)
{
  return 16 * hexCharToUint(hexString.charAt(0)) + hexCharToUint(hexString.charAt(1));
}

// Function to convert a hex color string to a CRGB object
CRGB hexToCRGB(String hexColor)
{
  if (hexColor.length() < 6)
  {
    // Return black or some default color if the string is too short
    return CRGB::Black;
  }

  uint8_t r = hexStringToUint8(hexColor.substring(1, 3));
  uint8_t g = hexStringToUint8(hexColor.substring(3, 5));
  uint8_t b = hexStringToUint8(hexColor.substring(5, 7));

  return CRGB(r, g, b);
}

// A continuous, three-color VU meter. The third color marks the leading edge.
void audioAmplitudeEffect(const AudioFrame& audio) {
    const EffectLook look = getEffectLook(18);
    const float level = fminf(1.0f, fmaxf(0.0f, audio.level * (look.audio / 50.0f)));
    CRGB bg = color1;
    bg.nscale8(look.background);
    int count = lroundf(level * NUM_LEDS);
    fill_solid(leds, NUM_LEDS, bg);
    for (int i = 0; i < count; ++i) {
        CRGB color = blend(color1, color2, i * 255 / NUM_LEDS);
        color.nscale8(look.intensity);
        leds[i] = color;
    }
    if (count > 0) {
        CRGB edge = color3;
        edge.nscale8(look.intensity);
        leds[count - 1] = edge;
    }
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        if (!spatialPoint(i, p)) continue;
        const float y = constrain(p.height(), 0.0f, 1.0f);
        const float edge = level - y;
        if (level <= 0 || edge < 0) {
            leds[i] = bg;
            continue;
        }
        CRGB color = edge < 0.035f ? color3 : blend(color1, color2, uint8_t(y * 255));
        color.nscale8(look.intensity);
        leds[i] = bg + color;
    }
}

void fftEqualizerEffect(const AudioFrame& audio, uint32_t elapsedMs, bool entering) {
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(19);
    const float gain = look.audio / 50.0f;
    const uint16_t angleOffset = SpatialRotation::angleOffset16(rot.advance(
        elapsedMs, float(getModeBaseRotation(19)),
        float(getModeRotationSpeed(19)) * effectDirection(19), entering));
    CRGB bg = color1;
    bg.nscale8(look.background);
    fill_solid(leds, NUM_LEDS, bg);
    for (int band = 0; band < FFT_BANDS; ++band) {
        int first = band * NUM_LEDS / FFT_BANDS;
        int end = (band + 1) * NUM_LEDS / FFT_BANDS;
        float bandLevel = fminf(1.0f, fmaxf(0.0f, audio.bands[band] * gain));
        int lit = lroundf(bandLevel * (end - first));
        for (int i = 0; i < lit; ++i) {
            CRGB color = CHSV(band * 210 / (FFT_BANDS - 1), i == lit - 1 ? 130 : 255, look.intensity);
            leds[first + i] = color;
        }
    }
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        if (!spatialPoint(i, p)) continue;
        const uint16_t rotatedAngle = uint16_t(p.angle + angleOffset);
        const unsigned band = (uint32_t(rotatedAngle) * FFT_BANDS) >> 16;
        const float y = constrain(p.height(), 0.0f, 1.0f);
        const float bandLevel = fminf(1.0f, fmaxf(0.0f, audio.bands[band] * gain));
        const float edge = bandLevel - y;
        if (bandLevel <= 0 || edge < 0) {
            leds[i] = bg;
            continue;
        }
        CRGB color(CHSV(band * 210 / (FFT_BANDS - 1), edge < 0.045f ? 130 : 255, look.intensity));
        leds[i] = bg + color;
    }
}

// Lay bass, mids and treble up the tree, crossfading between regions.
void audioColorSpectrumEffect(const AudioFrame& audio, uint32_t elapsedMs, bool entering) {
    static float hue = 0, phase = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(20);
    const float gain = look.audio / 50.0f;
    const uint16_t angleOffset = SpatialRotation::angleOffset16(rot.advance(
        elapsedMs, float(getModeBaseRotation(20)),
        float(getModeRotationSpeed(20)) * effectDirection(20), entering));
    float seconds = elapsedMs * 0.001f;
    hue = fmodf(hue + effectDirection(20) * seconds * audioColorSpeed * audio.level, 256);
    if (hue < 0) hue += 256;
    phase = fmodf(phase + seconds * audioWaveSpeed * 2, 256);
    float regions[3] = {};
    for (int b = 0; b < FFT_BANDS; ++b) {
        int region = b < 5 ? 0 : (b < 12 ? 1 : 2);
        regions[region] = fmaxf(regions[region], fminf(1.0f, audio.bands[b] * gain));
    }
    CRGB bg = color1;
    bg.nscale8(look.background);
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(i) / (NUM_LEDS - 1);
        float pos = 2.0f * height;
        int from = pos < 1 ? 0 : 1;
        float level = regions[from] + (regions[from + 1] - regions[from]) * (pos - from);
        const int angle = mapped ? (uint16_t(p.angle + angleOffset) >> 8) : 0;
        uint8_t wave = sin8(uint8_t(int(height * 512) + angle - int(phase)));
        uint8_t value = uint8_t(constrain(level * (100 + scale8(wave, 155)) * (look.intensity / 255.0f), 0.0f, 255.0f));
        CRGB color = CHSV(uint8_t(int(hue) + int(height * 160) + angle / 4), 225, value);
        leds[i] = bg + color;
    }
}

uint8_t calculateAutoBrightness(uint8_t baseBrightness, float rms) {
    if (!autoBrightnessEnabled) return baseBrightness;
    float span = fmaxf(1, autoBrightnessMaxAmplitude - autoBrightnessMinAmplitude);
    float level = constrain((rms - autoBrightnessMinAmplitude) / span, 0.0f, 1.0f);
    uint8_t gain = autoBrightnessMinBrightness + level * (autoBrightnessMaxBrightness - autoBrightnessMinBrightness);
    return (baseBrightness * gain + 127) / 255;
}


// Spread flakes around each wrap and blend between vertical neighbors as they fall.
void snowfallEffect(uint32_t elapsedMs, bool entering) {
    static float phases[14];
    static bool seeded = false;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(21);
    const float dir = effectDirection(21);
    const float rotTurns = rot.advance(elapsedMs, float(getModeBaseRotation(21)),
        float(getModeRotationSpeed(21)) * dir, entering) / 360.0f;
    const int flakes = max(1, int(14 * look.density / 100));
    const float turb = look.turbulence / 40.0f;
    const float reach = 0.065f * fmaxf(look.width / 16.0f, look.persistence / 45.0f);
    const int rings = getRingCount();
    CRGB bg = color1;
    bg.nscale8(look.background);
    fill_solid(leds, NUM_LEDS, look.background ? bg : CRGB::Black);
    for (int flake = 0; flake < flakes; ++flake) {
        float& phase = phases[flake];
        if (!seeded) phase = flake / float(flakes);
        float speed = (0.045f + ringSpeed * 0.009f) * (0.8f + (flake % 5) * 0.1f);
        phase = fmodf(phase + dir * elapsedMs * 0.001f * speed, 1.0f);
        if (phase < 0) phase += 1.0f;
        float along = dir >= 0 ? (1.0f - phase) : phase;
        float height = along * (rings + 1) - 1;
        int lower = int(floorf(height));
        float drift = sinf(phase * TWO_PI + flake) * 0.07f * turb;
        float angle = fmodf(1.0f + flake * 0.618034f + drift + rotTurns, 1.0f);
        if (angle < 0) angle += 1.0f;
        for (int ring = lower; ring <= lower + 1; ++ring) {
            if (ring < 0 || ring >= rings) continue;
            int pixel = getFirstLEDInRing(ring) + int(angle * getLEDsInRing(ring));
            if (pixel < 0 || pixel >= NUM_LEDS) continue;
            CRGB light = color1;
            light.nscale8(uint8_t(ringIntensity * (1.0f - fabsf(height - ring))));
            leds[pixel] += light;
        }
    }
    seeded = true;
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        if (!spatialPoint(i, p)) continue;
        leds[i] = look.background ? bg : CRGB::Black;
        for (int flake = 0; flake < flakes; ++flake) {
            const float phase = phases[flake];
            const float y = dir >= 0 ? 1.08f - phase * 1.16f : -0.08f + phase * 1.16f;
            const float dy = fabsf(p.height() - y);
            if (dy >= reach) continue;
            const float drift = sinf(phase * TWO_PI + flake) * 0.07f * turb;
            const float angle = flake * .618034f + drift + rotTurns;
            const float da = fabsf(remainderf(p.angle / 65536.0f - angle, 1.0f));
            const float light = (1 - dy / reach) * fmaxf(0, 1 - da / (0.09f * fmaxf(0.25f, look.width / 16.0f)));
            CRGB color = color1;
            color.nscale8(uint8_t(ringIntensity * light));
            leds[i] += color;
        }
    }
}

// Compare bass with a moving baseline; a sustained note should launch only one wave.
void bassRippleEffect(const AudioFrame& audio, uint32_t elapsedMs, bool entering) {
    struct Ripple { float position; float strength; uint8_t color; };
    static Ripple waves[6];
    static unsigned next = 0;
    static float baseline = 0;
    static bool armed = true;
    static uint32_t lastHit = 0;
    const EffectLook look = getEffectLook(22);
    const float dir = effectDirection(22);
    const float gain = look.audio / 50.0f;
    static SpatialRotation::RotationTracker rot;
    const float turns = rot.advance(elapsedMs, float(getModeBaseRotation(22)),
        float(getModeRotationSpeed(22)) * dir, entering) / 360.0f;
    uint32_t now = millis();
    if (entering) {
        for (auto& wave : waves) wave.strength = 0;
        baseline = 0;
        armed = true;
        lastHit = now - 160;
    }
    float bass = 0;
    for (int i = 0; i < 4; ++i) bass = fmaxf(bass, audio.bands[i]);
    bass = fminf(1.5f, bass * gain);
    float rise = bass - baseline;
    if (rise < 0.04f) armed = true;
    float travel = dir * elapsedMs * (0.00045f + ringSpeed * 0.000055f);
    for (auto& wave : waves) wave.position += travel;
    if (armed && rise > 0.14f && now - lastHit >= 160) {
        waves[next] = {dir >= 0 ? 0.0f : 1.0f, bass, random8()};
        next = (next + 1) % 6;
        lastHit = now;
        armed = false;
    }
    baseline += (1.0f - expf(-float(elapsedMs) / 350.0f)) * rise;
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    int rings = getRingCount();
    float width = fmaxf(0.09f, 1.25f / max(1, rings)) * (look.width / 16.0f);
    float life = look.persistence / 45.0f;
    for (auto& wave : waves) {
        if (dir >= 0 ? wave.position > 1 + width * life : wave.position < -width * life)
            wave.strength = 0;
        if (wave.strength == 0) continue;
        for (int r = 0; r < rings; ++r) {
            float height = r / float(max(1, rings - 1));
            float edge = 1.0f - fabsf(height - wave.position) / width;
            if (edge <= 0) continue;
            CRGB color = ColorFromPalette(currentPalette, wave.color,
                uint8_t(ringIntensity * wave.strength * edge), LINEARBLEND);
            int first = getFirstLEDInRing(r);
            int end = first + getLEDsInRing(r);
            for (int i = first; i < end; ++i) leds[i] += color;
        }
    }
    // Replace the fallback ring rendering for measured LEDs.
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        if (!spatialPoint(i, p)) continue;
        leds[i] = CRGB::Black;
        float y = constrain(p.height(), 0.0f, 1.0f);
        float tilt = 0;
        if (fabsf(turns) > 0.001f)
            tilt = ((p.x * cosf(turns * TWO_PI) - p.z * sinf(turns * TWO_PI)) * 0.0001f) * 0.35f;
        for (const auto& wave : waves) {
            float edge = 1.0f - fabsf(y - (wave.position + tilt)) / width;
            if (wave.strength > 0 && edge > 0)
                leds[i] += ColorFromPalette(currentPalette, wave.color,
                    uint8_t(ringIntensity * wave.strength * edge), LINEARBLEND);
        }
    }
}
