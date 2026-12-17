#include "studio.h"

// Edit this function and save. The desktop server rebuilds and replays the
// same input. Write one frame to leds[] without calling show() or delay().
void renderCustom(const SpatialPoint* points, const AudioFrame& audio,
                  uint32_t elapsedMs, bool entering) {
  static float phase;
  if (entering) phase = 0.f;
  phase = fmodf(phase + elapsedMs * .00005f * ringSpeed, 1.f);
  const float width = getEffectLook(customMode).width / 128.f;
  const float pulse = audio.silent ? 0.f : audio.bass * .5f;
  for (int i = 0; i < NUM_LEDS; ++i) {
    const auto& p = points[i];
    if (!p.valid()) {
      leds[i] = CRGB::Black;
      continue;
    }
    const float angle = p.angle / 65536.f;
    const float d = fabsf(remainderf(angle - phase + p.height() * 1.4f, 1.f));
    CRGB a = color1, b = color2;
    a.nscale8(uint8_t(255.f * fmaxf(0.f, 1.f - d / width)));
    b.nscale8(uint8_t(255.f * fmaxf(0.f, 1.f - (.5f - d) / width)));
    leds[i] = a + b + CRGB(70, 110, 160).nscale8(uint8_t(255.f * pulse));
  }
}
