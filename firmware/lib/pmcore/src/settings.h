// Rover settings (Wi-Fi hotspot and NTRIP caster) and the text format the phone
// writes to the Settings characteristic. See docs/ble-protocol.md.
//
// The phone writes lines of "key=value", each ending in '\n', in writes of any
// size. Changes wait in a pending copy until an "apply" line, so a half-typed
// change never reaches the caster. Replies name the key only, never a value.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pm {

struct Settings {
  std::string ssid;       // phone hotspot name
  std::string wifiPass;   // secret: never logged, read back or notified
  std::string host;       // caster, e.g. rtk2go.com
  uint16_t port = 2101;
  std::string mount;      // e.g. Dclt
  std::string user;       // secret: RTK2go wants an email address here
  std::string casterPass = "none";  // secret
  uint8_t ntripVersion = 1;  // 1 or 2
  bool sendGga = false;      // send our position upstream (only for casters that want it)

  bool wifiReady() const { return !ssid.empty(); }
  bool casterReady() const { return !host.empty() && port && !mount.empty() && !user.empty(); }
  bool operator==(const Settings& o) const;
  bool operator!=(const Settings& o) const { return !(*this == o); }
};

// Checks and sets one key. Returns an empty string if fine, or a short reason.
// The reason never includes the value.
std::string setSetting(Settings& s, const std::string& key, const std::string& value);

// Text for a Settings read: every value except the secrets, which show only
// "set" or "unset".
std::string describeSettings(const Settings& s);

class SettingsEditor {
 public:
  static constexpr size_t kMaxLine = 200;

  explicit SettingsEditor(const Settings& saved = Settings()) : saved_(saved), pending_(saved) {}

  // Bytes from one or more writes. Every finished line gets a reply.
  void feed(const uint8_t* data, size_t len);

  // Replies waiting to be notified, oldest first ("ok ssid", "err port: not a number").
  std::vector<std::string> takeReplies();

  // True once after an "apply" line changed the saved settings.
  bool takeApplied();

  const Settings& saved() const { return saved_; }
  const Settings& pending() const { return pending_; }
  // Replace both copies, e.g. after loading from flash.
  void reset(const Settings& s) { saved_ = pending_ = s; line_.clear(); overflow_ = false; }

 private:
  void handleLine(std::string line);

  Settings saved_;
  Settings pending_;
  std::string line_;
  bool overflow_ = false;
  bool applied_ = false;
  std::vector<std::string> replies_;
};

}  // namespace pm
