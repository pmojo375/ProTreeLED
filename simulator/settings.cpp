#include <cstdio>
#include <initializer_list>
#include "studio.h"
#include "stage.h"
#include "showOff.h"
#include "audioLab.h"
#include "reactorMix.h"
#include "ledGroups.h"
#include "ringCalibration.h"

bool simulateMotion = true;

namespace {
EffectLook look;
int baseRotation, rotationSpeed, selected;

// One list drives the browser controls and the native request decoder.
// Request values are signed little-endian 32-bit integers in display order.
struct Controls {
  bool describe;
  bool first = true;
  bool valid = true;
  const int32_t* input = nullptr;
  int remaining = 0;

  int value(const char* key, int low, int high, int initial) {
    if (describe) {
      printf("%s[\"%s\",%d,%d,%d]", first ? "" : ",", key, low, high, initial);
      first = false;
      return initial;
    }
    int32_t v;
    if (input && remaining > 0) {
      v = *input++;
      --remaining;
    } else if (input || fread(&v, sizeof(v), 1, stdin) != 1) {
      valid = false;
      return initial;
    }
    if (v < low || v > high) {
      valid = false;
      return initial;
    }
    return v;
  }

  template<class T> void slider(const char* name, T& v, int lo, int hi) {
    v = value(name, lo, hi, v);
  }
  void color(const char* name, CRGB& c) {
    c = CRGB(uint32_t(value(name, 0, 0xffffff, (c.r << 16) | (c.g << 8) | c.b)));
  }
  void reactor(int mode) {
    for (int i = 0; i < ReactorControlCount; ++i) {
      if (mode != 36 && i <= ReactorStyle) continue;
      if (mode == 35 && (i == ReactorBpmSync || i == ReactorShowLead)) continue;
      auto& s = reactorMix[i];
      s.value.store(value(s.key, 0, s.maximum, s.value.load()));
    }
    slider("Lab Gain", labGain, 0, 300);
    slider("Lab Speed", labSpeed, 1, 100);
    slider("Lab Decay", labDecay, 0, 100);
  }

  void configure(int m) {
    look = SpatialRotation::defaultEffectLook(m);
    rotationSpeed = SpatialRotation::defaultModeRotationSpeed(m);
    if (m == Stage::Director) return;
    if ((m >= Stage::Globe && m <= Stage::Frozen) || m == Stage::Storm || m == Stage::Blizzard) {
      Stage::Step s=Stage::defaults(m);
      for(int i=Stage::Primary;i<Stage::Count;i++) {
        if(i==Stage::Brightness || i==Stage::Speed || i==Stage::Reveal || i==Stage::FadeMs) continue;
        auto f=Stage::field(m,i);
        if(!f.name) break;
        if(m==Stage::Globe && i==Stage::P5) s[i]=1;
        s[i]=value(i==Stage::Tint?"Layer tint":f.name,f.low,f.high,s[i]);
      }
      if(!Stage::valid(s)) valid=false;
      if(!describe && valid) Stage::configure(s);
      if (m != Stage::Storm) return;
    }
    if (m == 44) return slider("Flash level", look.intensity, 0, 255);
    if (EffectModes::audioLab(m)) return reactor(m);
    const auto oneOf = [m](std::initializer_list<int> modes) {
      return std::find(modes.begin(), modes.end(), m) != modes.end();
    };
    const bool spatial = EffectModes::spatial(m);
    const bool custom = m == customMode;
    if (custom) {
      color1 = CRGB(0, 235, 185);
      color2 = CRGB(255, 35, 105);
    }
    if (oneOf({0,2,3,9,12,18,19,20,21,23,24}) || (spatial && m!=Stage::Storm) || custom)
      color("Color 1", color1);
    if (oneOf({0,3,18,23,24}) || (spatial && m!=Stage::Storm) || custom)
      color("Color 2", color2);
    if (m == 0 || m == 18) color("Color 3", color3);
    if (m == 0) color("Color 4", color4);

    if (m == 0) slider("Fade Amount", fadeAmount, 0, 255);
    if (m == 1) slider("Cycle Hue", inc_gHueState, 0, 1);
    if (m == 5) {
      slider("Twinkle Speed", twinkleSpeed, 0, 8);
      slider("Twinkle Density", twinkleDensity, 0, 8);
    }
    if (m == 7) {
      slider("Start LED", startRange, 0, NUM_LEDS-1);
      slider("End (exclusive)", endRange, 1, NUM_LEDS);
    }
    if (m == 9) {
      slider("Aurora Speed", auroraSpeed, 1, 20);
      slider("Aurora Intensity", auroraIntensity, 50, 255);
      slider("Aurora Wave Count", auroraWaveCount, 1, 10);
      slider("Aurora Color Range", auroraColorRange, 20, 120);
    }
    if (m == 16) slider("Test Ring Number", testRingNumber, 0, 50);
    if (m == 17) {
      slider("Breathing Rate", breathingRate, 1, 100);
      slider("Breathing Variability", breathingVariability, 0, 50);
      slider("Breath Hold Time", breathHoldTime, 0, 100);
    }
    if (m == 20) {
      slider("Audio Color Speed", audioColorSpeed, 1, 100);
      slider("Audio Wave Speed", audioWaveSpeed, 1, 100);
    }
    if (m == 29) slider("Shockwave Sensitivity", shockwaveSensitivity, 0, 100);
    if (m == 33) rotatingSegmentCount = 2 * value("Segment pairs", 1, 8, 2);
    if (m == 43) {
      auto s = getSloshConfig();
      slider("Simulate tilt", simulateMotion, 0, 1);
      slider("Liquid style", s.style, 0, 4);
      slider("Fill", s.fill, 15, 85);
      slider("Viscosity", s.viscosity, 0, 100);
      slider("Motion gain", s.gain, 20, 200);
      setSloshConfig(s.fill, s.viscosity, s.gain, s.style);
    }
    if (oneOf({1,2,4,6,11,12,13,14,15,21,22,23,24,27,28,29,30,31,32,34})
        || EffectModes::volumetric(m) || custom)
      slider("Speed", ringSpeed, 1, 30);
    if ((m >= 10 && m <= 17) || (m >= 21 && m <= 24))
      slider("Ring Intensity", ringIntensity, 0, 255);
    if (SpatialRotation::modeSupportsRotation(m)) {
      if (m != 43) slider("Rotation °/s", rotationSpeed, -180, 180);
      slider("Base angle", baseRotation, -180, 180);
    }
    if (m != 43 && SpatialRotation::modeSupportsDirection(m))
      look.direction = value("Reverse", 0, 1, 0) ? -1 : 1;
    if (m <= 4 || m == 6 || (m >= 18 && m <= 20) || spatial)
      slider("Intensity", look.intensity, 0, 255);
    if (oneOf({4,6,10,11,12,15,21,22}) || (spatial && m != 33 && m != 43) || custom)
      slider("Width", look.width, 1, custom ? 64 : 255);
    if (oneOf({2,4,6,14,21,27,28,32,38,41,42}))
      slider("Density", look.density, 1, 100);
    if (oneOf({6,9,21,27,28,30,31,32,39,41}))
      slider("Turbulence", look.turbulence, 0, 100);
    if (oneOf({0,2,4,6,21,22,24,27,28,29,30,31,32,38,41}))
      slider("Persistence", look.persistence, 1, 100);
    if (EffectModes::usesAudio(m)) slider("Audio influence", look.audio, 0, 100);
    if (m == 0 || m == 5 || (m >= 18 && m <= 21) || (spatial && m != 43))
      slider("Background", look.background, 0, 255);
    if (EffectModes::supportsBackgroundOverlay(m) || (spatial && m != 33)) {
      color("Overlay color", effectBackgroundColor);
      slider("Overlay level", effectBackgroundLevels[m], 0, 255);
    }
    if (EffectModes::needsRingMap(m)) {
      const int bottom = bottomRingLEDs, middle = middleRingLEDs, top = topRingLEDs;
      slider("Bottom Ring LEDs", bottomRingLEDs, 20, 150);
      slider("Middle Ring LEDs", middleRingLEDs, 5, 50);
      slider("Top Ring LEDs", topRingLEDs, 5, 50);
      if (bottom != bottomRingLEDs || middle != middleRingLEDs || top != topRingLEDs)
        invalidateRingMap();
    }
  }
};
} // namespace

void describeModes() {
  printf("[");
  for (int m = 0; m <= customMode; ++m) {
    const char* name = m == customMode ? "Custom" : EffectModes::descriptors[m].name;
    printf("%s{\"name\":\"%s\",\"audio\":%s,\"fields\":[", m ? "," : "", name,
           EffectModes::usesAudio(m) ? "true" : "false");
    Controls{true}.configure(m);
    printf("]");
    if(m==Stage::Director) {
      Stage::Show show;
      Stage::christmas(show);
      int duration=0;
      for(int i=0;i<show.count;i++) duration+=show.steps[i][Stage::Seconds];
      printf(",\"duration\":%d",duration);
    }
    if(m==Stage::Ignition || m==Stage::Frozen || m==Stage::Globe || m==Stage::Blizzard) printf(",\"duration\":30");
    if (m == 44) {
      printf(",\"duration\":%u,\"chapters\":[", ShowOff::duration);
      for (const auto& cue : ShowOff::score)
        printf("%s[%u,\"%s\"]", cue.start ? "," : "", cue.start, cue.name);
      printf("]");
    }
    printf("}");
  }
  puts("]");
}

bool readSettings(int mode, const int32_t* input, int count) {
  selected=mode;
  Controls c{false};
  c.input = input;
  c.remaining = count;
  c.configure(mode);
  return c.valid && c.remaining == 0;
}

// One mode per process. Start with uncalibrated wraps and the same five
// ten-LED groups as the controller at boot.
EffectLook getEffectLook(int m) { return m==selected?look:SpatialRotation::defaultEffectLook(m); }
int getModeBaseRotation(int) { return baseRotation; }
int getModeRotationSpeed(int m) { return m==selected?rotationSpeed:SpatialRotation::defaultModeRotationSpeed(m); }
int copyMeasuredEnds(uint16_t*) { return 0; }
int copySideEnds(uint16_t*) { return 0; }
void copyGroups(LedGroup* snapshot) {
  for (int i = 0; i < 50 && i < NUM_LEDS; ++i) snapshot[i / 10][i] = true;
}
