#include "recordPacket.h"
#include <cassert>
#include <cstring>
#include <thread>

int main() {
  static_assert(SAMPLE_RATE == 32000 && SAMPLES == 1024, "32 kHz audio engine");
  constexpr unsigned blockSamples = RecordBuffer::blockSamples;
  RecordBuffer buffer;
  constexpr unsigned bytes = RecordBuffer::blockBytes;
  uint8_t storage[3 * bytes]{};
  int32_t words[blockSamples]{};
  const uint8_t* data = nullptr;
  buffer.capture(words, blockSamples);
  assert(buffer.peek(data, 4) == 0);
  assert(!buffer.start(nullptr, 3));
  assert(buffer.start(storage, 3));
  assert(!buffer.start(storage, 3));

  // Include negative full scale, -1, zero and positive full scale.
  // Ignore the bottom padding byte in each 32-bit I2S word.
  words[0] = INT32_MIN;
  words[1] = -256;
  words[2] = 0;
  words[3] = INT32_MAX;
  words[4] = 0x123456ab;
  const uint8_t expected[] = {0,0,128, 255,255,255, 0,0,0, 255,255,127, 86,52,18};
  buffer.capture(words, blockSamples);
  assert(buffer.peek(data, 1) == 1 && !memcmp(data, expected, sizeof(expected)));
  for (int n = 1; n <= 2; ++n) {
    words[0] = n * 256;
    buffer.capture(words, blockSamples);
  }
  assert(buffer.peek(data, 2) == 2 && data[bytes] == 1);
  buffer.release(2);
  words[0] = 3 * 256;
  buffer.capture(words, blockSamples);
  buffer.stop();
  buffer.capture(words, blockSamples);
  // Wrap splits a pull into two contiguous runs. Stop still drains both.
  assert(buffer.peek(data, 4) == 1 && data[0] == 2);
  buffer.release(1);
  assert(buffer.peek(data, 4) == 1 && data[0] == 3);
  buffer.release(1);
  assert(buffer.delivered() == 4 && buffer.peek(data, 4) == 0);

  assert(buffer.start(storage, 3));
  assert(buffer.delivered() == 0 && buffer.peek(data, 4) == 0);
  for (int n = 0; n <= 3; ++n) {
    words[0] = n * 256;
    buffer.capture(words, blockSamples);
  }
  buffer.stop();
  assert(buffer.state() == RecordBuffer::Full);
  assert(buffer.peek(data, 4) == 3 && data[0] == 0 && data[2 * bytes] == 2);
  assert(buffer.start(storage, 3));
  buffer.capture(words, blockSamples);
  buffer.capture(words, blockSamples - 1);
  buffer.capture(words, blockSamples);
  assert(buffer.state() == RecordBuffer::InputError && buffer.peek(data, 4) == 1);

  // A block is compact only if sign-extension recreates every sample.
  // Cross a ring wrap and mix compact blocks with full-scale audio.
  uint8_t large[6 * bytes], packet[RecordPacket::capacity];
  int32_t quiet[blockSamples] = {-32768 * 256, -256, 0, 32767 * 256};
  assert(buffer.start(large, 6));
  for (int i = 0; i < 4; ++i) buffer.capture(quiet, blockSamples);
  buffer.release(4);
  for (int i = 0; i < 4; ++i) buffer.capture(quiet, blockSamples);
  words[0] = INT32_MIN;
  buffer.capture(words, blockSamples);
  buffer.capture(words, blockSamples);
  buffer.stop();
  assert(RecordPacket::encode(buffer, packet) == 2 + 4 * 1025 + 1537);
  const uint8_t compact[] = {6, 0, 2, 0,128, 255,255, 0,0, 255,127};
  assert(!memcmp(packet, compact, sizeof(compact)));
  assert(packet[2 + 4 * 1025] == 3);
  assert(!memcmp(packet + 3 + 4 * 1025, expected, sizeof(expected)));
  assert(buffer.pending() == 1);
  assert(RecordPacket::encode(buffer, packet) == 2 + 1537);
  assert(RecordPacket::encode(buffer, packet) == 0);
  assert(buffer.start(large, 6));
  for (int i = 0; i < 6; ++i) buffer.capture(words, blockSamples);
  assert(RecordPacket::encode(buffer, packet) == 2 + 3 * 1537);
  assert(buffer.pending() == 3);
  buffer.stop();

  // Run a complete 10-minute take without waiting in real time. Keep the
  // producer at most two blocks ahead while exercising concurrent wrap.
  assert(buffer.start(storage, 3));
  std::thread producer([&] {
    for (unsigned n = 0; n < RecordBuffer::maxBlocks; ++n) {
      while (n - buffer.delivered() >= 2) std::this_thread::yield();
      words[0] = words[blockSamples - 1] = int32_t(n * 256);
      buffer.capture(words, blockSamples);
    }
  });
  for (unsigned n = 0; n < RecordBuffer::maxBlocks; ++n) {
    while (!buffer.peek(data, 1)) std::this_thread::yield();
    assert((data[0] | unsigned(data[1]) << 8) == n);
    assert(!memcmp(data, data + bytes - 3, 3));
    buffer.release(1);
  }
  producer.join();
  assert(buffer.state() == RecordBuffer::Limit);
  assert(buffer.delivered() * bytes == 57600000);
}
