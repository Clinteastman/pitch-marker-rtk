// RTCM3 framing and CRC-24Q. Used to count frames for the Status record.
// The firmware forwards every byte to the receiver whether or not it parses.
//
// An RTCM3 frame is:
//   0xD3 | 6 reserved bits (0) + 10-bit length | payload | CRC-24Q (3 bytes)
#pragma once

#include <cstddef>
#include <cstdint>

namespace pm {

uint32_t crc24q(const uint8_t* data, size_t len, uint32_t crc = 0);

class RtcmCounter {
 public:
  static constexpr size_t kMaxFrame = 3 + 1023 + 3;

  // Feed bytes in any chunk size. Returns how many whole good frames ended in this chunk.
  size_t feed(const uint8_t* data, size_t len);

  uint32_t bytes() const { return bytes_; }
  uint32_t frames() const { return frames_; }
  uint32_t badCrc() const { return badCrc_; }
  uint32_t skipped() const { return skipped_; }
  // Message type of the last good frame, or 0.
  uint16_t lastType() const { return lastType_; }

 private:
  void dropFirst(size_t n);

  uint8_t buf_[kMaxFrame];
  size_t have_ = 0;
  uint32_t bytes_ = 0;
  uint32_t frames_ = 0;
  uint32_t badCrc_ = 0;
  uint32_t skipped_ = 0;
  uint16_t lastType_ = 0;
};

}  // namespace pm
