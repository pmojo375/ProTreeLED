#pragma once
#include "spatialEffects.h"

class VolumetricEffects {
public:
  void advance(int mode, float seconds, float speed, float direction, float angle,
               float width, float turbulence, float persistence, float density, float bass);
  SpatialLevels sample(const SpatialPoint& p) const;
private:
  struct Blob { float x,y,z,r; };
  Blob blobs[6]{};
  float bolt[9]{}, boltZ[9]{};
  float phase=0, time=0, tiltX=0, tiltZ=0, fill=.5f, energy=0;
  float width=1, turbulence=1, persistence=1, density=1, flash=0, heading=0;
  int selected=-1, count=3, strike=-1;
  unsigned seed=1234567;
  float random();
};
