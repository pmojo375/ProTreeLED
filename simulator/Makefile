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
        stage stageSpace stageSettings winter wand storm composite \
        ringEffects ringGeometry showOff spatialEffects spatialRenderer twinkleEffect volumetricEffects \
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

build/stage.test.o: stage.test.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Ihost -I../src -c $< -o $@

build/stage-test: $(filter-out build/replay.o,$(OBJECTS)) build/stage.test.o
	$(CXX) $(LDFLAGS) $^ -o $@

-include build/stage.test.d
