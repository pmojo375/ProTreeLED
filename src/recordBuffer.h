#pragma once
#include "audioAnalysis.h"
#include <atomic>
#include <stddef.h>

// One I2S writer, one AsyncTCP reader. Counters are bounded by the take
// length. A published block is immutable until the reader releases it.
class RecordBuffer {
 public:
  // Split analysis blocks on the wire to keep several packets per TCP send.
  static constexpr unsigned blockSamples = 512;
  static_assert(SAMPLES % blockSamples == 0, "Partial recorder block");
  static constexpr unsigned blockBytes = blockSamples * 3;
  static constexpr unsigned maxBlocks = 600 * SAMPLE_RATE / blockSamples;
  enum State { Stopped, Recording, Full, InputError, TimedOut, Limit };

  // Called by the reader only, after the previous session has stopped.
  // Never wait on the audio core, even when disconnect races a write.
  bool start(uint8_t* storage, unsigned blocks) {
    if (!storage || !blocks || state() == Recording || writing.test_and_set()) return false;
    bytes = storage;
    capacity = blocks;
    read = written = 0;
    status = Recording;
    writing.clear();
    return true;
  }

  State state() const { return status.load(); }
  void stop() { finish(Stopped); }
  void timeout() { finish(TimedOut); }

  // Raw INMP441 words are signed 24-bit samples in the top 24 bits of
  // each I2S slot. Pack little-endian WAV bytes before any gain or gating.
  void capture(const int32_t* words, unsigned count) {
    if (state() != Recording || writing.test_and_set()) return;
    if (state() == Recording) {
      const unsigned n = written.load();
      if (count != blockSamples) {
        finish(InputError);
      } else if (n - read.load() >= capacity) {
        finish(Full);
      } else {
        uint8_t* out = bytes + (n % capacity) * blockBytes;
        for (unsigned i = 0; i < blockSamples; ++i) {
          const uint32_t word = uint32_t(words[i]);
          *out++ = uint8_t(word >> 8);
          *out++ = uint8_t(word >> 16);
          *out++ = uint8_t(word >> 24);
        }
        written = n + 1;
        if (n + 1 == maxBlocks) finish(Limit);
      }
    }
    writing.clear();
  }

  // Return a contiguous run, splitting at wrap. Only the reader calls
  // peek/release, and it must finish copying before releasing the slots.
  unsigned peek(const uint8_t*& data, unsigned maxBatch) const {
    const unsigned first = read.load();
    const unsigned available = written.load() - first;
    if (!available) return 0;
    const unsigned slot = first % capacity;
    data = bytes + slot * blockBytes;
    unsigned n = available < maxBatch ? available : maxBatch;
    return n < capacity - slot ? n : capacity - slot;
  }

  void release(unsigned blocks) { read += blocks; }
  unsigned pending() const { return written.load() - read.load(); }
  unsigned delivered() const { return read.load(); }

 private:
  void finish(State reason) {
    State expected = Recording;
    status.compare_exchange_strong(expected, reason);
  }

  uint8_t* bytes = nullptr;
  unsigned capacity = 0;
  std::atomic<unsigned> written{0}, read{0};
  std::atomic<State> status{Stopped};
  std::atomic_flag writing = ATOMIC_FLAG_INIT;
};
