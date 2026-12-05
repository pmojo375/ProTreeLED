#include "ledFunctions.h"
#include "audioLab.h"
#include "spatialMap.h"
#include "ringCalibration.h"
#include "webSockets.h"

void renderEffect(int selected, const AudioFrame& audio, uint32_t elapsed, bool entering) {
  switch (selected) {
  case 0: {
    const EffectLook look = getEffectLook(0);
    CRGB sparkA = color2, sparkB = color3, sparkC = color4, bg = color1;
    sparkA.nscale8(look.intensity);
    sparkB.nscale8(look.intensity);
    sparkC.nscale8(look.intensity);
    bg.nscale8(look.background);
    glitter(sparkA, sparkB, sparkC);
    static float fadeDebt = 0;
    fadeDebt += fadeAmount * (elapsed * 30.0f / 1000.0f) *
                (45.0f / fmaxf(1.0f, float(look.persistence)));
    uint8_t fade = fadeDebt > 255.0f ? 255 : uint8_t(fadeDebt);
    fadeDebt -= floorf(fadeDebt);
    if (fade)
      fadeTowardColor(leds, NUM_LEDS, bg, fade);
    break;
  }
  case 1: {
    colorWaves(inc_gHueState, elapsed);
    break;
  }
  case 2: {
    twinklingStars(color1, elapsed);
    break;
  }
  case 3: {
    candyCane(color1, color2, elapsed, entering);
    break;
  }
  case 4: {
    risingSparklesEffect(elapsed, entering);
    break;
  }
  case 5: {
    EVERY_N_SECONDS(SECONDS_PER_PALETTE) {
      chooseNextColorPalette(gTargetPalette);
    }

    EVERY_N_MILLISECONDS(10) {
      nblendPaletteTowardPalette(gCurrentPalette, gTargetPalette, 12);
    }

    drawTwinkles(leds);
    break;
  }
  case 6: {
    random16_add_entropy(random());
    Fire2012WithPalette(elapsed, entering);  // run simulation frame, using palette colors
    break;
  }
  case 7: {
    // Illuminate the half-open range [start, end).
    fill_solid(leds, NUM_LEDS, CRGB::Black);

    // Bounds check to prevent array overflow
    const int safeStart = constrain(startRange, 0, NUM_LEDS);
    const int safeEnd = constrain(endRange, 0, NUM_LEDS);

    for (int i = safeStart; i < safeEnd; i++) {
      leds[i] = CRGB::White;
    }
    break;
  }
  case 8: {
    drawGroups();
    break;
  }
  case 9: {
    auroraBorealis(elapsed, entering);
    break;
  }
  case 10: {
    spiralRings(elapsed, entering);
    break;
  }
  case 11: {
    expandingRings(elapsed, entering);
    break;
  }
  case 12: {
    chasingRings(elapsed, entering);
    break;
  }
  case 13: {
    gradientRings(elapsed, entering);
    break;
  }
  case 14: {
    twinklingRings();
    break;
  }
  case 15: {
    waveRings(elapsed, entering);
    break;
  }
  case 16: {
    singleRingTest();
    break;
  }
  case 17: {
    breathingEffect(elapsed);
    break;
  }
  case 18: {
    // Audio amplitude visualization
    audioAmplitudeEffect(audio);
    break;
  }
  case 19: {
    // FFT equalizer visualization
    fftEqualizerEffect(audio, elapsed, entering);
    break;
  }
  case 20: {
    // Spectrum waves across bass, midrange and treble regions
    audioColorSpectrumEffect(audio, elapsed, entering);
    break;
  }
  case 21: {
    snowfallEffect(elapsed, entering);
    break;
  }
  case 22: {
    bassRippleEffect(audio, elapsed, entering);
    break;
  }
  case 23:
  case 24: {
    drawSideEffect(selected == 24, elapsed, entering);
    break;
  }
  case 25:
  case 26:
  case 27:
  case 28:
  case 29:
  case 30:
  case 31:
  case 32:
  case 33:
  case 34: {
    renderSpatial(selected, audio, elapsed);
    break;
  }
  case 35:
  case 36:
  case 37: {
    renderAudioLab(selected, audio, elapsed, entering);
    break;
  }
  }
  // Stateless effects can safely receive a background without feeding it
  // into the next frame's particle/trail state.
  if ((selected >= 9 && selected <= 13) || selected == 15 ||
      (selected >= 17 && selected <= 22)) {
    CRGB bg = effectBackgroundColor;
    bg.nscale8(effectBackgroundLevels[selected]);
    for (int i = 0; i < NUM_LEDS; ++i) {
      leds[i].r = max(leds[i].r, bg.r);
      leds[i].g = max(leds[i].g, bg.g);
      leds[i].b = max(leds[i].b, bg.b);
    }
  }
}
