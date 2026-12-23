#include "stageSpace.h"

namespace Stage {
void composite(const Step& s, float dt, const AudioFrame& a) {
  static float time = 0, shock = 2;
  const int mask = s[Layers];
  if (!mask || !s[Opacity] || !s[Density] || !s[Power]) {
    shock = 2;
    return;
  }
  const float scaled = dt * s[Rate] * .01f;
  time += scaled;
  if (time > 2048)
    time -= 2048;
  shock += scaled;
  if ((mask & Shock) && !a.silent && shock > .25f &&
      (a.hits & (AudioHitBeatClock | AudioHitKick | AudioHitSpectralRise)))
    shock = 0;
  const float strength = s[Power] * .01f;
  const CRGB tint{uint32_t(s[Tint])};
  // Render into an independent layer, then blend its additive result by opacity.
  static CRGB layer[NUM_LEDS];
  for (int i = 0; i < NUM_LEDS; i++) {
    layer[i] = leds[i];
    leds[i] = CRGB::Black;
  }
  if (mask & Glitter)
    for (int n = 0; n < placed; n++) {
      int i = indices[n];
      if (hash(i, 21) < s[Density] * .01f)
        leds[i] += dim(mix(CRGB(255, 134, 14), tint, .38f),
                       strength * stripe(hash(i) + time * (.56f + hash(i, 4)), .076f));
    }
  for (int i = 0; i < 1 + s[Density] / 4; i++) {
    const float a = hash(i, 13), phase = hash(i, 39);
    if (mask & Snow) {
      float h = 1 - fract(phase + time * (.14f + .19f * a));
      glow(shell(h, a + .056f * sinf(4 * h + i)), .083f, mix(tint, CRGB::White, .76f), strength);
    }
    if (mask & Embers) {
      float h = fract(a + time * (.21f + .31f * phase));
      glow(shell(h, phase + .12f * h), .092f, mix(tint, CRGB(255, 43, 0), h), strength * (1 - h * h));
    }
    if ((mask & Bubbles) && i % 3 == 0) {
      float h = fract(phase + time * (.127f + .06f * a));
      glow(shell(h, a + .035f * cosf(i + h * 9)), .037f, tint, strength * .71f, .045f + .055f * h);
    }
    if ((mask & Stars) && i % 7 == 0) {
      float u = fract(phase + time * .58f);
      for (int k = 0; k < 8; k++) {
        float w = u - .016f * k;
        if (w > 0)
          glow(shell(1 - w, a + .46f * w), .094f, tint, strength * (1 - k * .125f));
      }
    }
  }
  if ((mask & Shock) && shock < 1.3f)
    glow({0, .22f, 0}, .05f + .001f * s[Density], tint, strength * (1 - shock * .58f), shock * .97f);
  for (int i = 0; i < NUM_LEDS; i++)
    leds[i] = layer[i] + dim(leds[i], s[Opacity] * .01f);
}
} // namespace Stage
