#pragma once
#include "audioAnalysis.h"

class AsyncWebServer;
namespace LuaEffects {
void routes(AsyncWebServer& server);
void stop();
bool usesAudio();
bool render(uint32_t elapsed, const AudioFrame& audio);
}
