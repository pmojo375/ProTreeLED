#include "stageSpace.h"
namespace Stage {
Point points[NUM_LEDS];
int16_t neighbors[NUM_LEDS][8], indices[NUM_LEDS];
int placed = 0;
uint32_t revision = 0;
namespace {
constexpr int bands = 24;
float radii[bands];
int16_t first[bands], link[NUM_LEDS];
int row(float h) {
  return int(clamp01(h) * (bands - 1));
}
} // namespace
float radius(float h) {
  float q = clamp01(h) * (bands - 1);
  int i = int(q);
  return i == bands - 1 ? radii[i] : radii[i] + (radii[i + 1] - radii[i]) * (q - i);
}
Vec shell(float h, float angle) {
  float r = radius(h);
  return {r * cosf(angle * tau), h, r * sinf(angle * tau)};
}
void prepare(const SpatialPoint* map) {
  ++revision;
  placed = 0;
  int count[bands] = {};
  for (int j = 0; j < bands; ++j) {
    first[j] = -1;
    radii[j] = 0;
  }
  for (int i = 0; i < NUM_LEDS; ++i) {
    if (map && !map[i].valid())
      continue;
    float a = map ? map[i].angle / 65536.f : (i % 24) / 24.f;
    float h = map ? map[i].height() : i / float(NUM_LEDS - 1);
    float r = .34f * (1.f - .8f * h);
    const Vec v = map ? Vec{map[i].x * .0001f, h, map[i].z * .0001f}
                      : Vec{r * cosf(tau * a), h, r * sinf(tau * a)};
    points[i] = {v, a};
    indices[placed++] = i;
    int j = row(h);
    link[i] = first[j];
    first[j] = i;
    int k = int(clamp01(h) * (bands - 1) + .5f);
    radii[k] += sqrtf(v.x * v.x + v.z * v.z);
    ++count[k];
  }
  if (!placed && map)
    return prepare(nullptr);
  for (int j = 0; j < bands; ++j) {
    radii[j] = count[j] ? radii[j] / count[j] : .34f * (1.f - .8f * j / (bands - 1));
  }
  // Exact eight-nearest graph on map installation. Skip empty rows and
  // prune by vertical separation once the eighth-best bound is known.
  for (int n = 0; n < placed; ++n) {
    int i = indices[n];
    float best[8];
    for (int k = 0; k < 8; ++k) {
      neighbors[i][k] = -1;
      best[k] = 1e9f;
    }
    for (int m = 0; m < placed; ++m) {
      int j = indices[m];
      if (i == j)
        continue;
      Vec d = points[i].p - points[j].p;
      if (d.y * d.y >= best[7])
        continue;
      float ds = d.norm2();
      if (ds >= best[7])
        continue;
      int k = 7;
      while (k && best[k - 1] > ds) {
        best[k] = best[k - 1];
        neighbors[i][k] = neighbors[i][k - 1];
        --k;
      }
      best[k] = ds;
      neighbors[i][k] = j;
    }
  }
}
// Height buckets keep the cost of each splat local, even on dense scans.
void glow(Vec pos, float w, CRGB color, float power, float hollow) {
  if (power <= 0 || w <= 0)
    return;
  const float r = w + hollow;
  for (int b = row(pos.y - r); b <= row(pos.y + r); ++b) {
    for (int i = first[b]; i >= 0; i = link[i]) {
      float d = (points[i].p - pos).norm2();
      if (d < r * r)
        leds[i] += dim(color, power * smoothPulse(sqrtf(d) - hollow, w));
    }
  }
}
} // namespace Stage
