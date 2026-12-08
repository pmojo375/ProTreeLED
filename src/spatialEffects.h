#pragma once
#include <stdint.h>
struct SpatialPoint {
  int16_t x, y, z; // 1/10000 tree height; INT16_MIN = unknown
  uint8_t status, confidence;
  uint16_t radius; // same units as XYZ
  uint16_t angle;  // one full turn = 65536
  bool valid() const { return status == 2 || status == 3; }
  float height() const { return y / 10000.f; }
};

struct SpatialLevels {
  uint8_t first, second;
};
class SpatialEffects {
public:
  // direction is +1 (forward / clockwise) or -1. turbulence, widthScale,
  // persistence and density are 1 at the historical look.
  // segments is the even slice count for Rotating Segments (mode 33).
  void advance(int mode, uint32_t elapsed, int speed, uint8_t thickness,
               float bass, int sensitivity = 35,
               float baseRotationDeg = 0.0f,
               float rotationSpeedDegPerSec = 50.0f, float direction = 1.0f,
               float turbulence = 1.0f, float widthScale = 1.0f,
               float persistence = 1.0f, float density = 1.0f,
               int segments = 4, bool beatHit = false);
  SpatialLevels sample(const SpatialPoint &point) const;

private:
  struct Particle {
    float x, y, z, age;
  };
  struct Shockwave {
    float x, y, z, age, strength;
  };
  static constexpr int kMaxWaves = 5;
  Particle flakes[10]{}, sparks[14]{}, velocities[14]{};
  Shockwave waves[kMaxWaves]{};
  int nextWave = 0;
  float lastWaveAge = 2.f;
  float burstAge = 0, clock = 0, bassEnvelope = 0, nx = 1, nz = 0,
        planeWidth = 0, rotationPhaseDeg = 0, helixBaseTurns = 0,
        helixSpinTurns = 0, helixSpinBTurns = 0, direction = 1, turbulence = 1,
        widthScale = 1, persistence = 1;
  float pulsePhase = 0;
  int segmentCount = 4;
  int selected = -1, flakeLimit = 10, sparkLimit = 14, burstLimit = 12;
  uint32_t seed = 1234567;
  float unitRandom();
  void respawnRain(int index, bool scattered);
};
