#include "ledFunctions.h"
#include "audioLab.h"
#include "showOff.h"
#include "stageSpace.h"
#include "spatialMap.h"
#include "ringCalibration.h"
#include "ledGroups.h"

namespace {
struct RenderFrame {
  int selected;
  const AudioFrame& audio;
  uint32_t elapsed;
  bool entering;
};
using RenderFn = void (*)(const RenderFrame&);

void renderGlitter(const RenderFrame& frame) {
    const EffectLook look = Stage::look(0);
    CRGB sparkA = CRGB(Stage::secondary()), sparkB = color3, sparkC = color4, bg = CRGB(Stage::primary());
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

void renderColorWaves(const RenderFrame& frame) {
    colorWaves(inc_gHueState, frame.elapsed);
}

void renderStars(const RenderFrame& frame) {
    twinklingStars(CRGB(Stage::primary()), frame.elapsed);
}

void renderCandyCane(const RenderFrame& frame) {
    candyCane(CRGB(Stage::primary()), CRGB(Stage::secondary()), frame.elapsed, frame.entering);
}

void renderRisingSparkles(const RenderFrame& frame) {
    risingSparklesEffect(frame.elapsed, frame.entering);
}

void renderTwinkleFox(const RenderFrame& frame) {
    EVERY_N_SECONDS(SECONDS_PER_PALETTE) {
      chooseNextColorPalette(gTargetPalette);
    }

    EVERY_N_MILLISECONDS(10) {
      nblendPaletteTowardPalette(gCurrentPalette, gTargetPalette, 12);
    }

    drawTwinkles(leds);
}

void renderFire(const RenderFrame& frame) {
    random16_add_entropy(random());
    Fire2012WithPalette(frame.elapsed, frame.entering);  // run simulation frame, using palette colors
}

void renderRange(const RenderFrame& frame) {
    // Illuminate the half-open range [start, end).
    fill_solid(leds, NUM_LEDS, CRGB::Black);

    // Bounds check to prevent array overflow
    const int safeStart = constrain(Stage::parameter(Stage::P0,startRange), 0, NUM_LEDS);
    const int safeEnd = constrain(Stage::parameter(Stage::P1,endRange), 0, NUM_LEDS);

    for (int i = safeStart; i < safeEnd; i++) {
      leds[i] = Stage::directing ? CRGB(Stage::primary()) : CRGB::White;
    }
}

void renderGroups(const RenderFrame& frame) {
  LedGroup snapshot[5];
  copyGroups(snapshot);
  const CRGB colors[] = {CRGB::White, CRGB::Red, CRGB::Blue, CRGB::Green, CRGB::Yellow};
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  for (int g = 0; g < 5; ++g) {
    for (int i = 0; i < NUM_LEDS; ++i) {
      if (snapshot[g][i]) leds[i] = colors[g];
    }
  }
}

void renderAurora(const RenderFrame& frame) {
    auroraBorealis(frame.elapsed, frame.entering);
}

void renderSpiralRings(const RenderFrame& frame) {
    spiralRings(frame.elapsed, frame.entering);
}

void renderExpandingRings(const RenderFrame& frame) {
    expandingRings(frame.elapsed, frame.entering);
}

void renderChasingRings(const RenderFrame& frame) {
    chasingRings(frame.elapsed, frame.entering);
}

void renderGradientRings(const RenderFrame& frame) {
    gradientRings(frame.elapsed, frame.entering);
}

void renderTwinklingRings(const RenderFrame& frame) {
    twinklingRings(frame.elapsed, frame.entering);
}

void renderWaveRings(const RenderFrame& frame) {
    waveRings(frame.elapsed, frame.entering);
}

void renderRingTest(const RenderFrame& frame) {
    singleRingTest();
}

void renderBreathing(const RenderFrame& frame) {
    breathingEffect(frame.elapsed);
}

void renderAmplitude(const RenderFrame& frame) {
    // Audio amplitude visualization
    audioAmplitudeEffect(frame.audio);
}

void renderEqualizer(const RenderFrame& frame) {
    // FFT equalizer visualization
    fftEqualizerEffect(frame.audio, frame.elapsed, frame.entering);
}

void renderSpectrum(const RenderFrame& frame) {
    // Spectrum waves across bass, midrange and treble regions
    audioColorSpectrumEffect(frame.audio, frame.elapsed, frame.entering);
}

void renderSnowfall(const RenderFrame& frame) {
    snowfallEffect(frame.elapsed, frame.entering);
}

void renderBassRipples(const RenderFrame& frame) {
    bassRippleEffect(frame.audio, frame.elapsed, frame.entering);
}

void renderSides(const RenderFrame& frame) {
    drawSideEffect(frame.selected == 24, frame.elapsed, frame.entering);
}

void renderMapped(const RenderFrame& frame) {
    renderSpatial(frame.selected, frame.audio, frame.elapsed);
}

void renderMusicLab(const RenderFrame& frame) {
    renderAudioLab(frame.selected, frame.audio, frame.elapsed, frame.entering);
}

void renderShowOff(const RenderFrame& frame) {
  static uint32_t positionMs = 0;
  constexpr uint32_t period = ShowOff::duration * 1000;
  positionMs = frame.entering ? 0 : (positionMs + frame.elapsed % period) % period;
  ShowOff::render(positionMs, Stage::look(frame.selected).intensity);
}

void renderStage(const RenderFrame& frame) {
  Stage::renderScene(frame.selected, frame.elapsed, frame.entering);
}

constexpr RenderFn renderers[] = {
  renderGlitter, // 0
  renderColorWaves, // 1
  renderStars, // 2
  renderCandyCane, // 3
  renderRisingSparkles, // 4
  renderTwinkleFox, // 5
  renderFire, // 6
  renderRange, // 7
  renderGroups, // 8
  renderAurora, // 9
  renderSpiralRings, // 10
  renderExpandingRings, // 11
  renderChasingRings, // 12
  renderGradientRings, // 13
  renderTwinklingRings, // 14
  renderWaveRings, // 15
  renderRingTest, // 16
  renderBreathing, // 17
  renderAmplitude, // 18
  renderEqualizer, // 19
  renderSpectrum, // 20
  renderSnowfall, // 21
  renderBassRipples, // 22
  renderSides, // 23
  renderSides, // 24
  renderMapped, // 25
  renderMapped, // 26
  renderMapped, // 27
  renderMapped, // 28
  renderMapped, // 29
  renderMapped, // 30
  renderMapped, // 31
  renderMapped, // 32
  renderMapped, // 33
  renderMapped, // 34
  renderMusicLab, // 35
  renderMusicLab, // 36
  renderMusicLab, // 37
  renderMapped, // 38 Orbital Energy
  renderMapped, // 39 Liquid Fill
  renderMapped, // 40 Gravity Well
  renderStage, // 41 Lightning Storm
  renderMapped, // 42 Lava Lamp
  renderMapped, // 43 Liquid Slosh
  renderShowOff, // 44 Show Off
  renderStage, // 45 Interactive Snow Globe
  renderStage, // 46 Christmas Tree Ignition
  renderStage, // 47 Interactive Magic Wand
  renderStage, // 48 Frozen Christmas
  nullptr, // 49 Director resolves to an existing renderer in Stage::frame
  renderStage, // 50 Blizzard

};
static_assert(sizeof(renderers) / sizeof(renderers[0]) == EffectModes::kCount,
              "Every effect must have a renderer");
} // namespace

void renderEffect(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering) {
  if (!EffectModes::valid(selected) || !renderers[selected]) return;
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
