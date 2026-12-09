// The rover's data handling without any hardware: receiver bytes in, phone
// notifications out, corrections in from either source, and the Status record.
// The ESP32 build and the PC build both drive this class, so the PC run tests
// the same code that goes on the chip. Not thread safe: callers lock.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "chunker.h"
#include "nmea.h"
#include "rtcm.h"
#include "status.h"

namespace pm {

class RoverCore {
 public:
  static constexpr uint32_t kRecentMs = 2000;     // "RTCM arrived in the last 2 s", "UART alive"
  static constexpr uint32_t kWifiPriorityMs = 5000;
  static constexpr uint32_t kGgaFreshMs = 5000;

  // Bytes from the receiver's UART.
  void onUart(const uint8_t* data, size_t len, uint32_t nowMs);

  // Corrections from Wi-Fi NTRIP (fromWifi) or the Bluetooth Corrections
  // characteristic. Returns true if the bytes should go to the receiver.
  // While Wi-Fi NTRIP is delivering, Bluetooth corrections are counted but not
  // forwarded, so two streams never interleave mid-frame on the UART.
  bool onRtcm(const uint8_t* data, size_t len, bool fromWifi, uint32_t nowMs);

  // NMEA text waiting for the phone: one queue for Bluetooth, one for the
  // WebSocket, so either can be used, or both at once.
  Chunker& outbox() { return outbox_; }
  Chunker& webOutbox() { return webOutbox_; }

  // The latest GGA with a position, for casters that want it. False if none or stale.
  bool latestGga(std::string& out, uint32_t nowMs) const;

  // Fills the receiver and corrections fields of the Status record.
  void fillStatus(StatusRecord& s, uint32_t nowMs) const;

  const RtcmCounter& rtcm() const { return rtcm_; }
  uint32_t sentences() const { return sentences_; }
  uint32_t droppedSentences() const {
    return framer_.dropped() + outbox_.droppedLines() + webOutbox_.droppedLines();
  }
  uint32_t bluetoothRtcmDropped() const { return btDropped_; }

 private:
  NmeaFramer framer_;
  Chunker outbox_;
  Chunker webOutbox_;
  RtcmCounter rtcm_;
  GgaInfo gga_;
  bool haveGga_ = false;
  uint32_t ggaAt_ = 0;
  std::string ggaLine_;
  bool uartSeen_ = false;
  uint32_t uartAt_ = 0;
  bool rtcmSeen_ = false;
  uint32_t rtcmAt_ = 0;
  bool wifiSeen_ = false;
  uint32_t wifiAt_ = 0;
  bool lastFromWifi_ = false;
  uint32_t sentences_ = 0;
  uint32_t btDropped_ = 0;
};

}  // namespace pm
