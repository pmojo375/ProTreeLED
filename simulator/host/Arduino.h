#pragma once
#include <cstdint>
#include <algorithm>
using byte = uint8_t;
class String;
inline int constrain(int value, int low, int high) {
  return std::clamp(value, low, high);
}
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
