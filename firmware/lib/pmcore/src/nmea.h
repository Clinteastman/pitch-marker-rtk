// NMEA 0183 line framing from the receiver's UART, checksums, and the GGA fields
// the firmware needs (fix quality, satellites, correction age).
#pragma once

#include <cstddef>
#include <cstdint>

namespace pm {

// True if the line has a "*HH" checksum that matches. Trailing CR/LF is ignored.
bool nmeaChecksumOk(const char* line, size_t len);

// Sentence type match on the last three letters of the address: GGA, RMC, GST.
bool nmeaIs(const char* line, size_t len, const char* type3);

struct GgaInfo {
  uint8_t quality = 0;        // 0 no fix, 1 GPS, 2 DGPS, 4 RTK fixed, 5 RTK float
  uint8_t sats = 0;
  uint16_t ageTenths = 0xFFFF;  // correction age in 0.1 s; 0xFFFF = none
  bool hasPosition = false;   // lat and lon fields are filled in
};

// Parses a GGA sentence. Returns false if it is not a GGA or the checksum fails.
bool parseGga(const char* line, size_t len, GgaInfo& out);

// Splits a UART byte stream into NMEA sentences.
// Bytes outside a sentence are thrown away (so stray binary does no harm).
// A sentence starts with '$' and ends with '\n'. Lines that are too long or hold
// non-printable bytes are dropped. Output lines always end in "\r\n".
class NmeaFramer {
 public:
  static constexpr size_t kMaxLine = 254;  // LG290P lines with 7-decimal minutes are about 90

  // Returns true when c completes a sentence; read it with line() and length().
  bool push(uint8_t c);

  const char* line() const { return buf_; }
  size_t length() const { return len_; }
  uint32_t dropped() const { return dropped_; }

 private:
  char buf_[kMaxLine + 2];
  size_t len_ = 0;
  bool inLine_ = false;
  bool complete_ = false;
  uint32_t dropped_ = 0;
};

}  // namespace pm
