// Only the host platform is needed. The full FastLED 3.10.10 platforms
// unity build also pulls in ESP32 peripheral mocks that fail on desktop.
#include "platforms/new.h"
#include "fl/system/arduino.h"
#include "platforms/stub/_build.cpp.hpp"

// Keep FastLED diagnostics separate from the binary frame stream on stdout.
#include <cstdio>
#include "platforms/io.h"
namespace fl::platforms {
void print(const char* text) FL_NO_EXCEPT { std::fputs(text, stderr); }
void println(const char* text) FL_NO_EXCEPT { std::fprintf(stderr, "%s\n", text); }
}

#include "colorpalettes.cpp.hpp"
#include "crgb.cpp.hpp"
#include "hsv2rgb.cpp.hpp"
#include "lib8tion.cpp.hpp"
#include "noise.cpp.hpp"
