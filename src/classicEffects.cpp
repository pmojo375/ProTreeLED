#include "stageSpace.h"
#include "ledFunctions.h"
#include "effectInternals.h"
#include "spatialMap.h"
#include "spatialRotation.h"
#include "animationPrimitives.h"
#include "effectMotion.h"
#include <math.h>

using EffectInternals::motionFrames;
using EffectInternals::effectDirection;

void colorWaves(bool increment_gHue, uint32_t elapsedMs) {
  static float hue = 0;
  const EffectLook look = Stage::look(1);
  if (increment_gHue)
    hue = fmodf(hue + look.direction * motionFrames(elapsedMs), 256.f);
  fill_palette(leds, NUM_LEDS, uint8_t(int(floorf(hue))), 7, currentPalette,
               look.intensity, LINEARBLEND);
}

void twinklingStars(CRGB color1, uint32_t elapsedMs) {
  const EffectLook look = Stage::look(2);
  static float fadeDebt = 0;
  static float sparkDebt = 0;
  const float frames = motionFrames(elapsedMs);
  fadeDebt += 20.f * frames * (45.f / fmaxf(1.f, float(look.persistence)));
  uint8_t fade = fadeDebt > 255.f ? 255 : uint8_t(fadeDebt);
  fadeDebt -= floorf(fadeDebt);
  if (fade)
    fadeToBlackBy(leds, NUM_LEDS, fade);
  sparkDebt += frames * (look.density / 100.f);
  if (sparkDebt < 1.f)
    return;
  const int sparks = int(fminf(sparkDebt, float(NUM_LEDS)));
  sparkDebt -= floorf(sparkDebt);
  CRGB spark = color1;
  spark.nscale8(look.intensity);
  for (int n = 0; n < sparks; ++n) leds[random16(NUM_LEDS)] += spark;
}

void candyCane(CRGB color1, CRGB color2, uint32_t elapsedMs, bool entering) {
  static SpatialRotation::RotationTracker rot;
  const EffectLook look = Stage::look(3);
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
    const EffectLook look = Stage::look(4);
    const float dir = effectDirection(4);
    static SpatialRotation::RotationTracker rot;
    const float rotTurns = rot.advance(
        elapsedMs, float(getModeBaseRotation(4)),
        float(getModeRotationSpeed(4)) * dir, entering) / 360.0f;
    const int sparkCount = EffectMotion::sparkCapacity(look.density);
    const float speed = 0.35f * (ringSpeed / 5.0f);
    const float body = 0.09f * (look.width / 16.0f);
    const float tail = fmaxf(.015f, 0.12f * (look.persistence / 45.0f));
    static EffectMotion::Spark sparks[16];
    static float spawnDebt = 0;
    static float previousDirection = 0;
    if (entering || previousDirection != dir) {
        for (auto& spark : sparks) spark.active = false;
        spawnDebt = EffectMotion::sparkInterval(speed, sparkCount, tail);
        previousDirection = dir;
    }
    const float dt = fminf(elapsedMs * 0.001f, 0.1f);
    // Existing particles retain their slots until their entire trail exits.
    int active = 0;
    for (auto& spark : sparks) {
        spark.advance(dt, speed, dir, tail);
        if (spark.active) ++active;
    }
    const float interval = EffectMotion::sparkInterval(speed, sparkCount, tail);
    spawnDebt = fminf(interval, spawnDebt + dt);
    if (spawnDebt >= interval && active < sparkCount) {
        for (auto& spark : sparks) {
            if (spark.active) continue;
            spark.start(dir, random16() / 65536.0f, random8(160, 200));
            spawnDebt = 0;
            break;
        }
    }
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? p.height() : float(i) / NUM_LEDS;
        const float angle = mapped ? p.angle / 65536.0f : float(i % 24) / 24.0f;
        for (const auto& spark : sparks) {
            if (!spark.active) continue;
            const float dy = spark.y - height;
            const float behind = dir >= 0 ? dy : -dy;
            if (behind < -0.035f * (look.width / 16.0f) || behind > tail) continue;
            const float heading = spark.angle + rotTurns;
            const float da = fabsf(remainderf(angle - heading, 1.0f));
            const float light = Animation::linearPulse(da, fmaxf(0.02f, body)) *
                Animation::linearPulse(dy, behind < 0 ? 0.035f : tail);
            CRGB color = CHSV(spark.hue, 255, uint8_t(constrain(light * look.intensity, 0.0f, 255.0f)));
            leds[i] += color;
        }
    }
}

void auroraBorealis(uint32_t elapsedMs, bool entering) {
    static float timeOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = Stage::look(9);
    const int auroraSpeed = Stage::parameter(Stage::P0, ::auroraSpeed);
    const int auroraIntensity = Stage::parameter(Stage::P1, ::auroraIntensity);
    const int auroraWaveCount = Stage::parameter(Stage::P2, ::auroraWaveCount);
    const int auroraColorRange = Stage::parameter(Stage::P3, ::auroraColorRange);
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
    uint8_t baseHue = rgb2hsv_approximate(CRGB(Stage::primary())).hue; // Start with green
    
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

// Breathing Effect - smooth fade in/out using palette colors
void breathingEffect(uint32_t elapsedMs) {
    static uint32_t cycleMs = 0;
    static float tempo = 1;
    // Half-cycle from 5 s to 0.5 s; vary the next breath once per cycle.
    uint32_t ramp = (5000 - 45 * Stage::parameter(Stage::P0, breathingRate)) * tempo;
    uint32_t hold = Stage::parameter(Stage::P2, breathHoldTime) * 20;
    cycleMs += elapsedMs;
    if (cycleMs >= 2 * ramp + hold) {
        cycleMs %= 2 * ramp + hold;
        tempo = 1 + (int(random8()) - 128) * Stage::parameter(Stage::P1, breathingVariability) / 25600.0f;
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
