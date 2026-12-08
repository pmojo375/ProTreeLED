#include "volumetricEffects.h"
#include "animationPrimitives.h"
#include <math.h>

namespace {
constexpr float tau=6.28318530718f;
float radiusAt(float y) { return .34f*(1.f-.82f*y); }
float blobLight(float x,float y,float z,float bx,float by,float bz,float r) {
  const float dx=x-bx,dy=y-by,dz=z-bz;
  return Animation::smoothPulse(sqrtf(dx*dx+dy*dy+dz*dz),r);
}
}
float VolumetricEffects::random() {
  seed ^= seed<<13; seed ^= seed>>17; seed ^= seed<<5;
  return (seed>>8)/16777216.f;
}
void VolumetricEffects::advance(int mode,float seconds,float speed,float direction,float angle,
    float w,float turb,float pers,float dens,float bass) {
  if(selected!=mode) { selected=mode; phase=0; time=0; energy=0; strike=-1; }
  const float dt=fminf(.2f,fmaxf(0.f,seconds));
  width=fminf(3.f,fmaxf(.35f,w)); turbulence=fminf(2.5f,fmaxf(0.f,turb));
  persistence=fminf(2.3f,fmaxf(.15f,pers)); density=Animation::clamp01(dens);
  const float motion=dt*fminf(4.f,fmaxf(.1f,speed));
  phase=fmodf(phase+motion*(direction<0?-1.f:1.f),tau*100.f);
  time+=motion; heading=angle;
  energy=Animation::approach(energy,Animation::clamp01(bass),Animation::smoothingFactor(dt,6.f));
  count=2+int(4*density);
  if(mode==38 || mode==42) {
    for(int j=0;j<count;++j) {
      const float a=phase*(mode==38?1.4f:.32f)+heading+j*tau/count;
      const float y=mode==38?.5f+.36f*sinf(phase*.65f+j*2.1f):
        .5f+.44f*sinf(phase*.42f+j*2.4f);
      const float r=radiusAt(y)*(mode==38?.92f:.72f);
      blobs[j]={r*cosf(a),y,r*sinf(a),(mode==38?.13f:.23f)*width};
    }
  } else if(mode==39) {
    fill=Animation::clamp01(.46f+.32f*sinf(phase*.38f)+.18f*energy);
    const float tilt=(.14f+.36f*energy)*turbulence;
    tiltX=tilt*sinf(phase*1.8f+heading);
    tiltZ=tilt*cosf(phase*1.3f+heading);
  } else if(mode==41) {
    const float cycle=fmaxf(.8f,3.5f-2.f*density);
    const int next=int(time/cycle);
    if(next!=strike) {
      strike=next;
      float a=(random()-.5f)*1.6f;
      for(int i=0;i<9;++i) {
        const float y=1.f-i/8.f;
        a+=(random()-.5f)*1.5f*turbulence;
        const float r=radiusAt(y);
        bolt[i]=r*cosf(a); boltZ[i]=r*sinf(a);
      }
    }
    const float age=fmodf(time,cycle);
    flash=expf(-age/(.18f*persistence));
  }
}
SpatialLevels VolumetricEffects::sample(const SpatialPoint& p) const {
  if(!p.valid()) return {0,0};
  const float x=p.x*.0001f,y=p.height(),z=p.z*.0001f;
  const float a=p.angle/65536.f*tau-heading;
  float first=0,second=0;
  if(selected==38 || selected==42) {
    for(int j=0;j<count;++j) {
      const auto& b=blobs[j];
      float light=blobLight(x,y,z,b.x,b.y,b.z,b.r);
      if(selected==38) {
        const float trail=Animation::smoothPulse(remainderf(a-phase*1.4f-j*tau/count,tau),.85f*persistence*width)
          *Animation::smoothPulse(y-b.y,.12f*width);
        light=fmaxf(light,.5f*trail);
      }
      if(j%2) second+=light; else first+=light;
    }
  } else if(selected==39) {
    const float surface=fill+x*tiltX+z*tiltZ;
    const float depth=surface-y;
    first=depth>=0 ? .35f+.45f*Animation::clamp01(depth/.5f):0;
    second=Animation::smoothPulse(depth,.045f*width);
  } else if(selected==40) {
    // Inward spiral followed by an outward pulse, projected onto the tree surface.
    const float cycle=time*.42f-floorf(time*.42f);
    const float distance=fabsf(y-.48f);
    const float spiral=remainderf(a+distance*14.f-phase*3.f,tau);
    const float front=cycle<.72f?.55f*(1.f-cycle/.72f):.55f*(cycle-.72f)/.28f;
    first=Animation::smoothPulse(spiral,.65f*width)*Animation::smoothPulse(distance-front,.20f*width);
    second=Animation::smoothPulse(distance-front,.065f*width)* (cycle<.72f?.35f:1.f);
  } else if(selected==41) {
    const float row=Animation::clamp01(1.f-y)*8.f;
    const int i=row>=8.f?7:int(row);
    const float f=row-i;
    const float bx=bolt[i]+f*(bolt[i+1]-bolt[i]);
    const float bz=boltZ[i]+f*(boltZ[i+1]-boltZ[i]);
    const float c=cosf(heading), sn=sinf(heading);
    first=Animation::smoothPulse(hypotf(x-(bx*c-bz*sn),z-(bx*sn+bz*c)),.11f*width)*flash;
    second=.22f*flash;
  }
  return {uint8_t(255*Animation::clamp01(first)),uint8_t(255*Animation::clamp01(second))};
}
