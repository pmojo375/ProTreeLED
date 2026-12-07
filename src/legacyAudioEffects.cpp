#include "ledFunctions.h"
#include "spatialMap.h"
#include "spatialRotation.h"
#include <math.h>

namespace {
float effectDirection(int mode) { return getEffectLook(mode).direction < 0 ? -1.0f : 1.0f; }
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


