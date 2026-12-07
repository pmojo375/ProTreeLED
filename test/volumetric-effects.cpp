#include "volumetricEffects.h"
#include <cassert>
#include <cmath>
int main() {
  for(int mode=38;mode<=42;++mode) {
    VolumetricEffects fx;
    bool lit=false, dark=false, changed=false;
    unsigned previous=0;
    for(int frame=0;frame<240;++frame) {
      fx.advance(mode,.033f,1,1,0,1,1,1,1,frame%30==0?1:0);
      unsigned sum=0;
      for(int h=0;h<=10;++h) for(int a=0;a<24;++a) {
        float y=h*.1f, r=.34f*(1-.82f*y), angle=a*6.2831853f/24;
        SpatialPoint p{int16_t(r*cosf(angle)*10000),int16_t(y*10000),
          int16_t(r*sinf(angle)*10000),2,255,uint16_t(r*10000),uint16_t(a*65536/24)};
        auto v=fx.sample(p); sum+=v.first+v.second;
        lit |= v.first>20 || v.second>20;
        dark |= v.first<5 && v.second<5;
      }
      if(frame && sum!=previous) changed=true;
      previous=sum;
      SpatialPoint invalid{}; auto off=fx.sample(invalid);
      assert(off.first==0 && off.second==0);
    }
    assert(lit && dark && changed);
  }
}
