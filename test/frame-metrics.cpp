#include "frameMetrics.h"
#include <cassert>
int main() {
  FrameMetrics::Sample s;
  s.record(1000,15000,33,33);
  assert(s.frames==1 && s.renderUs==1000 && s.showUs==15000 && s.overBudget==0);
  s.record(20000,15000,35,33);
  assert(s.frames==2 && s.peakRenderUs==20000 && s.overBudget==1);
  s.record(100,200,16,16);
  assert(s.frames==3 && s.peakRenderUs==20000 && s.frameIntervalMs==16 && s.overBudget==1);
}
