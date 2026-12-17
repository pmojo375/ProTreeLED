#pragma once
#include <cstdint>
extern uint64_t simulationUs;
inline uint64_t esp_timer_get_time() { return simulationUs; }
