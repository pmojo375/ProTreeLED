#include "stageSpace.h"
#include "ledFunctions.h"
#include "effectInternals.h"
#include "spatialMap.h"
#include "spatialRotation.h"
#include "animationPrimitives.h"
#include <math.h>

using EffectInternals::motionFrames;
using EffectInternals::effectDirection;

namespace {
bool gReverseDirection = false;
CRGBPalette16 gPal = HeatColors_p;
}

void Fire2012WithPalette(uint32_t elapsedMs, bool entering) {
// Array of temperature readings at each simulation cell
  static uint8_t heat[NUM_LEDS];
  const EffectLook look = Stage::look(6);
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
        CRGB bg = CRGB(Stage::primary());
        bg.nscale8(look.background);
        leds[i] = bg + flame;
    }

}
