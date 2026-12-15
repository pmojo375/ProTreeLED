#include "audioRecorder.h"
#include "recordBuffer.h"
#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <esp_heap_caps.h>

namespace {
AsyncWebSocket recorder("/ws_record");
RecordBuffer ring;
uint8_t* storage = nullptr;
unsigned blocks = 0;
// Ownership and network operations stay on the AsyncTCP event task.
uint32_t owner = 0;
uint32_t lastPull = 0;

bool allocateBuffer() {
  if (storage) return true;
  // Keep the allocation across takes. Never allocate or send from I2S.
  blocks = 64; // 2.048 seconds, 96 KiB on the ProS3
  storage = static_cast<uint8_t*>(heap_caps_malloc(
      blocks * RecordBuffer::blockBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!storage) {
    blocks = 8;
    storage = static_cast<uint8_t*>(heap_caps_malloc(
        blocks * RecordBuffer::blockBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  }
  return storage != nullptr;
}

void handleRecorder(AsyncWebSocket*, AsyncWebSocketClient* client, AwsEventType event,
                    void* arg, uint8_t* data, size_t len) {
  const uint32_t id = client->id();
  if (event == WS_EVT_CONNECT) {
    auto* request = static_cast<AsyncWebServerRequest*>(arg);
    if (request->header("Origin") != "http://" + request->host()) {
      client->close(1008, "Open the recorder on the tree");
      return;
    }
    if (owner && uint32_t(millis() - lastPull) < 4000) {
      client->close(1008, "Another recording is active");
      return;
    }
    ring.stop();
    owner = 0;
    if (!allocateBuffer() || !ring.start(storage, blocks)) {
      client->close(1011, "Recorder buffer unavailable");
      return;
    }
    owner = id;
    lastPull = millis();
    client->text(String("ready ") + blocks);
    return;
  }

  if (id != owner) return;
  if (event == WS_EVT_DISCONNECT || event == WS_EVT_ERROR) {
    ring.stop();
    owner = 0;
    return;
  }
  if (event != WS_EVT_DATA) return;
  auto* info = static_cast<AwsFrameInfo*>(arg);
  if (!info->final || info->index || info->opcode != WS_TEXT || info->len != 1 ||
      len != 1 || (data[0] != 'r' && data[0] != 's')) {
    ring.stop();
    owner = 0;
    client->close(1008, "Invalid recorder command");
    return;
  }
  lastPull = millis();
  if (data[0] == 's') ring.stop();

  // One reply per browser pull. TCP preserves order. The basic binary()
  // overload copies into its message before returning, so release is safe.
  const auto state = ring.state();
  const uint8_t* payload = nullptr;
  const unsigned n = ring.peek(payload, 4);
  if (n) {
    client->binary(reinterpret_cast<const char*>(payload), n * RecordBuffer::blockBytes);
    ring.release(n);
  } else if (state == RecordBuffer::Recording) {
    client->text("wait");
  } else {
    const char* result = state == RecordBuffer::Full ? "overrun" :
                         state == RecordBuffer::InputError ? "input" :
                         state == RecordBuffer::Limit ? "limit" : "done";
    client->text(String(result) + " " + ring.delivered());
    owner = 0;
  }
}
} // namespace

void setupAudioRecorder(AsyncWebServer& server) {
  recorder.onEvent(handleRecorder);
  server.addHandler(&recorder);
}

void recordMicBlock(const int32_t* words, unsigned count) {
  ring.capture(words, count);
}
