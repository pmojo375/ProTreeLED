#include "runtimeSettings.h"
#include <cassert>
#include <cmath>
#include <thread>
int main() {
  using namespace RuntimeSettings;
  auto f = frame();
  assert(f.mode == 0 && f.fps == 30 && f.fpsVariability == 0 && f.brightness == 255);
  auto a = audio();
  assert(a.minimum == 80 && a.maximum == 1500 && std::fabs(a.smoothing - .7f) < .001f && a.autoGain);
  setMode(100); setFps(0); setFpsVariability(-1); setBrightness(999);
  f = frame();
  assert(f.mode == 43 && f.fps == 1 && f.fpsVariability == 0 && f.brightness == 255);
  setAudioMinimum(-1); setAudioMaximum(0); setAudioSmoothing(2); setAudioAutoGain(false);
  a = audio();
  assert(a.minimum == 0 && a.maximum == 1 && a.smoothing == 1 && !a.autoGain);
  setAudioAutoGain(true);
  assert(audio().autoGain);
  std::thread writer([] { for (int i=0;i<10000;++i) { setFps(i%66+1); setMode(i%44); } });
  for (int i=0;i<10000;++i) {
    f = frame();
    assert(f.fps >= 1 && f.fps <= 66 && f.mode >= 0 && f.mode < 44);
  }
  writer.join();
}
