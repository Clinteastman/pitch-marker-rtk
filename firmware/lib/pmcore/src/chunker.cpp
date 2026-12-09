#include "chunker.h"

namespace pm {

size_t notifyPayload(uint16_t mtu) {
  if (mtu < 23) return 20;
  if (mtu > 517) mtu = 517;
  return static_cast<size_t>(mtu) - 3;
}

bool Chunker::push(const char* data, size_t len) {
  if (len > kCapacity - size_) {
    dropped_++;
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    buf_[(head_ + size_ + i) % kCapacity] = static_cast<uint8_t>(data[i]);
  }
  size_ += len;
  return true;
}

size_t Chunker::peek(uint8_t* out, size_t max) const {
  size_t n = size_ < max ? size_ : max;
  for (size_t i = 0; i < n; i++) out[i] = buf_[(head_ + i) % kCapacity];
  return n;
}

void Chunker::drop(size_t n) {
  if (n > size_) n = size_;
  head_ = (head_ + n) % kCapacity;
  size_ -= n;
  if (size_ == 0) head_ = 0;
}

size_t Chunker::take(uint8_t* out, size_t max) {
  size_t n = peek(out, max);
  drop(n);
  return n;
}

}  // namespace pm
