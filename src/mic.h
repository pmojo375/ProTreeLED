#pragma once
#include "audioAnalysis.h"

void setupI2S();
void captureAudio();
AudioFrame latestAudio();
AudioFrame latestTelemetry();
AudioFrame latestAudioMonitor();
void noteChartPoll();
