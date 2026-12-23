#include "stageSpace.h"
#include "ledFunctions.h"
#include "spatialMap.h"
#include "volumetricEffects.h"
#include "liquidSlosh.h"

namespace {
portMUX_TYPE sloshLock = portMUX_INITIALIZER_UNLOCKED;
struct SloshShared {
  float gx, gy, gz;
  float ax, ay, az;
  float yawRate;
  uint32_t lastMotionMs;
  float impAx, impAy, impAz, impSwirl;
  bool hasImpulse;
  int fill;
  int viscosity;
  int gain;
  int style;
};
SloshShared sloshShared = {0.f, -1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0u,
                           0.f, 0.f, 0.f, 0.f, false, 50, 22, 100, 0};
}  // namespace

void updateSloshMotion(float gx, float gy, float gz, float ax, float ay, float az, float yawRate) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&sloshLock);
  sloshShared.gx = gx;
  sloshShared.gy = gy;
  sloshShared.gz = gz;
  sloshShared.ax = ax;
  sloshShared.ay = ay;
  sloshShared.az = az;
  sloshShared.yawRate = yawRate;
  sloshShared.lastMotionMs = now ? now : 1;
  portEXIT_CRITICAL(&sloshLock);
}

void triggerSloshImpulse(float ax, float ay, float az, float swirl) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&sloshLock);
  sloshShared.impAx += ax;
  sloshShared.impAy += ay;
  sloshShared.impAz += az;
  sloshShared.impSwirl += swirl;
  sloshShared.hasImpulse = true;
  sloshShared.lastMotionMs = now ? now : 1;
  portEXIT_CRITICAL(&sloshLock);
}

void setSloshConfig(int fill, int viscosity, int gain, int style) {
  portENTER_CRITICAL(&sloshLock);
  if (fill >= 0) sloshShared.fill = fill < 15 ? 15 : (fill > 85 ? 85 : fill);
  if (viscosity >= 0) sloshShared.viscosity = viscosity > 100 ? 100 : viscosity;
  if (gain >= 0) sloshShared.gain = gain < 20 ? 20 : (gain > 200 ? 200 : gain);
  if (style >= 0) sloshShared.style = style > 4 ? 4 : style;
  portEXIT_CRITICAL(&sloshLock);
}

SloshConfig getSloshConfig() {
  SloshConfig cfg;
  portENTER_CRITICAL(&sloshLock);
  cfg.fill = sloshShared.fill;
  cfg.viscosity = sloshShared.viscosity;
  cfg.gain = sloshShared.gain;
  cfg.style = sloshShared.style;
  portEXIT_CRITICAL(&sloshLock);
  return cfg;
}

SloshInput readSnowMotion() {
  portENTER_CRITICAL(&sloshLock);
  const SloshShared s = sloshShared;
  sloshShared.impAx = sloshShared.impAy = sloshShared.impAz = sloshShared.impSwirl = 0.f;
  sloshShared.hasImpulse = false;
  portEXIT_CRITICAL(&sloshLock);
  const bool live = s.lastMotionMs && uint32_t(millis()-s.lastMotionMs) < 1200;
  return {live?s.gx:0.f, live?s.gy:-1.f, live?s.gz:0.f,
          (live?s.ax:0.f)+s.impAx, (live?s.ay:0.f)+s.impAy, (live?s.az:0.f)+s.impAz,
          (live?s.yawRate:0.f)+s.impSwirl, 0,0,0,0,live||s.hasImpulse};
}

int rotatingSegmentCount = 4;
void renderSpatial(int selected, const AudioFrame &audio, uint32_t elapsed) {
  const SpatialPoint* renderPoints = renderMapPoints();
  static SpatialEffects effects;
  static VolumetricEffects volume;
  static LiquidSlosh slosh;
  static SpatialRotation::RotationTracker volumeRotation;
  static int lastVolumeMode = -1;


  if (selected == 43) {
    lastVolumeMode = -1;
    const uint32_t now = millis();
    const float dt = fminf(0.08f, elapsed * .001f);

    SloshShared snap;
    portENTER_CRITICAL(&sloshLock);
    snap = sloshShared;
    sloshShared.impAx = 0.f;
    sloshShared.impAy = 0.f;
    sloshShared.impAz = 0.f;
    sloshShared.impSwirl = 0.f;
    sloshShared.hasImpulse = false;
    portEXIT_CRITICAL(&sloshLock);

    if (Stage::directing) {
      const auto& s=*Stage::directing;
      snap.fill=s[Stage::P0]; snap.viscosity=s[Stage::P1]; snap.gain=s[Stage::P2]; snap.style=s[Stage::P3];
    }
    if (snap.hasImpulse) {
      slosh.triggerImpulse(snap.impAx, snap.impAy, snap.impAz, snap.impSwirl);
    }
    SloshInput in;
    in.gx = snap.gx;
    in.gy = snap.gy;
    in.gz = snap.gz;
    in.ax = snap.ax;
    in.ay = snap.ay;
    in.az = snap.az;
    in.yawRate = snap.yawRate;
    in.fillLevel = snap.fill * 0.01f;
    in.viscosity = snap.viscosity * 0.01f;
    in.gain = snap.gain * 0.01f;
    in.style = uint8_t(snap.style);
    in.active = snap.lastMotionMs != 0 && uint32_t(now - snap.lastMotionMs) < 4000;
    slosh.advance(dt, in);

    if (!renderPoints) {
      fill_solid(leds, NUM_LEDS, CRGB::Black);
      return;
    }

    CRGB deepColor, surfColor, foamColor;
    switch (snap.style) {
      case 1:  // Champagne Fizz
        deepColor = CRGB(184, 102, 10);
        surfColor = CRGB(255, 214, 96);
        foamColor = CRGB(255, 248, 224);
        break;
      case 2:  // Neon Slime
        deepColor = CRGB(8, 110, 32);
        surfColor = CRGB(56, 255, 72);
        foamColor = CRGB(210, 255, 216);
        break;
      case 3:  // Molten Lava
        deepColor = CRGB(148, 12, 0);
        surfColor = CRGB(255, 80, 0);
        foamColor = CRGB(255, 228, 110);
        break;
      case 4:  // Custom Colors
        deepColor = CRGB(Stage::primary());
        surfColor = CRGB(Stage::secondary());
        foamColor = blend(CRGB(Stage::secondary()), CRGB::White, 180);
        break;
      default:  // 0: Ocean Water
        deepColor = CRGB(0, 56, 178);
        surfColor = CRGB(0, 216, 255);
        foamColor = CRGB(228, 250, 255);
        break;
    }

    const EffectLook look = Stage::look(selected);
    const float baseRad = float(getModeBaseRotation(selected)) * SpatialRotation::kDegToRad;
    const float rc = cosf(baseRad), rs = sinf(baseRad);
    CRGB background = effectBackgroundColor;
    background.nscale8(effectBackgroundLevels[selected]);

    for (int i = 0; i < NUM_LEDS; ++i) {
      if (!renderPoints[i].valid()) {
        leds[i] = CRGB::Black;
        continue;
      }
      const float rx = renderPoints[i].x * rc - renderPoints[i].z * rs;
      const float rz = renderPoints[i].x * rs + renderPoints[i].z * rc;
      const SloshSample s = slosh.sample(rx * .0001f, renderPoints[i].height(), rz * .0001f);
      CRGB pixel = deepColor;
      pixel.nscale8(s.body);
      if (s.surface) {
        CRGB surf = surfColor;
        surf.nscale8(s.surface);
        pixel = blend(pixel, surf, s.surface);
      }
      if (s.foam) {
        CRGB fm = foamColor;
        fm.nscale8(s.foam);
        pixel += fm;
      }
      if (s.drop) {
        CRGB dr = blend(surfColor, foamColor, 160);
        dr.nscale8(s.drop);
        pixel += dr;
      }
      pixel.nscale8(look.intensity);
      leds[i] = pixel | background;
    }
    return;
  }


  const bool newEffect = EffectModes::volumetric(selected);
  const EffectLook look = Stage::look(selected);
  const float direction = look.direction < 0 ? -1.f : 1.f;
  const float audioGain = look.audio / 50.f;
  const float bassEnergy = fminf(1.5f,
      (audio.bass * 0.72f + fmaxf(0.f, audio.vibeBass - 0.5f) * 0.38f) * audioGain);
  const bool beatHit = !audio.silent && audioGain > 0.01f &&
      (audio.hits & (AudioHitKick | AudioHitBeat | AudioHitBassSpike));
  if (newEffect) {
    const bool entering = lastVolumeMode != selected;
    const float angle = volumeRotation.advance(elapsed, float(getModeBaseRotation(selected)),
        float(getModeRotationSpeed(selected)) * direction, entering) * SpatialRotation::kDegToRad;
    volume.advance(selected, elapsed * .001f, ringSpeed / 5.f, direction, angle,
        look.width / 16.f, look.turbulence / 40.f, look.persistence / 45.f,
        look.density / 100.f, bassEnergy);
    lastVolumeMode = selected;
  } else {
    lastVolumeMode = -1;
    effects.advance(selected, elapsed, ringSpeed, 16,
                    bassEnergy,
                    shockwaveSensitivity, float(getModeBaseRotation(selected)),
                    float(getModeRotationSpeed(selected)), direction,
                    look.turbulence / 40.f, fmaxf(.05f, look.width / 16.f),
                    fmaxf(.05f, look.persistence / 45.f),
                    fmaxf(.05f, look.density / 100.f), (Stage::directing && selected==33)?2*(*Stage::directing)[Stage::P0]:rotatingSegmentCount, beatHit);
  }
  if (!renderPoints) {
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    return;
  }
  CRGB wash = CRGB(Stage::primary());
  wash.nscale8(look.background);
  CRGB background = effectBackgroundColor;
  background.nscale8(selected == 33 ? 0 : effectBackgroundLevels[selected]);
  for (int i = 0; i < NUM_LEDS; ++i) {
    if (!renderPoints[i].valid()) {
      leds[i] = CRGB::Black;
      continue;
    }
    const auto levels = newEffect ? volume.sample(renderPoints[i]) : effects.sample(renderPoints[i]);
    CRGB primary = CRGB(Stage::primary()),
         secondary = CRGB(Stage::secondary());
    primary.nscale8(levels.first);
    secondary.nscale8(levels.second);
    primary.nscale8(look.intensity);
    secondary.nscale8(look.intensity);
    CRGB pixel = primary + secondary;
    if (look.background) {
      pixel += wash;
    }
    leds[i] = pixel | background;  // FastLED takes the maximum of each channel.
  }
}
