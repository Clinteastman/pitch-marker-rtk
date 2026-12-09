#include "status.h"

namespace pm {

namespace {

void put16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}

void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = static_cast<uint8_t>(v >> (8 * i));
}

uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

uint32_t get32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

void packStatus(const StatusRecord& s, uint8_t* out) {
  out[0] = kStatusVersion;
  out[1] = s.fix;
  out[2] = s.sats;
  out[3] = s.flags;
  put16(out + 4, s.corrAgeTenths);
  put32(out + 6, s.rtcmBytes);
  put16(out + 10, s.mtu);
  put16(out + 12, s.batteryMv);
  out[14] = static_cast<uint8_t>(s.wifi);
  out[15] = static_cast<uint8_t>(s.ntrip);
  out[16] = static_cast<uint8_t>(s.ntripResult);
  out[17] = s.ntripVersion;
  put16(out + 18, s.ntripConnects);
}

bool unpackStatus(const uint8_t* data, size_t len, StatusRecord& out, uint8_t* version) {
  if (len < kStatusSizeV1) return false;
  StatusRecord s;
  if (version) *version = data[0];
  s.fix = data[1];
  s.sats = data[2];
  s.flags = data[3];
  s.corrAgeTenths = get16(data + 4);
  s.rtcmBytes = get32(data + 6);
  s.mtu = get16(data + 10);
  s.batteryMv = get16(data + 12);
  if (data[0] >= 2 && len >= kStatusSize) {
    s.wifi = static_cast<WifiState>(data[14]);
    s.ntrip = static_cast<NtripState>(data[15]);
    s.ntripResult = static_cast<NtripResult>(data[16]);
    s.ntripVersion = data[17];
    s.ntripConnects = get16(data + 18);
  }
  out = s;
  return true;
}

}  // namespace pm
