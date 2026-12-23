#pragma once
#include <stdint.h>

namespace RuntimeSettings {
struct Frame {
  int mode;
  int fps;
  int fpsVariability;
  uint8_t brightness;
};
struct Audio {
  float minimum;
  float maximum;
  float smoothing;
  bool autoGain;
};

Frame frame();
Audio audio();
void loadAudioSettings();
void setMode(int value);
void replaceMode(int expected, int value);
void setFps(int value);
void setFpsVariability(int value);
void setBrightness(int value);
void setAudioMinimum(float value);
void setAudioMaximum(float value);
void setAudioSmoothing(float value);
void setAudioAutoGain(bool enabled);
}
