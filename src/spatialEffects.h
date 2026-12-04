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
  void advance(int mode, uint32_t elapsed, int speed, uint8_t thickness,
               float bass, int sensitivity = 35,
               float baseRotationDeg = 0.0f,
               float rotationSpeedDegPerSec = 50.0f, int segments = 4, int faceSize = 100, int faceHeight = 40, int faceStroke = 50);
  SpatialLevels sample(const SpatialPoint &point) const;

private:
  struct Particle {
    float x, y, z, age;
  };
  Particle flakes[10]{}, sparks[14]{}, velocities[14]{}, wave{};
  float burstAge = 0, clock = 0, bassEnvelope = 0, nx = 1, nz = 0,
        planeWidth = 0, rotationPhaseDeg = 0, helixBaseTurns = 0,
        helixSpinTurns = 0, helixSpinBTurns = 0;
  float pulsePhase = 0;
  float smileScale = 1, smileHeight = .4f, smileStroke = .05f;
  int segmentCount = 4;
  int selected = -1;
  uint32_t seed = 1234567;
  float unitRandom();
  void respawnRain(int index, bool scattered);
};
