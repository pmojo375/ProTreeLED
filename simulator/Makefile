FASTLED_DIR ?= ../.pio/libdeps/um_pros3/FastLED
FL := $(FASTLED_DIR)/src
CPPFLAGS := -I$(FL) -DFASTLED_STUB_IMPL -DFASTLED_TESTING -DTREE_SETTINGS_HOST_TEST
CXXFLAGS := -std=c++17 -O1 -pthread -ffunction-sections -fdata-sections -MMD -MP
LDFLAGS := -pthread
ifeq ($(shell uname -s),Darwin)
LDFLAGS += -Wl,-dead_strip
else
LDFLAGS += -Wl,--gc-sections
endif
FASTLED := fl.audio+ fl.gfx+ fl.math+ fl.stl+ fl.log+ fl.system+ fl.task+ third_party+
TREE := classicEffects effectRenderer fireEffect ledFunctions legacyAudioEffects liquidSlosh \
        ringEffects ringGeometry spatialEffects spatialRenderer twinkleEffect volumetricEffects \
        palettes mic audioAnalysis audioLab musicChoreography runtimeSettings
OBJECTS := $(addprefix build/,$(addsuffix .o,$(FASTLED) platforms $(TREE) settings custom replay))

build/replay: $(OBJECTS)
	$(CXX) $(LDFLAGS) $^ -o $@.next
	mv $@.next $@

build:
	mkdir -p $@

build/%.o: $(FL)/fl/build/%.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/platforms.o: platforms.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/%.o: ../src/%.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Ihost -I../src -c $< -o $@

build/replay.o build/custom.o build/settings.o: build/%.o: %.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Ihost -I../src -c $< -o $@

-include $(OBJECTS:.o=.d)

# Optional Lua build. The regular simulator stays fully offline.
ifneq ($(filter build/replay-lua,$(MAKECMDGOALS)),)
LUA_DIR := $(shell python3 ../scripts/lua_runtime.py)
ifeq ($(LUA_DIR),)
$(error Cannot prepare the Lua runtime)
endif
LUA_OBJ := $(patsubst $(LUA_DIR)/%.c,build/lua-%.o,$(wildcard $(LUA_DIR)/*.c))
build/lua-%.o: $(LUA_DIR)/%.c Makefile | build
	$(CC) -std=c99 -O2 -MMD -MP -c $< -o $@

build/luaEffect.o: ../src/luaEffect.cpp Makefile | build
	$(CXX) $(CXXFLAGS) -I$(LUA_DIR) -c $< -o $@

build/replay-lua.o: replay.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DTREE_LUA -Ihost -I../src -c $< -o $@

build/replay-lua: $(filter-out build/replay.o,$(OBJECTS)) build/replay-lua.o build/luaEffect.o $(LUA_OBJ)
	$(CXX) $(LDFLAGS) $^ -o $@.next
	mv $@.next $@

-include $(LUA_OBJ:.o=.d) build/luaEffect.d build/replay-lua.d
endif
