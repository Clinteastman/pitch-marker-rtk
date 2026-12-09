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

// Which secrets came with a change, alongside the new values.
struct SecretsGiven {
  bool wifiPass = false;
  bool user = false;
  bool casterPass = false;
};

// Settings can be changed by anyone in Bluetooth range or on the setup page,
// with no login. So a saved secret is only kept if it still goes to the same
// place: if the caster host changes, the saved user and caster password are
// cleared unless they were given again in the same change; if the hotspot name
// changes, the saved hotspot password and the caster login are cleared the
// same way, and a new hotspot password alone also clears the caster login (the
// login travels in plain text, so a stranger's hotspot would see it). Otherwise a stranger could point the rover at their own server or
// network and collect the login.
// Changes `after` and returns notes for the phone (no values).
std::vector<std::string> guardSecrets(const Settings& before, Settings& after, const SecretsGiven& given);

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
  void reset(const Settings& s) {
    saved_ = pending_ = s;
    line_.clear();
    overflow_ = false;
    given_ = SecretsGiven();
  }

 private:
  void handleLine(std::string line);

  Settings saved_;
  Settings pending_;
  std::string line_;
  bool overflow_ = false;
  bool applied_ = false;
  SecretsGiven given_;
  std::vector<std::string> replies_;
};

}  // namespace pm
