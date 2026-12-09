#include "rover_core.h"

namespace pm {

namespace {
bool within(uint32_t now, uint32_t then, uint32_t ms) { return now - then < ms; }
}  // namespace

void RoverCore::onUart(const uint8_t* data, size_t len, uint32_t now) {
  if (len) {
    uartSeen_ = true;
    uartAt_ = now;
  }
  for (size_t i = 0; i < len; i++) {
    if (!framer_.push(data[i])) continue;
    const char* line = framer_.line();
    size_t n = framer_.length();
    sentences_++;
    outbox_.push(line, n);
    webOutbox_.push(line, n);
    GgaInfo g;
    if (parseGga(line, n, g)) {
      gga_ = g;
      haveGga_ = true;
      ggaAt_ = now;
      if (g.hasPosition) ggaLine_.assign(line, n);
    }
  }
}

bool RoverCore::onRtcm(const uint8_t* data, size_t len, bool fromWifi, uint32_t now) {
  if (!len) return false;
  if (fromWifi) {
    wifiSeen_ = true;
    wifiAt_ = now;
  } else if (wifiSeen_ && within(now, wifiAt_, kWifiPriorityMs)) {
    btDropped_ += static_cast<uint32_t>(len);
    return false;
  }
  rtcm_.feed(data, len);
  rtcmSeen_ = true;
  rtcmAt_ = now;
  lastFromWifi_ = fromWifi;
  return true;
}

bool RoverCore::latestGga(std::string& out, uint32_t now) const {
  if (ggaLine_.empty() || !haveGga_ || !gga_.hasPosition || !within(now, ggaAt_, kGgaFreshMs)) {
    return false;
  }
  out = ggaLine_;
  return true;
}

void RoverCore::fillStatus(StatusRecord& s, uint32_t now) const {
  bool ggaFresh = haveGga_ && within(now, ggaAt_, kGgaFreshMs);
  s.fix = ggaFresh ? gga_.quality : 0;
  s.sats = ggaFresh ? gga_.sats : 0;
  s.flags = 0;
  bool rtcmRecent = rtcmSeen_ && within(now, rtcmAt_, kRecentMs);
  if (rtcmRecent) s.flags |= kFlagRtcmRecent;
  if (uartSeen_ && within(now, uartAt_, kRecentMs)) s.flags |= kFlagUartAlive;
  if (rtcmSeen_ && lastFromWifi_) s.flags |= kFlagRtcmFromWifi;
  // The receiver's own correction age when it reports one, otherwise time since
  // the last corrections we passed it.
  if (ggaFresh && gga_.ageTenths != kAgeNone) {
    s.corrAgeTenths = gga_.ageTenths;
  } else if (rtcmSeen_) {
    uint32_t tenths = (now - rtcmAt_) / 100;
    s.corrAgeTenths = static_cast<uint16_t>(tenths > 0xFFFE ? 0xFFFE : tenths);
  } else {
    s.corrAgeTenths = kAgeNone;
  }
  s.rtcmBytes = rtcm_.bytes();
}

}  // namespace pm
