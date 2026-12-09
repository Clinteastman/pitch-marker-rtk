// The Status record from docs/ble-protocol.md. Version 2 keeps the 14 bytes of
// version 1 unchanged and adds 6 bytes at the end for Wi-Fi and NTRIP, so the
// whole record still fits one 20-byte packet before the MTU exchange.
#pragma once

#include <cstddef>
#include <cstdint>

namespace pm {

constexpr uint8_t kStatusVersion = 2;
constexpr size_t kStatusSizeV1 = 14;
constexpr size_t kStatusSize = 20;

constexpr uint8_t kFlagRtcmRecent = 0x01;  // RTCM arrived in the last 2 s
constexpr uint8_t kFlagUartAlive = 0x02;   // receiver UART alive
constexpr uint8_t kFlagRtcmFromWifi = 0x04;  // version 2: the last RTCM came from Wi-Fi NTRIP
constexpr uint16_t kAgeNone = 0xFFFF;

enum class WifiState : uint8_t {
  NotSet = 0,      // no Wi-Fi name saved
  Connecting = 1,  // looking for the hotspot or waiting for an address
  Connected = 2,   // has an IP address
};

enum class NtripState : uint8_t {
  NotSet = 0,      // no caster saved
  Waiting = 1,     // waiting for Wi-Fi, or for the backoff timer before the next try
  Connecting = 2,  // TCP connect and request sent, waiting for the reply
  Streaming = 3,   // caster said OK and bytes are flowing
};

// Why the last NTRIP connection ended or was refused.
enum class NtripResult : uint8_t {
  None = 0,
  Ok = 1,              // connected fine (still streaming, or ended normally)
  ConnectFailed = 2,   // DNS or TCP connect failed
  Unauthorized = 3,    // 401: wrong user or password
  NoMountpoint = 4,    // caster answered with its sourcetable: mountpoint unknown or offline
  Refused = 5,         // any other refusal (403, 400, banned, junk reply)
  Timeout = 6,         // no reply, or no data for too long
  Closed = 7,          // caster closed the stream
};

struct StatusRecord {
  uint8_t fix = 0;
  uint8_t sats = 0;
  uint8_t flags = 0;
  uint16_t corrAgeTenths = kAgeNone;
  uint32_t rtcmBytes = 0;
  uint16_t mtu = 0;
  uint16_t batteryMv = 0;
  // version 2
  WifiState wifi = WifiState::NotSet;
  NtripState ntrip = NtripState::NotSet;
  NtripResult ntripResult = NtripResult::None;
  uint8_t ntripVersion = 0;  // 1 or 2 when configured, 0 if not
  uint16_t ntripConnects = 0;  // connection attempts since power on, wraps
};

// Writes the 20-byte record. out must hold kStatusSize bytes.
void packStatus(const StatusRecord& s, uint8_t* out);
// Reads a version 1 (14 bytes) or later record. Returns false if too short.
bool unpackStatus(const uint8_t* data, size_t len, StatusRecord& out, uint8_t* version = nullptr);

}  // namespace pm
