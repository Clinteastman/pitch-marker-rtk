#include "settings.h"

#include <cstdlib>

namespace pm {

namespace {

bool allBytes(const std::string& v, bool (*ok)(unsigned char)) {
  for (unsigned char c : v) {
    if (!ok(c)) return false;
  }
  return true;
}

// Printable ASCII and UTF-8 bytes; no control characters.
bool textByte(unsigned char c) { return c >= 0x20 && c != 0x7F; }
bool asciiPrintable(unsigned char c) { return c >= 0x20 && c < 0x7F; }
bool hostByte(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
         c == '-';
}
bool mountByte(unsigned char c) { return hostByte(c) || c == '_'; }
// Basic auth splits on the first ':', and a space or control byte in the user
// would make a request the caster may treat as nonsense.
bool userByte(unsigned char c) { return c > 0x20 && c < 0x7F && c != ':'; }

std::string lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

bool parseUint(const std::string& v, unsigned long maxValue, unsigned long& out) {
  if (v.empty() || v.size() > 5) return false;
  for (char c : v) {
    if (c < '0' || c > '9') return false;
  }
  out = strtoul(v.c_str(), nullptr, 10);
  return out <= maxValue;
}

}  // namespace

bool Settings::operator==(const Settings& o) const {
  return ssid == o.ssid && wifiPass == o.wifiPass && host == o.host && port == o.port &&
         mount == o.mount && user == o.user && casterPass == o.casterPass &&
         ntripVersion == o.ntripVersion && sendGga == o.sendGga;
}

std::string setSetting(Settings& s, const std::string& key, const std::string& value) {
  unsigned long n = 0;
  if (key == "ssid") {
    if (value.empty() || value.size() > 32) return "1 to 32 bytes";
    if (!allBytes(value, textByte)) return "control characters";
    s.ssid = value;
  } else if (key == "pass") {
    // WPA2 passphrase: 8 to 63 printable ASCII. Empty means an open hotspot.
    if (!value.empty() && (value.size() < 8 || value.size() > 63)) return "empty or 8 to 63 characters";
    if (!allBytes(value, asciiPrintable)) return "printable ASCII only";
    s.wifiPass = value;
  } else if (key == "host") {
    if (value.empty() || value.size() > 63) return "1 to 63 characters";
    if (!allBytes(value, hostByte)) return "letters, digits, dots and dashes only";
    s.host = value;
  } else if (key == "port") {
    if (!parseUint(value, 65535, n) || n == 0) return "1 to 65535";
    s.port = static_cast<uint16_t>(n);
  } else if (key == "mount") {
    if (value.empty() || value.size() > 63) return "1 to 63 characters";
    if (!allBytes(value, mountByte)) return "letters, digits, '.', '-' and '_' only";
    s.mount = value;
  } else if (key == "user") {
    if (value.empty() || value.size() > 63) return "1 to 63 characters";
    if (!allBytes(value, userByte)) return "no spaces, ':' or control characters";
    s.user = value;
  } else if (key == "ntrippass") {
    if (value.size() > 63) return "up to 63 characters";
    if (!allBytes(value, asciiPrintable)) return "printable ASCII only";
    s.casterPass = value;
  } else if (key == "ntrip") {
    if (value != "1" && value != "2") return "1 or 2";
    s.ntripVersion = static_cast<uint8_t>(value[0] - '0');
  } else if (key == "gga") {
    if (value != "0" && value != "1") return "0 or 1";
    s.sendGga = value == "1";
  } else {
    return "unknown key";
  }
  return "";
}

std::string describeSettings(const Settings& s) {
  std::string out;
  out += "ssid=" + s.ssid + "\n";
  out += std::string("pass=") + (s.wifiPass.empty() ? "unset" : "set") + "\n";
  out += "host=" + s.host + "\n";
  out += "port=" + std::to_string(s.port) + "\n";
  out += "mount=" + s.mount + "\n";
  out += std::string("user=") + (s.user.empty() ? "unset" : "set") + "\n";
  out += std::string("ntrippass=") + (s.casterPass.empty() ? "unset" : "set") + "\n";
  out += "ntrip=" + std::to_string(s.ntripVersion) + "\n";
  out += std::string("gga=") + (s.sendGga ? "1" : "0") + "\n";
  return out;
}

std::vector<std::string> guardSecrets(const Settings& before, Settings& after, const SecretsGiven& given) {
  std::vector<std::string> notes;
  // The caster login goes out in plain text (NTRIP over TCP), so whoever runs
  // the network sees it too: a new hotspot, or a new password for the same
  // name (someone else's hotspot can copy a name), is as much a new
  // destination as a new caster.
  bool hostChanged = after.host != before.host;
  if (hostChanged || after.ssid != before.ssid || after.wifiPass != before.wifiPass) {
    std::string why = hostChanged ? "the caster changed" : "the hotspot changed";
    if (!given.user && !after.user.empty()) {
      after.user.clear();
      notes.push_back("user cleared: " + why + ", send user again");
    }
    if (!given.casterPass && after.casterPass != Settings().casterPass) {
      after.casterPass = Settings().casterPass;
      notes.push_back("ntrippass reset: " + why + ", send ntrippass again");
    }
  }
  if (after.ssid != before.ssid && !given.wifiPass && !after.wifiPass.empty()) {
    after.wifiPass.clear();
    notes.push_back("pass cleared: the hotspot changed, send pass again");
  }
  return notes;
}

void SettingsEditor::feed(const uint8_t* data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    char c = static_cast<char>(data[i]);
    if (c == '\n') {
      if (overflow_) {
        replies_.push_back("err line too long");
      } else {
        handleLine(line_);
      }
      line_.clear();
      overflow_ = false;
      continue;
    }
    if (overflow_) continue;
    if (line_.size() >= kMaxLine) {
      overflow_ = true;
      line_.clear();
      continue;
    }
    line_ += c;
  }
}

void SettingsEditor::handleLine(std::string line) {
  if (!line.empty() && line.back() == '\r') line.pop_back();
  if (line.empty()) return;
  size_t eq = line.find('=');
  if (eq == std::string::npos) {
    std::string cmd = lower(line);
    if (cmd == "apply") {
      std::vector<std::string> notes = guardSecrets(saved_, pending_, given_);
      given_ = SecretsGiven();
      if (pending_ != saved_) {
        saved_ = pending_;
        applied_ = true;
      }
      for (auto& n : notes) replies_.push_back("note " + n);
      replies_.push_back("ok apply");
    } else if (cmd == "cancel") {
      pending_ = saved_;
      given_ = SecretsGiven();
      replies_.push_back("ok cancel");
    } else if (cmd == "forget") {
      pending_ = Settings();
      given_ = SecretsGiven();
      replies_.push_back("ok forget");
    } else {
      replies_.push_back("err unknown command");
    }
    return;
  }
  std::string key = lower(line.substr(0, eq));
  std::string why = setSetting(pending_, key, line.substr(eq + 1));
  if (why.empty()) {
    if (key == "pass") given_.wifiPass = true;
    if (key == "user") given_.user = true;
    if (key == "ntrippass") given_.casterPass = true;
    replies_.push_back("ok " + key);
  } else if (why == "unknown key") {
    replies_.push_back("err unknown key");  // do not echo what was sent
  } else {
    replies_.push_back("err " + key + ": " + why);
  }
}

std::vector<std::string> SettingsEditor::takeReplies() {
  std::vector<std::string> out;
  out.swap(replies_);
  return out;
}

bool SettingsEditor::takeApplied() {
  bool a = applied_;
  applied_ = false;
  return a;
}

}  // namespace pm
