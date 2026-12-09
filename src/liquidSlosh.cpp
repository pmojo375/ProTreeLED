#include "liquidSlosh.h"
#include "animationPrimitives.h"
#include <math.h>

namespace {
float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}
}  // namespace

LiquidSlosh::LiquidSlosh() {
  reset();
}

float LiquidSlosh::nextRand() {
  rng = rng * 1664525u + 1013904223u;
  return float((rng >> 8) & 0xFFFFu) / 65535.f;
}

void LiquidSlosh::reset() {
  nx = 0.f;
  ny = 1.f;
  nz = 0.f;
  vx = 0.f;
  vy = 0.f;
  vz = 0.f;
  sloshX = 0.f;
  sloshZ = 0.f;
  sloshVx = 0.f;
  sloshVz = 0.f;
  prevTargetX = 0.f;
  prevTargetZ = 0.f;
  swirlVel = 0.f;
  swirlAngle = 0.f;
  energy = 0.f;
  fizzEnergy = 0.15f;
  idlePhase = 0.f;
  fill = 0.50f;
  visc = 0.22f;
  lastGx = 0.f;
  lastGy = -1.f;
  lastGz = 0.f;
  dropletCooldown = 0.f;
  rng = 0x51A54C0Du;
  for (int i = 0; i < kMaxDroplets; ++i) {
    droplets[i].x = 0.f;
    droplets[i].y = 0.f;
    droplets[i].z = 0.f;
    droplets[i].vx = 0.f;
    droplets[i].vy = 0.f;
    droplets[i].vz = 0.f;
    droplets[i].life = 0.f;
  }
  for (int i = 0; i < kMaxBubbles; ++i) {
    const float angle = float(i) * 2.39996f;
    const float r = 0.18f + 0.55f * nextRand();
    bubbles[i].x = cosf(angle) * r;
    bubbles[i].y = nextRand();
    bubbles[i].z = sinf(angle) * r;
    bubbles[i].speed = 0.14f + 0.22f * nextRand();
    bubbles[i].phase = nextRand() * 6.2831853f;
  }
}

void LiquidSlosh::triggerImpulse(float ax, float ay, float az, float swirl) {
  sloshVx += clampf(-ax * 2.2f, -4.5f, 4.5f);
  sloshVz += clampf(-az * 2.2f, -4.5f, 4.5f);
  vx += clampf(-ax * 1.4f, -3.5f, 3.5f);
  vz += clampf(-az * 1.4f, -3.5f, 3.5f);
  swirlVel = clampf(swirlVel + swirl, -9.f, 9.f);
  const float mag = sqrtf(ax * ax + ay * ay + az * az) + fabsf(swirl) * 0.25f;
  energy = fminf(1.5f, energy + mag * 0.45f);
  fizzEnergy = fminf(1.f, fizzEnergy + mag * 0.40f);
  const int count = mag > 1.2f ? 5 : 3;
  for (int i = 0; i < count; ++i) spawnDroplet(fmaxf(0.7f, mag));
}

void LiquidSlosh::spawnDroplet(float impulseMag) {
  int slot = 0;
  for (int i = 0; i < kMaxDroplets; ++i) {
    if (droplets[i].life <= 0.f) {
      slot = i;
      break;
    }
    if (droplets[i].life < droplets[slot].life) slot = i;
  }
  const float ang = nextRand() * 6.2831853f;
  const float rad = 0.15f + 0.65f * nextRand();
  const float sx = cosf(ang) * rad;
  const float sz = sinf(ang) * rad;
  // Estimate surface position along the current tilted plane near tree center.
  const float planeOffset = (fill - 0.5f) * 0.92f;
  const float sy = clampf(0.5f + planeOffset * ny - (sx * nx + sz * nz) * 0.45f, 0.12f, 0.85f);
  const float launch = (0.75f + 0.75f * nextRand()) * clampf(impulseMag, 0.5f, 1.8f);
  droplets[slot].x = sx;
  droplets[slot].y = sy;
  droplets[slot].z = sz;
  droplets[slot].vx = nx * launch + (nextRand() - 0.5f) * 0.9f;
  droplets[slot].vy = ny * launch + (nextRand() - 0.25f) * 0.6f;
  droplets[slot].vz = nz * launch + (nextRand() - 0.5f) * 0.9f;
  droplets[slot].life = 0.65f + 0.55f * nextRand();
}

void LiquidSlosh::advance(float dtSeconds, const SloshInput& input) {
  const float dt = clampf(dtSeconds, 0.002f, 0.08f);
  fill = clampf(input.fillLevel, 0.15f, 0.85f);
  visc = clampf(input.viscosity, 0.f, 1.f);
  const float gain = clampf(input.gain, 0.2f, 2.0f);
  idlePhase += dt;

  // Determine downward gravity vector (smooth calm sway when phone is idle).
  float gx = input.gx;
  float gy = input.gy;
  float gz = input.gz;
  float ax = input.ax;
  float ay = input.ay;
  float az = input.az;
  float yr = input.yawRate;

  if (!input.active) {
    gx = 0.12f * sinf(idlePhase * 0.85f);
    gz = 0.10f * cosf(idlePhase * 0.67f);
    gy = -sqrtf(fmaxf(0.01f, 1.f - gx * gx - gz * gz));
    ax = 0.f;
    ay = 0.f;
    az = 0.f;
    yr = 0.f;
  }

  const float gLen = sqrtf(gx * gx + gy * gy + gz * gz);
  if (gLen > 0.05f) {
    gx /= gLen;
    gy /= gLen;
    gz /= gLen;
  } else {
    gx = 0.f;
    gy = -1.f;
    gz = 0.f;
  }
  lastGx = gx;
  lastGy = gy;
  lastGz = gz;

  // Target upward normal = opposite gravity + inertial tilt opposite lateral shake.
  float tx = -gx - ax * (0.42f * gain);
  float ty = -gy - ay * (0.25f * gain);
  float tz = -gz - az * (0.42f * gain);
  const float tLen = sqrtf(tx * tx + ty * ty + tz * tz);
  if (tLen > 0.05f) {
    tx /= tLen;
    ty /= tLen;
    tz /= tLen;
  } else {
    tx = 0.f;
    ty = 1.f;
    tz = 0.f;
  }

  // 1. 3D damped spring-damper for the liquid surface normal (handles full 180-deg flip!).
  const float omega = 13.5f - 8.0f * visc;        // Water ~13.5 rad/s, honey ~5.5 rad/s
  const float damping = (0.24f + 0.72f * visc) * 2.f * omega;
  const float k = omega * omega;

  vx += ((tx - nx) * k - vx * damping) * dt;
  vy += ((ty - ny) * k - vy * damping) * dt;
  vz += ((tz - nz) * k - vz * damping) * dt;
  nx += vx * dt;
  ny += vy * dt;
  nz += vz * dt;
  const float nLen = sqrtf(nx * nx + ny * ny + nz * nz);
  if (nLen > 0.05f) {
    nx /= nLen;
    ny /= nLen;
    nz /= nLen;
  } else {
    nx = tx;
    ny = ty;
    nz = tz;
  }

  // 2. Standing surface slosh waves excited by rapid tilts & lateral shakes.
  const float dtx = (tx - prevTargetX) / dt;
  const float dtz = (tz - prevTargetZ) / dt;
  prevTargetX = tx;
  prevTargetZ = tz;

  const float sloshOmega = 15.0f - 8.5f * visc;
  const float sloshDamp = (0.14f + 0.65f * visc) * 2.f * sloshOmega;
  const float forceX = clampf((-ax * 2.4f - dtx * 0.45f) * gain, -12.f, 12.f);
  const float forceZ = clampf((-az * 2.4f - dtz * 0.45f) * gain, -12.f, 12.f);
  sloshVx += (forceX - sloshX * sloshOmega * sloshOmega - sloshVx * sloshDamp) * dt;
  sloshVz += (forceZ - sloshZ * sloshOmega * sloshOmega - sloshVz * sloshDamp) * dt;
  sloshX = clampf(sloshX + sloshVx * dt, -0.45f, 0.45f);
  sloshZ = clampf(sloshZ + sloshVz * dt, -0.45f, 0.45f);

  // 3. Swirl vortex angular momentum from yaw twist.
  const float swirlDecay = Animation::decayFactor(dt, 0.55f + 1.8f * visc);
  swirlVel = clampf(swirlVel * swirlDecay + yr * dt * (1.8f * gain), -9.f, 9.f);
  swirlAngle += swirlVel * dt;
  if (swirlAngle > 628.3185f || swirlAngle < -628.3185f) {
    swirlAngle = fmodf(swirlAngle, 6.2831853f);
  }

  // 4. Overall slosh energy & splash droplet spawning on shakes.
  const float shakeMag = sqrtf(ax * ax + ay * ay + az * az) * gain;
  const float sloshSpeed = sqrtf(sloshVx * sloshVx + sloshVz * sloshVz + vx * vx + vz * vz);
  const float instantEnergy = clampf(shakeMag * 0.65f + sloshSpeed * 0.16f + fabsf(swirlVel) * 0.08f, 0.f, 1.5f);
  energy = Animation::approach(energy, instantEnergy,
                               Animation::smoothingTimeConstant(dt, instantEnergy > energy ? 0.06f : 0.75f));
  fizzEnergy = fmaxf(0.10f, Animation::approach(
      fizzEnergy, clampf(0.12f + shakeMag * 0.85f + energy * 0.45f, 0.10f, 1.f),
      Animation::smoothingTimeConstant(dt, shakeMag > 0.35f ? 0.10f : 2.2f)));

  dropletCooldown = fmaxf(0.f, dropletCooldown - dt);
  if ((shakeMag > 0.45f || sloshSpeed > 2.2f) && dropletCooldown <= 0.f) {
    const int burst = shakeMag > 1.2f ? 3 : 1;
    for (int i = 0; i < burst; ++i) spawnDroplet(fmaxf(shakeMag, sloshSpeed * 0.35f));
    dropletCooldown = 0.06f + 0.08f * visc;
  }

  // Advance flying splash droplets under current gravity.
  const float gravScale = 2.6f;
  for (int i = 0; i < kMaxDroplets; ++i) {
    Droplet& d = droplets[i];
    if (d.life <= 0.f) continue;
    d.life -= dt;
    d.vx += gx * gravScale * dt;
    d.vy += gy * gravScale * dt;
    d.vz += gz * gravScale * dt;
    d.x += d.vx * dt;
    d.y += d.vy * dt;
    d.z += d.vz * dt;
    // Soft bounce inside the conical tree bounds.
    const float coneR = fmaxf(0.12f, 1.0f - clampf(d.y, 0.f, 1.f) * 0.78f);
    const float r = hypotf(d.x, d.z);
    if (r > coneR && r > 1e-4f) {
      const float scale = coneR / r;
      d.x *= scale;
      d.z *= scale;
      d.vx *= -0.45f;
      d.vz *= -0.45f;
    }
    if (d.y < 0.f) {
      d.y = 0.f;
      d.vy = fabsf(d.vy) * 0.3f;
    } else if (d.y > 1.f) {
      d.y = 1.f;
      d.vy = -fabsf(d.vy) * 0.3f;
    }
  }

  // Advance rising fizz bubbles opposite gravity.
  const float fizzSpeedMul = 0.65f + fizzEnergy * 1.4f;
  for (int i = 0; i < kMaxBubbles; ++i) {
    Bubble& b = bubbles[i];
    const float spd = b.speed * fizzSpeedMul * (1.15f - 0.65f * visc);
    b.x += (-gx * spd + cosf(idlePhase * 3.f + b.phase) * 0.06f) * dt;
    b.y += (-gy * spd) * dt;
    b.z += (-gz * spd + sinf(idlePhase * 2.7f + b.phase) * 0.06f) * dt;
    // Respawn bubble when it rises out of the liquid bounds.
    const float h = b.x * nx + (b.y - 0.5f) * ny + b.z * nz;
    const float surfH = (fill - 0.5f) * 0.92f;
    if (h > surfH + 0.06f || b.y < -0.1f || b.y > 1.1f || hypotf(b.x, b.z) > 1.1f) {
      const float ang = nextRand() * 6.2831853f;
      const float r = 0.15f + 0.60f * nextRand();
      b.x = cosf(ang) * r + gx * 0.35f;
      b.y = clampf(0.5f + gy * (0.28f + 0.25f * nextRand()), 0.05f, 0.95f);
      b.z = sinf(ang) * r + gz * 0.35f;
    }
  }
}

int LiquidSlosh::activeDroplets() const {
  int count = 0;
  for (int i = 0; i < kMaxDroplets; ++i) {
    if (droplets[i].life > 0.f) ++count;
  }
  return count;
}

SloshSample LiquidSlosh::sample(float x, float y, float z) const {
  // Position relative to the glass center (0, 0.5, 0).
  const float py = y - 0.5f;
  const float h = x * nx + py * ny + z * nz;

  // Standing slosh tilt + crossing ripples + parabolic swirl vortex rim lift.
  const float r2 = x * x + z * z;
  const float angle = atan2f(z, x);
  const float sloshWave = (sloshX * x + sloshZ * z) * 0.65f;
  const float ripple = (0.015f + 0.055f * fminf(1.f, energy)) *
                       sinf(angle * 2.f + swirlAngle * 1.4f + idlePhase * 4.2f) *
                       fminf(1.f, sqrtf(r2));
  const float vortexRim = clampf(swirlVel * swirlVel * 0.0085f, 0.f, 0.22f) * (r2 - 0.32f);
  const float surfH = (fill - 0.5f) * 0.92f + sloshWave + ripple + vortexRim;

  const float depth = surfH - h;
  const float meniscusWidth = 0.055f + 0.045f * fminf(1.f, energy);

  float body = 0.f;
  float surface = 0.f;
  float foam = 0.f;

  if (depth > -meniscusWidth) {
    // Smooth antialiased air-water transition
    const float sub = clampf((depth + meniscusWidth * 0.5f) / meniscusWidth, 0.f, 1.f);
    // Deep body gets richer/brighter toward the upper half with gentle underwater caustics.
    const float caustic = 0.84f + 0.16f * sinf(x * 7.f + z * 6.f + swirlAngle * 2.f + idlePhase * 2.8f);
    const float depthShade = clampf(0.45f + 0.55f * (1.f - clampf(depth, 0.f, 0.85f)), 0.45f, 1.f);
    body = sub * depthShade * caustic;
    surface = sub * Animation::smoothPulse(depth, 0.16f + 0.08f * fminf(1.f, energy));
    foam = Animation::smoothPulse(depth, meniscusWidth) * (0.55f + 0.45f * fminf(1.f, energy + 0.2f));
  }

  // Add rising fizz bubbles inside submerged volume.
  if (depth > 0.f) {
    float bubbleGlow = 0.f;
    for (int i = 0; i < kMaxBubbles; ++i) {
      const float dx = x - bubbles[i].x;
      const float dy = y - bubbles[i].y;
      const float dz = z - bubbles[i].z;
      const float d2 = dx * dx + dy * dy + dz * dz;
      if (d2 < 0.025f) {
        const float glow = (1.f - d2 / 0.025f) * (0.35f + 0.65f * fizzEnergy);
        if (glow > bubbleGlow) bubbleGlow = glow;
      }
    }
    foam = fminf(1.f, foam + bubbleGlow * 0.75f);
  }

  // Add airborne 3D splash droplets (visible primarily above the water line).
  float drop = 0.f;
  for (int i = 0; i < kMaxDroplets; ++i) {
    const Droplet& d = droplets[i];
    if (d.life <= 0.f) continue;
    const float dx = x - d.x;
    const float dy = y - d.y;
    const float dz = z - d.z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 < 0.032f) {
      const float fade = clampf(d.life * 2.2f, 0.f, 1.f);
      const float g = (1.f - d2 / 0.032f) * fade;
      if (g > drop) drop = g;
    }
  }

  SloshSample out;
  out.body = uint8_t(255.f * clampf(body, 0.f, 1.f));
  out.surface = uint8_t(255.f * clampf(surface, 0.f, 1.f));
  out.foam = uint8_t(255.f * clampf(foam, 0.f, 1.f));
  out.drop = uint8_t(255.f * clampf(drop, 0.f, 1.f));
  return out;
}
