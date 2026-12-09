// The setup page (hotspot and caster settings without Bluetooth), what a form
// post does, and /status.json. Plain C++ so it is tested on the PC.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "settings.h"
#include "status.h"

namespace pm {

struct SetupResult {
  bool ok = false;
  std::vector<std::string> messages;  // errors if not ok, otherwise notes. Never values
  Settings settings;                  // the new settings if ok
};

// A form post from the setup page. Empty password and user fields keep what is
// saved (subject to guardSecrets). Nothing changes unless every field is valid.
SetupResult applySetupForm(const Settings& saved, const std::map<std::string, std::string>& form);

// The setup page. Secrets are never put in the page: their boxes are empty and
// say whether something is saved.
std::string setupPageHtml(const Settings& s, const std::vector<std::string>& messages, bool saved);

struct WebStatus {
  WifiState wifi = WifiState::NotSet;
  std::string ssid;
  std::string ip;            // the rover's address on the hotspot, "" if none
  std::string hostname;      // mDNS name, e.g. "rover.local"
  std::string setupNetwork;  // name of the rover's own setup network while it is on, else ""
  NtripState ntrip = NtripState::NotSet;
  NtripResult ntripResult = NtripResult::None;
  uint8_t fix = 0;
  uint8_t sats = 0;
  uint32_t rtcmBytes = 0;
};

std::string statusJson(const WebStatus& s);

}  // namespace pm
