#include "spatialEffects.h"
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <initializer_list>

int main() {
  SpatialPoint tree[500]{};
  for (int i = 0; i < 500; i++) {
    float h = i / 499.f, a = i * .21f, r = 3000 * (1 - h);
    tree[i] = {int16_t(r * cosf(a)),
               int16_t(h * 10000),
               int16_t(r * sinf(a)),
               2,
               255,
               uint16_t(r),
               uint16_t(int(a * 10430.38f))};
  }
  SpatialEffects effects;
  for (int m = 25; m <= 29; m++) {
    unsigned light = 0;
    auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 1000; frame++) {
      effects.advance(m, 33, 5, 16, frame % 18 == 0 ? .9f : .04f);
      for (const auto &p : tree) {
        auto levels = effects.sample(p);
        light += levels.first + levels.second;
      }
      for (uint8_t status : {0, 1}) {
        SpatialPoint missing{};
        missing.status = status;
        auto dark = effects.sample(missing);
        assert(!dark.first && !dark.second);
      }
    }
    assert(light > 0);
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start);
    printf("Mode %d, 500 points: %.1f us/frame (host geometry only)\n", m,
           us.count() / 1000.);
  }
}
