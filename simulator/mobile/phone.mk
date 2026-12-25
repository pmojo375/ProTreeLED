# Build from simulator/ with make -f mobile/phone.mk
.DEFAULT_GOAL := phone
include Makefile
ZIG ?= zig
W := build/phone
# Use FastLED's stub backend, as in replay, without the Emscripten HAL.
FLAGS := -target wasm32-wasi -U__wasm__ -DFASTLED_MULTITHREADED=0 -DFL_STUB_HAS_MULTITHREADED=0 -include platforms/stub/thread_stub_noop.h -std=c++17 -Oz -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections $(CPPFLAGS)
PHONE := $(addprefix $(W)/,$(addsuffix .o,$(TREE) $(filter-out third_party+,$(FASTLED)) port bridge settings))

$(W):
	mkdir -p $@
$(W)/%.o: ../src/%.cpp mobile/phone.mk | $(W)
	$(ZIG) c++ $(FLAGS) -Ihost -I../src -MMD -MP -c $< -o $@
$(W)/%.o: $(FL)/fl/build/%.cpp mobile/phone.mk | $(W)
	$(ZIG) c++ $(FLAGS) -MMD -MP -c $< -o $@
$(W)/%.o: mobile/%.cpp mobile/phone.mk | $(W)
	$(ZIG) c++ $(FLAGS) -Ihost -I../src -I. -MMD -MP -c $< -o $@
$(W)/settings.o: settings.cpp mobile/phone.mk | $(W)
	$(ZIG) c++ $(FLAGS) -Ihost -I../src -MMD -MP -c $< -o $@
$(W)/tree.wasm: $(PHONE)
	$(ZIG) cc -target wasm32-wasi -mexec-model=reactor -Oz -Wl,--gc-sections -Wl,-z,stack-size=1048576 -s $^ -o $@
-include $(PHONE:.o=.d)

# WASI does not provide sockets. Keep FastLED's STL without its ASIO backend.
$(W)/fl.stl+.o: $(FL)/fl/stl/_build.cpp.hpp mobile/phone.mk | $(W)
	{ echo '#include "platforms/new.h"'; echo '#include "fl/system/arduino.h"'; grep -v '/asio/' $<; } > $(W)/stl.cpp
	$(ZIG) c++ $(FLAGS) -MMD -MP -c $(W)/stl.cpp -o $@

.PHONY: phone check-phone
phone: build/replay $(W)/tree.wasm
	FASTLED_DIR="$(FASTLED_DIR)" python3 mobile/pack.py

check-phone: phone
	node mobile/check.mjs
