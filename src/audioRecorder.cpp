#include "audioRecorder.h"
#include "recordPacket.h"
#include <WiFi.h>
#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <esp_heap_caps.h>

namespace {
AsyncWebSocket recorder("/ws_record");
RecordBuffer ring;
uint8_t* storage = nullptr;
unsigned blocks = 0;
// AsyncTCP owns the session. The main loop observes it to manage modem sleep.
std::atomic<uint32_t> owner{0};
std::atomic<uint32_t> lastPull{0};
constexpr unsigned timeoutMs = 4000;
uint8_t* packet = nullptr;

bool allocateBuffer() {
  if (storage) return true;
  // Keep the allocation across takes. Never allocate or send from I2S.
  if (!packet) packet = static_cast<uint8_t*>(malloc(RecordPacket::capacity));
  if (!packet) return false;
  // Absorb bursts without starving other PSRAM users. Try a smaller
  // allocation on boards with less external RAM or fragmented heaps.
  const auto caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
  const size_t freeBytes = heap_caps_get_free_size(caps);
  for (blocks = 2048; blocks >= 64; blocks /= 2) {
    const size_t size = blocks * RecordBuffer::blockBytes;
    if (size > freeBytes / 2) continue;
    storage = static_cast<uint8_t*>(heap_caps_malloc(size, caps));
    if (storage) return true;
  }
  blocks = 8;
  storage = static_cast<uint8_t*>(heap_caps_malloc(
      blocks * RecordBuffer::blockBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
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
    if (owner && uint32_t(millis() - lastPull.load()) < timeoutMs) {
      client->close(1008, "Another recording is active");
      return;
    }
    ring.stop();
    owner = 0;
    lastPull = millis();
    if (!allocateBuffer() || !ring.start(storage, blocks)) {
      client->close(1011, "Recorder buffer unavailable");
      return;
    }
    owner = id;
    client->text(String("ready ") + blocks + " packed " + SAMPLE_RATE);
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

  // The browser can have multiple pulls in flight. AsyncTCP handles them
  // in order and binary() copies the staging packet before it returns.
  const auto state = ring.state();
  const unsigned size = RecordPacket::encode(ring, packet);
  if (size) {
    client->binary(packet, size);
  } else if (state == RecordBuffer::Recording) {
    client->text("wait");
  } else {
    const char* result = state == RecordBuffer::Full ? "overrun" :
                         state == RecordBuffer::InputError ? "input" :
                         state == RecordBuffer::TimedOut ? "timeout" :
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
  if (ring.state() != RecordBuffer::Recording) return;
  const uint32_t last = lastPull.load();
  if (uint32_t(millis() - last) >= timeoutMs) {
    ring.timeout();
    return;
  }
  if (count != SAMPLES) {
    ring.capture(nullptr, 0);
    return;
  }
  for (unsigned i = 0; i < SAMPLES; i += RecordBuffer::blockSamples)
    ring.capture(words + i, RecordBuffer::blockSamples);
}

// Run on the Arduino loop, outside the I2S and AsyncTCP callbacks. Modem
// sleep can delay both incoming pulls and TCP acknowledgements by a beacon.
void serviceRecorderWiFi() {
  static bool awake = false;
  static wifi_ps_type_t previous = WIFI_PS_NONE;
  // Keep the radio awake through the last buffered reply after Stop.
  const uint32_t last = lastPull.load();
  const bool streaming = owner.load() && uint32_t(millis() - last) < timeoutMs;
  if (streaming == awake) return;
  if (streaming) {
    previous = WiFi.getSleep();
    WiFi.setSleep(false);
  } else {
    WiFi.setSleep(previous);
  }
  awake = streaming;
}
