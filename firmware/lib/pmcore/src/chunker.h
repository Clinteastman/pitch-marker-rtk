// Holds NMEA text waiting to go to the phone and cuts it into notifications of
// at most MTU - 3 bytes. Sentence edges do not matter: the phone joins the bytes
// and splits on '\n' (docs/ble-protocol.md, Position characteristic).
#pragma once

#include <cstddef>
#include <cstdint>

namespace pm {

// Largest notification payload for a negotiated ATT MTU. 0 means "not known yet",
// which gets the 20 bytes every link supports.
size_t notifyPayload(uint16_t mtu);

class Chunker {
 public:
  static constexpr size_t kCapacity = 4096;  // about 1.5 s of 10 Hz GGA+RMC+GST

  // Adds a whole sentence. If it does not fit, it is dropped whole (never half a
  // sentence) and counted, so a stalled phone cannot corrupt the stream.
  bool push(const char* data, size_t len);

  // Copies up to max bytes of the oldest text into out and removes them.
  size_t take(uint8_t* out, size_t max);
  // Copies without removing, so a notification that fails to send can be retried.
  size_t peek(uint8_t* out, size_t max) const;
  // Removes n bytes from the front, after a peek that was sent.
  void drop(size_t n);

  size_t pending() const { return size_; }
  uint32_t droppedLines() const { return dropped_; }
  void clear() { head_ = size_ = 0; }

 private:
  uint8_t buf_[kCapacity];
  size_t head_ = 0;  // index of the oldest byte
  size_t size_ = 0;
  uint32_t dropped_ = 0;
};

}  // namespace pm
