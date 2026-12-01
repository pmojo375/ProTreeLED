#include "spatialCodec.h"
#include <cassert>
#include <fstream>
#include <vector>
// Read the phone encoder's fixture using the production, bounded block reader.
struct Reader {
  std::vector<uint8_t> bytes;
  size_t pos = 0;
  size_t size() const { return bytes.size(); }
  size_t read(uint8_t *out, size_t length) {
    length = std::min(length, size() - pos);
    memcpy(out, bytes.data() + pos, length);
    pos += length;
    return length;
  }
};
int main(int argc, char **argv) {
  assert(argc == 2);
  std::ifstream file(argv[1], std::ios::binary);
  Reader r;
  r.bytes.assign(std::istreambuf_iterator<char>(file), {});
  SpatialPoint points[37]{};
  assert(SpatialCodec::decode(r, 37, points));
  assert(points[0].valid() && points[0].x == 3000 && points[0].z == -4000);
  assert(points[0].radius == 5000 && points[0].angle > 55000 &&
         points[0].angle < 56500);
  assert(!points[1].valid() && points[1].z == INT16_MIN);
  r.pos = 0;
  assert(!SpatialCodec::decode(r, 38, nullptr));
  r.pos = 0;
  r.bytes.back() ^= 1;
  assert(!SpatialCodec::decode(r, 37, nullptr));
  r.pos = 0;
  r.bytes.resize(99);
  assert(!SpatialCodec::decode(r, 37, nullptr));
}
