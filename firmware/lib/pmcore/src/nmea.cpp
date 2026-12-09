#include "nmea.h"

#include <cstdlib>
#include <cstring>

namespace pm {

namespace {

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

size_t trimEnd(const char* line, size_t len) {
  while (len && (line[len - 1] == '\r' || line[len - 1] == '\n')) len--;
  return len;
}

}  // namespace

bool nmeaChecksumOk(const char* line, size_t len) {
  len = trimEnd(line, len);
  if (len < 4 || (line[0] != '$' && line[0] != '!')) return false;
  if (line[len - 3] != '*') return false;
  int hi = hexValue(line[len - 2]), lo = hexValue(line[len - 1]);
  if (hi < 0 || lo < 0) return false;
  uint8_t sum = 0;
  for (size_t i = 1; i < len - 3; i++) sum ^= static_cast<uint8_t>(line[i]);
  return sum == static_cast<uint8_t>(hi * 16 + lo);
}

bool nmeaIs(const char* line, size_t len, const char* type3) {
  // "$GNGGA," -> address is between '$' and the first ','
  const char* comma = static_cast<const char*>(memchr(line, ',', len));
  if (!comma || comma - line < 4) return false;
  return memcmp(comma - 3, type3, 3) == 0;
}

bool parseGga(const char* line, size_t len, GgaInfo& out) {
  if (!nmeaIs(line, len, "GGA") || !nmeaChecksumOk(line, len)) return false;
  len = trimEnd(line, len);
  len -= 3;  // drop "*HH"
  // Field 0 is the address. Wanted: 2 lat, 4 lon, 6 quality, 7 sats, 13 age.
  char field[24];
  GgaInfo info;
  size_t idx = 0, start = 0;
  for (size_t i = 0; i <= len; i++) {
    if (i < len && line[i] != ',') continue;
    size_t n = i - start;
    if (n >= sizeof(field)) n = sizeof(field) - 1;
    memcpy(field, line + start, n);
    field[n] = 0;
    switch (idx) {
      case 2:
        info.hasPosition = n > 0;
        break;
      case 4:
        info.hasPosition = info.hasPosition && n > 0;
        break;
      case 6:
        info.quality = static_cast<uint8_t>(strtoul(field, nullptr, 10));
        break;
      case 7:
        info.sats = static_cast<uint8_t>(strtoul(field, nullptr, 10));
        break;
      case 13:
        if (n) {
          double age = strtod(field, nullptr);
          if (age < 0) age = 0;
          double tenths = age * 10 + 0.5;
          info.ageTenths = tenths >= 0xFFFE ? 0xFFFE : static_cast<uint16_t>(tenths);
        }
        break;
      default:
        break;
    }
    idx++;
    start = i + 1;
  }
  if (idx < 14) return false;
  out = info;
  return true;
}

bool NmeaFramer::push(uint8_t c) {
  if (complete_) {
    complete_ = false;
    len_ = 0;
  }
  if (c == '$') {  // a new start always restarts, so a cut-off line never swallows the next
    if (inLine_ && len_ > 0) dropped_++;
    inLine_ = true;
    len_ = 0;
    buf_[len_++] = '$';
    return false;
  }
  if (!inLine_) return false;
  if (c == '\n') {
    inLine_ = false;
    size_t n = len_;
    if (n && buf_[n - 1] == '\r') n--;
    if (n < 6) {  // "$GPGGA" at least
      dropped_++;
      len_ = 0;
      return false;
    }
    buf_[n++] = '\r';
    buf_[n++] = '\n';
    len_ = n;
    complete_ = true;
    return true;
  }
  bool printable = (c >= 0x20 && c < 0x7F) || c == '\r';
  if (!printable || len_ >= kMaxLine) {
    dropped_++;
    inLine_ = false;
    len_ = 0;
    return false;
  }
  buf_[len_++] = static_cast<char>(c);
  return false;
}

}  // namespace pm
