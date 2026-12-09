#pragma once
#include <stdint.h>

struct SloshInput {
  float gx;          // Unit downward gravity X (+right)
  float gy;          // Unit downward gravity Y (-down when upright, +up when inverted)
  float gz;          // Unit downward gravity Z (+front)
  float ax;          // Linear shake acceleration X (g)
  float ay;          // Linear shake acceleration Y (g)
  float az;          // Linear shake acceleration Z (g)
  float yawRate;     // Twist/swirl angular velocity (rad/s)
  float fillLevel;   // 0.15..0.85 normalized liquid fill
  float viscosity;   // 0.0 (water) .. 1.0 (thick honey/lava)
  float gain;        // 0.2..2.0 motion sensitivity
  uint8_t style;     // 0=Ocean, 1=Champagne, 2=Neon, 3=Lava, 4=Custom
  bool active;       // True when phone motion stream is active
};

struct SloshSample {
  uint8_t body;      // Deep submerged liquid brightness
  uint8_t surface;   // Near-surface luminous blend
  uint8_t foam;      // Meniscus foam & fizz bubbles
  uint8_t drop;      // Airborne splash droplets
};

// Portable 3D sloshing liquid physics for a cone-shaped LED tree.
class LiquidSlosh {
 public:
  LiquidSlosh();
  void reset();
  void advance(float dtSeconds, const SloshInput& input);
  void triggerImpulse(float ax, float ay, float az, float swirl);
  SloshSample sample(float x, float y, float z) const;

  float normalX() const { return nx; }
  float normalY() const { return ny; }
  float normalZ() const { return nz; }
  float sloshEnergy() const { return energy; }
  float swirlVelocity() const { return swirlVel; }
  int activeDroplets() const;

 private:
  struct Droplet {
    float x, y, z;
    float vx, vy, vz;
    float life;
  };
  struct Bubble {
    float x, y, z;
    float speed;
    float phase;
  };

  static constexpr int kMaxDroplets = 16;
  static constexpr int kMaxBubbles = 14;

  void spawnDroplet(float impulseMag);
  float nextRand();

  // Dynamic upward liquid surface normal + angular velocity
  float nx, ny, nz;
  float vx, vy, vz;

  // Standing slosh wave oscillators (X & Z modes)
  float sloshX, sloshZ;
  float sloshVx, sloshVz;
  float prevTargetX, prevTargetZ;

  // Swirl vortex & kinetic state
  float swirlVel;
  float swirlAngle;
  float energy;
  float fizzEnergy;
  float idlePhase;
  float fill;
  float visc;
  float lastGx, lastGy, lastGz;
  float dropletCooldown;
  uint32_t rng;

  Droplet droplets[kMaxDroplets];
  Bubble bubbles[kMaxBubbles];
};
