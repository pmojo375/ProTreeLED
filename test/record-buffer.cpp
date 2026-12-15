#include "recordBuffer.h"
#include <cassert>
#include <cstring>
#include <thread>

int main() {
  RecordBuffer buffer;
  constexpr unsigned bytes = RecordBuffer::blockBytes;
  uint8_t storage[3 * bytes]{};
  int32_t words[SAMPLES]{};
  const uint8_t* data = nullptr;
  buffer.capture(words, SAMPLES);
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
  buffer.capture(words, SAMPLES);
  assert(buffer.peek(data, 1) == 1 && !memcmp(data, expected, sizeof(expected)));
  for (int n = 1; n <= 2; ++n) {
    words[0] = n * 256;
    buffer.capture(words, SAMPLES);
  }
  assert(buffer.peek(data, 2) == 2 && data[bytes] == 1);
  buffer.release(2);
  words[0] = 3 * 256;
  buffer.capture(words, SAMPLES);
  buffer.stop();
  buffer.capture(words, SAMPLES);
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
    buffer.capture(words, SAMPLES);
  }
  buffer.stop();
  assert(buffer.state() == RecordBuffer::Full);
  assert(buffer.peek(data, 4) == 3 && data[0] == 0 && data[2 * bytes] == 2);
  assert(buffer.start(storage, 3));
  buffer.capture(words, SAMPLES);
  buffer.capture(words, SAMPLES - 1);
  buffer.capture(words, SAMPLES);
  assert(buffer.state() == RecordBuffer::InputError && buffer.peek(data, 4) == 1);

  // Run a complete 10-minute take without waiting in real time. Keep the
  // producer at most two blocks ahead while exercising concurrent wrap.
  assert(buffer.start(storage, 3));
  std::thread producer([&] {
    for (unsigned n = 0; n < RecordBuffer::maxBlocks; ++n) {
      while (n - buffer.delivered() >= 2) std::this_thread::yield();
      words[0] = words[SAMPLES - 1] = int32_t(n * 256);
      buffer.capture(words, SAMPLES);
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
  assert(buffer.delivered() * bytes == 28800000);
}
