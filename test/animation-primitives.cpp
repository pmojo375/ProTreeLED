#include "animationPrimitives.h"
#include <cassert>
#include <cmath>
int main() {
  using namespace Animation;
  auto near = [](float a, float b) { return std::fabs(a-b) < .00001f; };
  assert(clamp01(-1)==0 && clamp01(2)==1);
  assert(linearPulse(0, .2f)==1 && linearPulse(.2f,.2f)==0);
  assert(linearPulse(0,0)==0 && smoothPulse(0,0)==0);
  for(int i=-100;i<=100;++i) {
    float d=i*.01f, width=.23f;
    float v=fmaxf(0,1-fabsf(d)/width);
    assert(near(smoothPulse(d,width),v*v*(3-2*v)));
    assert(near(periodicPulse(d,width),periodicPulse(d+1,width)));
    assert(near(linearPulse(d,width),linearPulse(-d,width)));
  }
  assert(near(triangleWave(0),0)&&near(triangleWave(1),1)&&near(triangleWave(2),0));
  assert(near(sineWave(0),.5f));
  assert(near(decayFactor(.1f,3)*decayFactor(.2f,3),decayFactor(.3f,3)));
  assert(near(smoothingFactor(.2f,5),smoothingTimeConstant(.2f,.2f)));
  assert(near(approach(0,1,.25f),.25f));
  assert(sparkleRank(123,42)==sparkleRank(123,42));
  bool changed=false;
  for(unsigned i=0;i<500;++i) changed |= sparkleRank(i,42)!=sparkleRank(i,43);
  assert(changed);
}
