// Single-threaded browser host. The animation clock stops with the preview.
#include "platforms/new.h"
#include "fl/system/arduino.h"
#include "platforms/time_platform.h"
#include "platforms/io.h"
extern uint64_t simulationUs;
namespace fl::platforms {
u32 millis() FL_NO_EXCEPT { return simulationUs / 1000; }
u32 micros() FL_NO_EXCEPT { return simulationUs; }
void print(const char*) FL_NO_EXCEPT {}
void println(const char*) FL_NO_EXCEPT {}
}
#include "fl/stl/chrono.h"
#include "platforms/stub/time_stub.cpp.hpp"
#include "colorpalettes.cpp.hpp"
#include "crgb.cpp.hpp"
#include "hsv2rgb.cpp.hpp"
#include "lib8tion.cpp.hpp"
#include "noise.cpp.hpp"
#include "third_party/cq_kernel/_build.cpp.hpp"

// Only allocation is required from the C++ runtime. Link the single-threaded
// WASI libc directly to avoid pulling in a pthread implementation.
#include <cstdlib>
void* operator new(size_t size) {
  if (void* p=std::malloc(size ? size : 1)) return p;
  std::abort();
}
void* operator new[](size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
