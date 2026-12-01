#pragma once
#include "spatialEffects.h"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace SpatialCodec {
struct Record {
  int16_t xyz[3];
  uint8_t status, confidence;
};
struct Header {
  char magic[4];
  uint16_t count, stride;
  uint32_t checksum;
};
static_assert(sizeof(Header) == 12 && sizeof(Record) == 8, "map layout");
template <class Reader>
bool decode(Reader &f, int count, SpatialPoint *points) {
  Header h;
  if (f.size() != 12u + 8u * count ||
      f.read((uint8_t *)&h, sizeof(h)) != sizeof(h) ||
      memcmp(h.magic, "T3D1", 4) || h.count != count || h.stride != 8)
    return false;
  uint32_t hash = 2166136261u;
  Record block[16];
  for (int first = 0; first < count;) {
    const int n = std::min(16, count - first);
    const size_t length = n * sizeof(Record);
    if (f.read((uint8_t *)block, length) != length)
      return false;
    for (size_t j = 0; j < length; j++)
      hash = (hash ^ ((uint8_t *)block)[j]) * 16777619u;
    for (int j = 0; j < n; j++) {
      const Record &r = block[j];
      int known = 0;
      for (int16_t v : r.xyz) {
        if (v == INT16_MIN)
          continue;
        if (abs(int(v)) > 20000)
          return false;
        known++;
      }
      if (r.status > 3 || (r.status == 0 && known) ||
          (r.status == 1 && (known == 0 || known == 3)) ||
          (r.status >= 2 && known != 3))
        return false;
      if (points) {
        SpatialPoint &p = points[first + j];
        p = {r.xyz[0], r.xyz[1], r.xyz[2], r.status, r.confidence, 0, 0};
        if (p.valid()) {
          p.radius = lroundf(hypotf(p.x, p.z));
          p.angle = uint16_t(int32_t(lroundf(atan2f(p.z, p.x) * 10430.378f)));
        }
      }
    }
    first += n;
  }
  return hash == h.checksum;
}
} // namespace SpatialCodec
