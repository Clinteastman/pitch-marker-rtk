#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "rtcm.h"

// "$" + body + "*HH\r\n" with the right checksum.
inline std::string nmeaLine(const std::string& body) {
  uint8_t sum = 0;
  for (char c : body) sum ^= static_cast<uint8_t>(c);
  char tail[8];
  std::snprintf(tail, sizeof(tail), "*%02X\r\n", sum);
  return "$" + body + tail;
}

// One RTCM3 frame with the given message type and body, like pmsim.rtcm.frame().
inline std::vector<uint8_t> rtcmFrame(uint16_t type, const std::vector<uint8_t>& body) {
  std::vector<uint8_t> payload = {static_cast<uint8_t>(type >> 4), static_cast<uint8_t>((type & 0x0F) << 4)};
  payload.insert(payload.end(), body.begin(), body.end());
  std::vector<uint8_t> f = {0xD3, static_cast<uint8_t>((payload.size() >> 8) & 0x03),
                            static_cast<uint8_t>(payload.size() & 0xFF)};
  f.insert(f.end(), payload.begin(), payload.end());
  uint32_t crc = pm::crc24q(f.data(), f.size());
  f.push_back(static_cast<uint8_t>(crc >> 16));
  f.push_back(static_cast<uint8_t>(crc >> 8));
  f.push_back(static_cast<uint8_t>(crc));
  return f;
}

inline std::vector<uint8_t> bytesOf(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

inline std::vector<uint8_t> pattern(size_t n, uint8_t seed) {
  std::vector<uint8_t> v(n);
  uint32_t x = seed * 2654435761u + 1;
  for (auto& b : v) {
    x = x * 1103515245u + 12345u;
    b = static_cast<uint8_t>(x >> 16);
  }
  return v;
}

inline const std::string kGgaFixed = nmeaLine(
    "GNGGA,124501.20,5200.0000108,N,00200.0001863,W,4,28,0.6,52.14,M,48.50,M,1.2,0000");
inline const std::string kGgaNoFix = nmeaLine("GNGGA,124501.30,,,,,0,0,,,M,,M,,");
inline const std::string kRmc = nmeaLine(
    "GNRMC,124501.20,A,5200.0000108,N,00200.0001863,W,2.53,90.0,081226,,,R,V");
inline const std::string kGst = nmeaLine("GNGST,124501.20,0.012,0.012,0.010,0.0,0.012,0.010,0.020");
