#include "effectMotion.h"
#include <cassert>
#include <cmath>
#include <initializer_list>
int main() {
  using namespace EffectMotion;
  for (float direction : {1.f, -1.f}) {
    Spark s;
    s.start(direction, .25f, 180);
    for (int i=0;i<29;++i) s.advance(.1f,.35f,direction,.12f);
    assert(s.active);
    assert(direction > 0 ? s.y >= 1.f : s.y <= .05f);
    for (int i=0;i<10;++i) s.advance(.1f,.35f,direction,.12f);
    assert(!s.active);
  }
  assert(sparkCapacity(100)==16 && sparkCapacity(1)==1);
  assert(sparkInterval(.35f,16,.12f) > .2f);
  assert(heightRing(0,10)==0 && heightRing(1,10)==9 && heightRing(.5f,10)==5);
  assert(heightRing(.5f,0)==-1);
  RingTwinkle r;
  assert(!r.active() && r.level()==0);
  r.start(2,42);
  r.advance(.36f);
  assert(r.level() > .99f && r.hue==42);
  r.advance(.5f);
  assert(r.level()>0 && r.level()<.99f && r.hue==42);
  r.advance(2);
  assert(!r.active() && r.level()==0);
  RingTwinkle a,b; a.start(2,1); b.start(2,1);
  for(int i=0;i<20;++i) a.advance(.05f);
  b.advance(1);
  assert(std::fabs(a.level()-b.level())<.0001f);
}
