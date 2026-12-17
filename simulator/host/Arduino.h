#pragma once
#include <cstdint>
#include <cstdlib>
#include <algorithm>
constexpr double PI = 3.14159265358979323846;
constexpr double TWO_PI = 2 * PI;
using byte = uint8_t;
class String;
using std::min;
using std::max;
inline long random(long limit) { return limit > 0 ? random() % limit : 0; }
template <class T, class L, class H>
inline T constrain(T value, L low, H high) {
  return std::clamp(value, T(low), T(high));
}
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
