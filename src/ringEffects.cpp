#include "ledFunctions.h"
#include "effectInternals.h"
#include "spatialMap.h"
#include "spatialRotation.h"
#include "animationPrimitives.h"
#include <math.h>

using EffectInternals::motionFrames;
using EffectInternals::effectDirection;

// Spiral Rings - rotating pattern that spirals up the tree
void spiralRings(uint32_t elapsedMs, bool entering) {
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(10);
    const float totalDeg = rot.advance(
        elapsedMs, float(getModeBaseRotation(10)),
        float(getModeRotationSpeed(10)) * effectDirection(10), entering);
    const float rotTurns = totalDeg / 360.0f;
    const uint8_t colorShift = uint8_t(int(lroundf(rot.phaseDeg * (255.0f / 360.0f))));
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int ledsInRing = getLEDsInRing(ring);
        if (ledsInRing == 0) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int firstLED = getFirstLEDInRing(ring);
        int positionInRing = i - firstLED;
        
        // Create rotating pattern within each ring
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float angle = ((mapped ? p.angle / 65536.0f : float(positionInRing) / ledsInRing) + rotTurns) * TWO_PI;
        float spiral = height * maxRings * 0.3f;
        
        // Calculate brightness based on sine wave
        float wave = sinf(angle + spiral) * 0.5f + 0.5f;
        wave = powf(wave, 16.0f / fmaxf(1.0f, float(look.width)));
        uint8_t waveBrightness = wave * ringIntensity;

        
        // Use palette for color variation based on ring position
        uint8_t colorIndex = uint8_t(int(height * 255) + colorShift);
        CRGB color = ColorFromPalette(currentPalette, colorIndex, waveBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

// Expanding Rings - pulses that expand from bottom to top
void expandingRings(uint32_t elapsedMs, bool entering) {
    static float pulseOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(11);
    const float dir = effectDirection(11);
    const float turns = rot.advance(elapsedMs, float(getModeBaseRotation(11)),
        float(getModeRotationSpeed(11)) * dir, entering) / 360.0f;
    const float period = 1000.0f * 6.2831853f;
    pulseOffset = fmodf(pulseOffset + dir * ringSpeed * 2.0f * (elapsedMs * 30.0f / 1000.0f), period);
    if (pulseOffset < 0) pulseOffset += period;
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float pulsePhase = (pulseOffset / 1000.0) - (height * 3.0);
        float pulse = sin(pulsePhase) * 0.5 + 0.5;
        pulse = powf(fmaxf(0.0f, pulse), 16.0f / fmaxf(1.0f, float(look.width)));
        if (fabsf(turns) > 0.001f) {
            int ledsInRing = max(1, getLEDsInRing(ring));
            float ang = mapped ? p.angle / 65536.0f : float(i - getFirstLEDInRing(ring)) / ledsInRing;
            pulse *= 0.65f + 0.35f * (0.5f + 0.5f * sinf((ang + turns) * TWO_PI));
        }
        
        uint8_t pulseBrightness = pulse * ringIntensity;
        uint8_t colorIndex = uint8_t(height * 255);
        CRGB color = ColorFromPalette(currentPalette, colorIndex, pulseBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

void chasingRings(uint32_t elapsedMs, bool entering) {
    static float chaseOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(12);
    const float dir = effectDirection(12);
    const float turns = rot.advance(elapsedMs, float(getModeBaseRotation(12)),
        float(getModeRotationSpeed(12)) * dir, entering) / 360.0f;
    chaseOffset = fmodf(chaseOffset + dir * ringSpeed * 3.0f * (elapsedMs * 30.0f / 1000.0f), 1000.0f);
    if (chaseOffset < 0) chaseOffset += 1000.0f;
    const float reach = fmaxf(0.08f, 0.5f * (look.width / 16.0f));
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        float chasePhase = chaseOffset / 1000.0;
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float distance = fabs(height - fmod(chasePhase, 1.0));
        if (distance > 0.5) distance = 1.0 - distance;
        
        float intensity = 1.0 - (distance / reach);
        if (intensity < 0) intensity = 0;
        intensity = intensity * intensity;
        if (fabsf(turns) > 0.001f) {
            int ledsInRing = max(1, getLEDsInRing(ring));
            float ang = mapped ? p.angle / 65536.0f : float(i - getFirstLEDInRing(ring)) / ledsInRing;
            intensity *= 0.65f + 0.35f * (0.5f + 0.5f * sinf((ang + turns) * TWO_PI));
        }
        
        uint8_t ringBrightness = intensity * ringIntensity;
        CRGB color = color1;
        color.nscale8_video(ringBrightness);
        leds[i] = color;
    }
}

// Gradient Rings - smooth color gradient from bottom to top
void gradientRings(uint32_t elapsedMs, bool entering) {
    static float gradientOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(13);
    const float dir = effectDirection(13);
    const float rotTurns = rot.advance(
        elapsedMs, float(getModeBaseRotation(13)),
        float(getModeRotationSpeed(13)) * dir, entering) / 360.0f;
    gradientOffset = fmodf(gradientOffset + dir * ringSpeed * (elapsedMs * 30.0f / 1000.0f), 65535.0f);
    if (gradientOffset < 0) gradientOffset += 65535.0f;
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int ledsInRing = getLEDsInRing(ring);
        if (ledsInRing == 0) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int firstLED = getFirstLEDInRing(ring);
        int positionInRing = i - firstLED;
        
        // Gradient within ring
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float rawGrad = (mapped ? p.angle / 65536.0f : float(positionInRing) / ledsInRing) + rotTurns;
        float ringGradient = rawGrad - floorf(rawGrad);
        
        // Overall gradient from bottom to top
        float verticalGradient = height;
        
        // Use palette for gradient - perfect match!
        float huePosition = verticalGradient + ((float)gradientOffset / 65535.0);
        uint8_t colorIndex = int(huePosition * 255 + ringGradient * 30);
        
        uint8_t ringBrightness = ringIntensity;

        
        CRGB color = ColorFromPalette(currentPalette, colorIndex, ringBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

// Twinkling Rings - random rings twinkle
void twinklingRings() {
    static uint32_t lastUpdate = 0;
    static bool ringStates[100] = {false}; // Support up to 100 rings
    const int maxStoredRings = sizeof(ringStates) / sizeof(ringStates[0]);
    
    // Update ring states periodically
    int updateInterval = (ringSpeed > 0) ? (1000 / ringSpeed) : 1000;
    if (millis() - lastUpdate > updateInterval) {
        lastUpdate = millis();
        
        int maxRings = getRingCount();
        int ringsToProcess = min(maxRings, maxStoredRings);
        const int threshold = max(1, int(15 * getEffectLook(14).density / 100));
        // Randomly toggle rings
        for (int r = 0; r < ringsToProcess; r++) {
            if (random8() < threshold) { // density scales how many rings toggle
                ringStates[r] = !ringStates[r];
            }
        }
    }
    
    // Fade all LEDs
    fadeToBlackBy(leds, NUM_LEDS, 20);
    
    // Light up active rings
    int maxRings = getRingCount();
    int ringsToRender = min(maxRings, maxStoredRings);
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        SpatialPoint p{};
        if (spatialPoint(i, p) && maxRings > 0)
            ring = min(maxRings - 1, int(constrain(p.height(), 0.0f, 1.0f) * maxRings));
        if (ring >= 0 && ring < ringsToRender && ringStates[ring]) {
            uint8_t ringBrightness = ringIntensity;

            
            // Use palette with random variation for twinkling effect
            uint8_t colorIndex = (ring * 255 / maxRings) + random8(30);
            CRGB color = ColorFromPalette(currentPalette, colorIndex, ringBrightness, LINEARBLEND);
            leds[i] = color;
        }
    }
}

// Wave Rings - wave traveling up or down the tree
void waveRings(uint32_t elapsedMs, bool entering) {
    static float waveOffset = 0;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(15);
    const float dir = effectDirection(15);
    const float rotTurns = rot.advance(
        elapsedMs, float(getModeBaseRotation(15)),
        float(getModeRotationSpeed(15)) * dir, entering) / 360.0f;
    const float period = 1000.0f * 6.2831853f;
    waveOffset = fmodf(waveOffset + dir * ringSpeed * 2.0f * (elapsedMs * 30.0f / 1000.0f), period);
    if (waveOffset < 0) waveOffset += period;
    
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        int maxRings = getRingCount();
        if (ring < 0 || ring >= maxRings) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int ledsInRing = getLEDsInRing(ring);
        if (ledsInRing == 0) {
            leds[i] = CRGB::Black;
            continue;
        }
        
        int firstLED = getFirstLEDInRing(ring);
        int positionInRing = i - firstLED;
        
        // Wave traveling through rings
        SpatialPoint p{};
        const bool mapped = spatialPoint(i, p);
        const float height = mapped ? constrain(p.height(), 0.0f, 1.0f) : float(ring) / maxRings;
        float ringPosition = height;
        float wavePhase = ((float)waveOffset / 1000.0) - (ringPosition * 4.0);
        float wave = sin(wavePhase) * 0.5 + 0.5;
        wave = powf(fmaxf(0.0f, wave), 16.0f / fmaxf(1.0f, float(look.width)));
        
        // Add rotation within ring
        float rotation = ((mapped ? p.angle / 65536.0f : float(positionInRing) / ledsInRing) + rotTurns) * TWO_PI;
        float ringWave = sin(rotation + wavePhase) * 0.3 + 0.7;
        
        float combinedWave = wave * ringWave;
        uint8_t waveBrightness = combinedWave * ringIntensity;

        
        // Use palette for color based on ring and wave position
        uint8_t colorIndex = int(height * 255) + (waveOffset / 256);
        CRGB color = ColorFromPalette(currentPalette, colorIndex, waveBrightness, LINEARBLEND);
        leds[i] = color;
    }
}

// Single Ring Test - displays only one ring for testing tree parameters
void singleRingTest() {
    // Clear all LEDs
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    
    int maxRings = getRingCount();
    int ringToShow = testRingNumber;
    if (ringToShow < 0) ringToShow = 0;
    if (ringToShow >= maxRings) ringToShow = maxRings - 1;
    
    // Light up only the selected ring
    for (int i = 0; i < NUM_LEDS; i++) {
        int ring = getRingForLED(i);
        if (ring == ringToShow) {
            // Use palette for color variation around the ring
            int ledsInRing = getLEDsInRing(ring);
            int firstLED = getFirstLEDInRing(ring);
            int positionInRing = i - firstLED;
            
            uint8_t colorIndex = (positionInRing * 255 / ledsInRing);
            uint8_t ringBrightness = ringIntensity;

            
            CRGB color = ColorFromPalette(currentPalette, colorIndex, ringBrightness, LINEARBLEND);
            leds[i] = color;
        }
    }
}

// Spread flakes around each wrap and blend between vertical neighbors as they fall.
void snowfallEffect(uint32_t elapsedMs, bool entering) {
    static float phases[14];
    static bool seeded = false;
    static SpatialRotation::RotationTracker rot;
    const EffectLook look = getEffectLook(21);
    const float dir = effectDirection(21);
    const float rotTurns = rot.advance(elapsedMs, float(getModeBaseRotation(21)),
        float(getModeRotationSpeed(21)) * dir, entering) / 360.0f;
    const int flakes = max(1, int(14 * look.density / 100));
    const float turb = look.turbulence / 40.0f;
    const float reach = 0.065f * fmaxf(look.width / 16.0f, look.persistence / 45.0f);
    const int rings = getRingCount();
    CRGB bg = color1;
    bg.nscale8(look.background);
    fill_solid(leds, NUM_LEDS, look.background ? bg : CRGB::Black);
    float mappedY[14], mappedAngle[14];
    const float angularWidth = 0.09f * fmaxf(0.25f, look.width / 16.0f);
    for (int flake = 0; flake < flakes; ++flake) {
        float& phase = phases[flake];
        if (!seeded) phase = flake / float(flakes);
        float speed = (0.045f + ringSpeed * 0.009f) * (0.8f + (flake % 5) * 0.1f);
        phase = fmodf(phase + dir * elapsedMs * 0.001f * speed, 1.0f);
        if (phase < 0) phase += 1.0f;
        float along = dir >= 0 ? (1.0f - phase) : phase;
        float height = along * (rings + 1) - 1;
        int lower = int(floorf(height));
        float drift = sinf(phase * TWO_PI + flake) * 0.07f * turb;
        mappedY[flake] = dir >= 0 ? 1.08f - phase * 1.16f : -0.08f + phase * 1.16f;
        mappedAngle[flake] = flake * .618034f + drift + rotTurns;
        float angle = fmodf(1.0f + flake * 0.618034f + drift + rotTurns, 1.0f);
        if (angle < 0) angle += 1.0f;
        for (int ring = lower; ring <= lower + 1; ++ring) {
            if (ring < 0 || ring >= rings) continue;
            int pixel = getFirstLEDInRing(ring) + int(angle * getLEDsInRing(ring));
            if (pixel < 0 || pixel >= NUM_LEDS) continue;
            CRGB light = color1;
            light.nscale8(uint8_t(ringIntensity * (1.0f - fabsf(height - ring))));
            leds[pixel] += light;
        }
    }
    seeded = true;
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        if (!spatialPoint(i, p)) continue;
        leds[i] = look.background ? bg : CRGB::Black;
        for (int flake = 0; flake < flakes; ++flake) {
            const float dy = fabsf(p.height() - mappedY[flake]);
            if (dy >= reach) continue;
            const float da = fabsf(remainderf(p.angle / 65536.0f - mappedAngle[flake], 1.0f));
            const float light = (1 - dy / reach) * Animation::linearPulse(da, angularWidth);
            CRGB color = color1;
            color.nscale8(uint8_t(ringIntensity * light));
            leds[i] += color;
        }
    }
}

// Compare bass with a moving baseline; a sustained note should launch only one wave.
void bassRippleEffect(const AudioFrame& audio, uint32_t elapsedMs, bool entering) {
    struct Ripple { float position; float strength; uint8_t color; };
    static Ripple waves[6];
    static unsigned next = 0;
    static float baseline = 0;
    static bool armed = true;
    static uint32_t lastHit = 0;
    const EffectLook look = getEffectLook(22);
    const float dir = effectDirection(22);
    const float gain = look.audio / 50.0f;
    static SpatialRotation::RotationTracker rot;
    const float turns = rot.advance(elapsedMs, float(getModeBaseRotation(22)),
        float(getModeRotationSpeed(22)) * dir, entering) / 360.0f;
    uint32_t now = millis();
    if (entering) {
        for (auto& wave : waves) wave.strength = 0;
        baseline = 0;
        armed = true;
        lastHit = now - 160;
    }
    float bass = 0;
    for (int i = 0; i < 4; ++i) bass = fmaxf(bass, audio.bands[i]);
    bass = fminf(1.5f, bass * gain);
    float rise = bass - baseline;
    if (rise < 0.04f) armed = true;
    float travel = dir * elapsedMs * (0.00045f + ringSpeed * 0.000055f);
    for (auto& wave : waves) wave.position += travel;
    if (armed && rise > 0.14f && now - lastHit >= 160) {
        waves[next] = {dir >= 0 ? 0.0f : 1.0f, bass, random8()};
        next = (next + 1) % 6;
        lastHit = now;
        armed = false;
    }
    baseline += Animation::smoothingTimeConstant(float(elapsedMs), 350.0f) * rise;
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    int rings = getRingCount();
    float width = fmaxf(0.09f, 1.25f / max(1, rings)) * (look.width / 16.0f);
    float life = look.persistence / 45.0f;
    for (auto& wave : waves) {
        if (dir >= 0 ? wave.position > 1 + width * life : wave.position < -width * life)
            wave.strength = 0;
        if (wave.strength == 0) continue;
        for (int r = 0; r < rings; ++r) {
            float height = r / float(max(1, rings - 1));
            float edge = Animation::linearPulse(height - wave.position, width);
            if (edge <= 0) continue;
            CRGB color = ColorFromPalette(currentPalette, wave.color,
                uint8_t(ringIntensity * wave.strength * edge), LINEARBLEND);
            int first = getFirstLEDInRing(r);
            int end = first + getLEDsInRing(r);
            for (int i = first; i < end; ++i) leds[i] += color;
        }
    }
    // Replace the fallback ring rendering for measured LEDs.
    const bool tilted = fabsf(turns) > 0.001f;
    const float tiltCos = tilted ? cosf(turns * TWO_PI) : 0.f;
    const float tiltSin = tilted ? sinf(turns * TWO_PI) : 0.f;
    for (int i = 0; i < NUM_LEDS; ++i) {
        SpatialPoint p{};
        if (!spatialPoint(i, p)) continue;
        leds[i] = CRGB::Black;
        float y = constrain(p.height(), 0.0f, 1.0f);
        float tilt = 0;
        if (tilted)
            tilt = ((p.x * tiltCos - p.z * tiltSin) * 0.0001f) * 0.35f;
        for (const auto& wave : waves) {
            float edge = Animation::linearPulse(y - (wave.position + tilt), width);
            if (wave.strength > 0 && edge > 0)
                leds[i] += ColorFromPalette(currentPalette, wave.color,
                    uint8_t(ringIntensity * wave.strength * edge), LINEARBLEND);
        }
    }
}
