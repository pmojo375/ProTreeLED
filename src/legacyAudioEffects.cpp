#include "stageSpace.h"
#include "ledFunctions.h"
#include "spatialMap.h"
#include "spatialRotation.h"
#include "effectInternals.h"
#include "animationPrimitives.h"
#include <math.h>

using EffectInternals::effectDirection;

namespace {
float sampleCircular(const float* bands, float pos) {
    float wrapped = fmodf(pos, float(FFT_BANDS));
    if (wrapped < 0.f) wrapped += float(FFT_BANDS);
    const int i0 = int(wrapped) % FFT_BANDS;
    const int i1 = (i0 + 1) % FFT_BANDS;
    const float frac = wrapped - floorf(wrapped);
    return bands[i0] + (bands[i1] - bands[i0]) * frac;
}
} // namespace

// A smooth, three-color VU meter with an antialiased leading edge and falling peak-hold cap.
void audioAmplitudeEffect(const AudioFrame& audio) {
    const EffectLook look = Stage::look(18);
    const float gain = look.audio / 50.0f;
    const float level = Animation::clamp01(audio.level * gain);
    const float peak = fmaxf(level, Animation::clamp01(audio.peakLevel * gain));
    const float bassPulse = 0.85f + 0.15f * Animation::clamp01(audio.bass * gain);

    CRGB bg = CRGB(Stage::primary());
    bg.nscale8(look.background);

    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float y = mapped ? Animation::clamp01(p.height()) : float(i) / float(NUM_LEDS - 1);
        CRGB out = bg;

        if (level > 0.001f) {
            // Smooth antialiased edge avoids jumpy steps on sparse tree branches.
            const float fill = Animation::clamp01((level - y + 0.025f) / 0.05f);
            if (fill > 0.f) {
                CRGB bar = blend(CRGB(Stage::primary()), CRGB(Stage::secondary()), uint8_t(y * 255.f));
                const float crest = Animation::smoothPulse(y - level, 0.032f);
                if (crest > 0.f) {
                    bar = blend(bar, color3, uint8_t(crest * 210.f));
                }
                bar.nscale8(uint8_t(fminf(255.f, look.intensity * fill * bassPulse)));
                out += bar;
            }
        }

        // Falling peak-hold ring in color3 when above the active fill.
        if (peak > 0.02f) {
            const float cap = Animation::smoothPulse(y - peak, 0.028f);
            if (cap > 0.f) {
                CRGB capColor = color3;
                capColor.nscale8(uint8_t(look.intensity * cap));
                out += capColor;
            }
        }
        leds[i] = out;
    }
}

// Smooth 16-band radial FFT equalizer with angular interpolation and falling peak-hold caps.
void fftEqualizerEffect(const AudioFrame& audio, uint32_t elapsedMs, bool entering) {
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = Stage::look(19);
    const float gain = look.audio / 50.0f;
    const uint16_t angleOffset = SpatialRotation::angleOffset16(rot.advance(
        elapsedMs, float(getModeBaseRotation(19)),
        float(getModeRotationSpeed(19)) * effectDirection(19), entering));

    CRGB bg = CRGB(Stage::primary());
    bg.nscale8(look.background);

    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        float bandPos;
        float y;
        if (mapped) {
            const uint16_t rotatedAngle = uint16_t(p.angle + angleOffset);
            bandPos = (float(rotatedAngle) / 65536.f) * float(FFT_BANDS);
            y = Animation::clamp01(p.height());
        } else {
            const int band = i * FFT_BANDS / NUM_LEDS;
            const int first = band * NUM_LEDS / FFT_BANDS;
            const int end = (band + 1) * NUM_LEDS / FFT_BANDS;
            bandPos = float(band);
            y = end > first ? float(i - first) / float(end - first) : 0.f;
        }

        const float bandLevel = Animation::clamp01(sampleCircular(audio.bands, bandPos) * gain);
        const float peakLevel = fmaxf(bandLevel, Animation::clamp01(sampleCircular(audio.bandPeaks, bandPos) * gain));
        const uint8_t hue = uint8_t(fmodf(bandPos, float(FFT_BANDS)) * (215.f / float(FFT_BANDS)));

        CRGB out = bg;
        if (bandLevel > 0.005f) {
            const float fill = Animation::clamp01((bandLevel - y + 0.03f) / 0.06f);
            if (fill > 0.f) {
                const float tip = Animation::smoothPulse(y - bandLevel, 0.04f);
                const uint8_t sat = uint8_t(255.f - 110.f * tip);
                const uint8_t val = uint8_t(look.intensity * fill);
                out += CRGB(CHSV(hue, sat, val));
            }
        }

        // Crisp bright peak-hold dot hovering above each frequency band.
        if (peakLevel > 0.03f) {
            const float cap = Animation::smoothPulse(y - peakLevel, 0.026f);
            if (cap > 0.f) {
                out += CRGB(CHSV(hue, 80, uint8_t(look.intensity * cap)));
            }
        }
        leds[i] = out;
    }
}

// Lay bass, mids and treble up the tree with smooth crossfading, beat punctuation, and spectral drift.
void audioColorSpectrumEffect(const AudioFrame& audio, uint32_t elapsedMs, bool entering) {
    static float hue = 0, phase = 0, beatFlash = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = Stage::look(20);
    const float gain = look.audio / 50.0f;
    const uint16_t angleOffset = SpatialRotation::angleOffset16(rot.advance(
        elapsedMs, float(getModeBaseRotation(20)),
        float(getModeRotationSpeed(20)) * effectDirection(20), entering));
    const float seconds = fminf(0.15f, elapsedMs * 0.001f);
    if (entering) {
        beatFlash = 0.f;
    }
    if (!audio.silent && (audio.hits & (AudioHitBeat | AudioHitKick))) {
        beatFlash = 1.f;
    } else {
        beatFlash *= Animation::decayFactor(seconds, 6.5f);
    }

    hue = fmodf(hue + effectDirection(20) * seconds * audioColorSpeed * (0.25f + audio.level), 256.f);
    if (hue < 0.f) hue += 256.f;
    phase = fmodf(phase + seconds * audioWaveSpeed * 2.f, 256.f);

    const float regions[3] = {
        Animation::clamp01((audio.bass * 0.75f + fmaxf(0.f, audio.vibeBass - 0.5f) * 0.35f) * gain),
        Animation::clamp01((audio.mid * 0.75f + fmaxf(0.f, audio.vibeMid - 0.5f) * 0.35f) * gain),
        Animation::clamp01((audio.treble * 0.75f + fmaxf(0.f, audio.vibeTreble - 0.5f) * 0.35f) * gain),
    };
    CRGB bg = CRGB(Stage::primary());
    bg.nscale8(look.background);

    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? Animation::clamp01(p.height()) : float(i) / float(NUM_LEDS - 1);
        const float pos = 2.0f * height;
        const int from = pos < 1.f ? 0 : 1;
        const float level = regions[from] + (regions[from + 1] - regions[from]) * (pos - from);
        const int angle = mapped ? (uint16_t(p.angle + angleOffset) >> 8) : 0;
        const uint8_t wave = sin8(uint8_t(int(height * 512.f) + angle - int(phase)));
        const float beatLift = beatFlash * (1.f - 0.55f * height) * 0.28f;
        const float energy = Animation::clamp01(level * (0.38f + 0.62f * (wave / 255.f)) + beatLift);
        const uint8_t value = uint8_t(energy * float(look.intensity));
        const uint8_t sat = uint8_t(230 - int(beatFlash * 45.f));
        CRGB color = CHSV(uint8_t(int(hue) + int(height * 160.f) + angle / 4), sat, value);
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
