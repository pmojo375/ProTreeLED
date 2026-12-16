#pragma once
#include <stdint.h>

class AsyncWebServer;
void setupAudioRecorder(AsyncWebServer& server);
void recordMicBlock(const int32_t* words, unsigned count);
void serviceRecorderWiFi();
