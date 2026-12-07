#include "ledFunctions.h"
#include "audioLab.h"
#include "spatialMap.h"
#include "ringCalibration.h"
#include "webSockets.h"

namespace {
struct RenderFrame {
  int selected;
  const AudioFrame& audio;
  uint32_t elapsed;
  bool entering;
};
using RenderFn = void (*)(const RenderFrame&);

void renderMode0(const RenderFrame& frame) {

    const EffectLook look = getEffectLook(0);
    CRGB sparkA = color2, sparkB = color3, sparkC = color4, bg = color1;
    sparkA.nscale8(look.intensity);
    sparkB.nscale8(look.intensity);
    sparkC.nscale8(look.intensity);
    bg.nscale8(look.background);
    glitter(sparkA, sparkB, sparkC);
    static float fadeDebt = 0;
    fadeDebt += fadeAmount * (frame.elapsed * 30.0f / 1000.0f) *
                (45.0f / fmaxf(1.0f, float(look.persistence)));
    uint8_t fade = fadeDebt > 255.0f ? 255 : uint8_t(fadeDebt);
    fadeDebt -= floorf(fadeDebt);
    if (fade)
      fadeTowardColor(leds, NUM_LEDS, bg, fade);
}

void renderMode1(const RenderFrame& frame) {

    colorWaves(inc_gHueState, frame.elapsed);
}

void renderMode2(const RenderFrame& frame) {

    twinklingStars(color1, frame.elapsed);
}

void renderMode3(const RenderFrame& frame) {

    candyCane(color1, color2, frame.elapsed, frame.entering);
}

void renderMode4(const RenderFrame& frame) {

    risingSparklesEffect(frame.elapsed, frame.entering);
}

void renderMode5(const RenderFrame& frame) {

    EVERY_N_SECONDS(SECONDS_PER_PALETTE) {
      chooseNextColorPalette(gTargetPalette);
    }

    EVERY_N_MILLISECONDS(10) {
      nblendPaletteTowardPalette(gCurrentPalette, gTargetPalette, 12);
    }

    drawTwinkles(leds);
}

void renderMode6(const RenderFrame& frame) {

    random16_add_entropy(random());
    Fire2012WithPalette(frame.elapsed, frame.entering);  // run simulation frame, using palette colors
}

void renderMode7(const RenderFrame& frame) {

    // Illuminate the half-open range [start, end).
    fill_solid(leds, NUM_LEDS, CRGB::Black);

    // Bounds check to prevent array overflow
    const int safeStart = constrain(startRange, 0, NUM_LEDS);
    const int safeEnd = constrain(endRange, 0, NUM_LEDS);

    for (int i = safeStart; i < safeEnd; i++) {
      leds[i] = CRGB::White;
    }
}

void renderMode8(const RenderFrame& frame) {

    drawGroups();
}

void renderMode9(const RenderFrame& frame) {

    auroraBorealis(frame.elapsed, frame.entering);
}

void renderMode10(const RenderFrame& frame) {

    spiralRings(frame.elapsed, frame.entering);
}

void renderMode11(const RenderFrame& frame) {

    expandingRings(frame.elapsed, frame.entering);
}

void renderMode12(const RenderFrame& frame) {

    chasingRings(frame.elapsed, frame.entering);
}

void renderMode13(const RenderFrame& frame) {

    gradientRings(frame.elapsed, frame.entering);
}

void renderMode14(const RenderFrame& frame) {

    twinklingRings();
}

void renderMode15(const RenderFrame& frame) {

    waveRings(frame.elapsed, frame.entering);
}

void renderMode16(const RenderFrame& frame) {

    singleRingTest();
}

void renderMode17(const RenderFrame& frame) {

    breathingEffect(frame.elapsed);
}

void renderMode18(const RenderFrame& frame) {

    // Audio amplitude visualization
    audioAmplitudeEffect(frame.audio);
}

void renderMode19(const RenderFrame& frame) {

    // FFT equalizer visualization
    fftEqualizerEffect(frame.audio, frame.elapsed, frame.entering);
}

void renderMode20(const RenderFrame& frame) {

    // Spectrum waves across bass, midrange and treble regions
    audioColorSpectrumEffect(frame.audio, frame.elapsed, frame.entering);
}

void renderMode21(const RenderFrame& frame) {

    snowfallEffect(frame.elapsed, frame.entering);
}

void renderMode22(const RenderFrame& frame) {

    bassRippleEffect(frame.audio, frame.elapsed, frame.entering);
}

void renderMode23(const RenderFrame& frame) {

    drawSideEffect(frame.selected == 24, frame.elapsed, frame.entering);
}

void renderMode25(const RenderFrame& frame) {

    renderSpatial(frame.selected, frame.audio, frame.elapsed);
}

void renderMode35(const RenderFrame& frame) {

    renderAudioLab(frame.selected, frame.audio, frame.elapsed, frame.entering);
}

constexpr RenderFn renderers[] = {
  renderMode0, // 0
  renderMode1, // 1
  renderMode2, // 2
  renderMode3, // 3
  renderMode4, // 4
  renderMode5, // 5
  renderMode6, // 6
  renderMode7, // 7
  renderMode8, // 8
  renderMode9, // 9
  renderMode10, // 10
  renderMode11, // 11
  renderMode12, // 12
  renderMode13, // 13
  renderMode14, // 14
  renderMode15, // 15
  renderMode16, // 16
  renderMode17, // 17
  renderMode18, // 18
  renderMode19, // 19
  renderMode20, // 20
  renderMode21, // 21
  renderMode22, // 22
  renderMode23, // 23
  renderMode23, // 24
  renderMode25, // 25
  renderMode25, // 26
  renderMode25, // 27
  renderMode25, // 28
  renderMode25, // 29
  renderMode25, // 30
  renderMode25, // 31
  renderMode25, // 32
  renderMode25, // 33
  renderMode25, // 34
  renderMode35, // 35
  renderMode35, // 36
  renderMode35, // 37
};
static_assert(sizeof(renderers) / sizeof(renderers[0]) == EffectModes::kCount,
              "Every effect must have a renderer");
} // namespace

void renderEffect(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering) {
  if (!EffectModes::valid(selected)) return;
  renderers[selected]({selected, audio, elapsed, entering});
  // Stateless effects can safely receive a background without feeding it
  // into the next frame's particle/trail state.
  if (EffectModes::supportsBackgroundOverlay(selected)) {
    CRGB bg = effectBackgroundColor;
    bg.nscale8(effectBackgroundLevels[selected]);
    for (int i = 0; i < NUM_LEDS; ++i) {
      leds[i].r = max(leds[i].r, bg.r);
      leds[i].g = max(leds[i].g, bg.g);
      leds[i].b = max(leds[i].b, bg.b);
    }
  }
}
