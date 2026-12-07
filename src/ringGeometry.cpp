#include "ledFunctions.h"
#include "ringCalibration.h"
#include <atomic>
#include <math.h>

// LEDs are wound monotonically from the base to the tip. Boundaries give
// constant-time first-index and ring-size lookups, including the last ring.
static uint16_t ringMap[NUM_LEDS];
static uint16_t ringStart[NUM_LEDS + 1];
static int ringCount = 0;
static std::atomic<bool> ringMapDirty{true};

float getLEDHeight(int index) {
    float position = constrain(index, 0, NUM_LEDS - 1) / float(NUM_LEDS - 1);
    float taper = treeTaperRatio;
    // Invert the integrated circumference, normalized by the entire cone.
    return treeHeight * position * (1 + taper) /
           (1 + sqrtf(fmaxf(0, 1 - position * (1 - taper * taper))));
}

void prepareRingMap() {
    if (!ringMapDirty.exchange(false)) return;
    ringStart[0] = 0;
    ringCount = copyMeasuredEnds(ringStart + 1);
    if (ringCount) {
        for (int r = 0; r < ringCount; ++r)
            for (int i = ringStart[r]; i < ringStart[r + 1]; ++i) ringMap[i] = r;
        return;
    }
    int previousZone = -1;
    for (int i = 0; i < NUM_LEDS; ++i) {
        float height = getLEDHeight(i) / treeHeight;
        int zone = height >= 1 - topZoneHeight ? 2 : (height < 0.5f ? 0 : 1);
        int size = zone == 2 ? topRingLEDs : (zone == 1 ? middleRingLEDs : bottomRingLEDs);
        if (zone != previousZone || i - ringStart[ringCount - 1] >= size) {
            ringStart[ringCount++] = i;
            previousZone = zone;
        }
        ringMap[i] = ringCount - 1;
    }
    ringStart[ringCount] = NUM_LEDS;
}

void invalidateRingMap() { ringMapDirty.store(true); }
int getRingCount() { return ringCount; }
int getRingForLED(int i) { return i >= 0 && i < NUM_LEDS ? ringMap[i] : -1; }
int getLEDsInRing(int r) { return r >= 0 && r < ringCount ? ringStart[r + 1] - ringStart[r] : 0; }
int getFirstLEDInRing(int r) { return r >= 0 && r < ringCount ? ringStart[r] : -1; }

