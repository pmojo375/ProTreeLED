#pragma once
#include "recordBuffer.h"

// Keep a reply below the ProS3 TCP send buffer (5760 bytes including
// WebSocket framing). A four-block raw reply used to require another ACK.
namespace RecordPacket {
constexpr unsigned capacity = 5640;
constexpr unsigned headerBytes = 2;

// Elide the high byte only if it is redundant sign extension throughout
// the block. Preserve all three bytes for loud signals, including clipping.
inline unsigned width(const uint8_t* raw) {
  for (unsigned i = 0; i < RecordBuffer::blockBytes; i += 3) {
    if (raw[i + 2] != (raw[i + 1] & 0x80 ? 0xff : 0)) return 3;
  }
  return 2;
}

// A little-endian pending-block count followed by (width, PCM) records.
// The browser reconstructs exactly the original 24-bit PCM before saving.
inline unsigned encode(RecordBuffer& ring, uint8_t* packet) {
  const unsigned pending = ring.pending();
  if (!pending) return 0;
  packet[0] = uint8_t(pending);
  packet[1] = uint8_t(pending >> 8);
  unsigned size = headerBytes;
  for (unsigned i = 0; i < pending; ++i) {
    const uint8_t* raw = nullptr;
    if (!ring.peek(raw, 1)) break;
    const unsigned bytes = width(raw);
    if (size + 1 + bytes * RecordBuffer::blockSamples > capacity) break;
    packet[size++] = uint8_t(bytes);
    for (unsigned j = 0; j < RecordBuffer::blockBytes; j += 3) {
      packet[size++] = raw[j];
      packet[size++] = raw[j + 1];
      if (bytes == 3) packet[size++] = raw[j + 2];
    }
    ring.release(1);
  }
  return size;
}
} // namespace RecordPacket
