#include "rtcm.h"

#include <cstring>

namespace pm {

namespace {

struct Crc24Table {
  uint32_t v[256];
  Crc24Table() {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t crc = i << 16;
      for (int b = 0; b < 8; b++) {
        crc <<= 1;
        if (crc & 0x1000000) crc ^= 0x1864CFB;
      }
      v[i] = crc & 0xFFFFFF;
    }
  }
};

const Crc24Table& table() {
  static const Crc24Table t;
  return t;
}

}  // namespace

uint32_t crc24q(const uint8_t* data, size_t len, uint32_t crc) {
  const Crc24Table& t = table();
  for (size_t i = 0; i < len; i++) {
    crc = ((crc << 8) & 0xFFFFFF) ^ t.v[((crc >> 16) ^ data[i]) & 0xFF];
  }
  return crc;
}

void RtcmCounter::dropFirst(size_t n) {
  if (n >= have_) {
    have_ = 0;
    return;
  }
  memmove(buf_, buf_ + n, have_ - n);
  have_ -= n;
}

size_t RtcmCounter::feed(const uint8_t* data, size_t len) {
  bytes_ += static_cast<uint32_t>(len);
  size_t got = 0;
  while (len > 0) {
    size_t n = kMaxFrame - have_;
    if (n > len) n = len;
    memcpy(buf_ + have_, data, n);
    have_ += n;
    data += n;
    len -= n;
    // Parse everything that is complete. A full buffer always holds one whole
    // candidate frame, so this always makes room before the next copy.
    for (;;) {
      size_t i = 0;
      while (i < have_ && buf_[i] != 0xD3) i++;
      if (i) {
        skipped_ += static_cast<uint32_t>(i);
        dropFirst(i);
      }
      if (have_ < 3) break;
      if (buf_[1] & 0xFC) {  // reserved bits must be zero
        skipped_++;
        dropFirst(1);
        continue;
      }
      size_t length = (static_cast<size_t>(buf_[1] & 0x03) << 8) | buf_[2];
      size_t total = 3 + length + 3;
      if (have_ < total) break;
      uint32_t want = (static_cast<uint32_t>(buf_[3 + length]) << 16) |
                      (static_cast<uint32_t>(buf_[4 + length]) << 8) | buf_[5 + length];
      if (crc24q(buf_, 3 + length) != want) {
        badCrc_++;
        skipped_++;
        dropFirst(1);
        continue;
      }
      if (length >= 2) lastType_ = static_cast<uint16_t>((buf_[3] << 4) | (buf_[4] >> 4));
      frames_++;
      got++;
      dropFirst(total);
    }
  }
  return got;
}

}  // namespace pm
