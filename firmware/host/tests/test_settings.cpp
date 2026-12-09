// Settings parsing and the Settings characteristic's line protocol.
#include "helpers.h"
#include "settings.h"
#include "test.h"

using namespace pm;

namespace {
const std::string kEmail = "someone@example.com";
const std::string kWifiPass = "hotspot-secret-123";

void feedText(SettingsEditor& e, const std::string& text, size_t step) {
  for (size_t i = 0; i < text.size(); i += step) {
    size_t n = std::min(step, text.size() - i);
    e.feed(reinterpret_cast<const uint8_t*>(text.data() + i), n);
  }
}

bool mentions(const std::vector<std::string>& v, const std::string& needle) {
  for (auto& s : v) {
    if (s.find(needle) != std::string::npos) return true;
  }
  return false;
}
}  // namespace

TEST(settings_good_values) {
  Settings s;
  CHECK_STR(setSetting(s, "ssid", "Chris's phone"), "");
  CHECK_STR(setSetting(s, "pass", kWifiPass), "");
  CHECK_STR(setSetting(s, "pass", ""), "");  // open hotspot
  CHECK_STR(setSetting(s, "host", "rtk2go.com"), "");
  CHECK_STR(setSetting(s, "port", "2101"), "");
  CHECK_STR(setSetting(s, "mount", "Dclt"), "");
  CHECK_STR(setSetting(s, "user", kEmail), "");
  CHECK_STR(setSetting(s, "ntrippass", "none"), "");
  CHECK_STR(setSetting(s, "ntrip", "2"), "");
  CHECK_STR(setSetting(s, "gga", "1"), "");
  CHECK_EQ(s.port, 2101);
  CHECK_EQ(s.ntripVersion, 2);
  CHECK(s.sendGga);
  CHECK(s.wifiReady() && s.casterReady());
}

TEST(settings_bad_values) {
  Settings s;
  CHECK(!setSetting(s, "ssid", "").empty());
  CHECK(!setSetting(s, "ssid", std::string(33, 'x')).empty());
  CHECK(!setSetting(s, "pass", "short").empty());
  CHECK(!setSetting(s, "pass", std::string(64, 'x')).empty());
  CHECK(!setSetting(s, "host", "rtk2go.com/x").empty());
  CHECK(!setSetting(s, "host", "rtk 2go").empty());
  CHECK(!setSetting(s, "port", "0").empty());
  CHECK(!setSetting(s, "port", "65536").empty());
  CHECK(!setSetting(s, "port", "21a").empty());
  CHECK(!setSetting(s, "mount", "Dclt HTTP/1.0").empty());  // would break the request line
  CHECK(!setSetting(s, "mount", "a/b").empty());
  CHECK(!setSetting(s, "user", "a:b").empty());
  CHECK(!setSetting(s, "user", "a b").empty());
  CHECK(!setSetting(s, "ntrip", "3").empty());
  CHECK(!setSetting(s, "gga", "yes").empty());
  CHECK_STR(setSetting(s, "colour", "red"), "unknown key");
  CHECK(!s.wifiReady() && !s.casterReady());
}

TEST(settings_describe_hides_secrets) {
  Settings s;
  setSetting(s, "ssid", "MyHotspot");
  setSetting(s, "pass", kWifiPass);
  setSetting(s, "host", "rtk2go.com");
  setSetting(s, "mount", "Dclt");
  setSetting(s, "user", kEmail);
  std::string d = describeSettings(s);
  CHECK(d.find("ssid=MyHotspot\n") != std::string::npos);
  CHECK(d.find("pass=set\n") != std::string::npos);
  CHECK(d.find("user=set\n") != std::string::npos);
  CHECK(d.find("mount=Dclt\n") != std::string::npos);
  CHECK(d.find(kWifiPass) == std::string::npos);
  CHECK(d.find(kEmail) == std::string::npos);
  CHECK(describeSettings(Settings()).find("user=unset") != std::string::npos);
}

TEST(settings_editor_waits_for_apply) {
  std::string script = "ssid=MyHotspot\npass=" + kWifiPass + "\nhost=rtk2go.com\r\nport=2101\nmount=Dclt\nuser=" +
                       kEmail + "\n";
  for (size_t step : {1u, 7u, 20u, 182u, 1000u}) {
    SettingsEditor e;
    feedText(e, script, step);
    auto r = e.takeReplies();
    CHECK_EQ(r.size(), 6u);
    CHECK(!e.takeApplied());
    CHECK(!e.saved().casterReady());  // nothing used until apply
    CHECK(e.pending().casterReady());
    feedText(e, "apply\n", step);
    r = e.takeReplies();
    CHECK(r.size() == 1 && r[0] == "ok apply");
    CHECK(e.takeApplied());
    CHECK(!e.takeApplied());  // only once
    CHECK(e.saved().casterReady() && e.saved().wifiReady());
    CHECK_STR(e.saved().user, kEmail);
  }
}

TEST(settings_editor_replies_never_echo_values) {
  SettingsEditor e;
  feedText(e, "pass=" + kWifiPass + "\nuser=" + kEmail + "\npass=bad\nuser=bad user\n" + kWifiPass +
                  "\n" + kEmail + "=x\nport=99999\n",
           20);
  auto r = e.takeReplies();
  CHECK_EQ(r.size(), 7u);
  CHECK(!mentions(r, kWifiPass));
  CHECK(!mentions(r, kEmail));
  CHECK(!mentions(r, "bad"));
  CHECK(!mentions(r, "99999"));
  CHECK(r.size() == 7 && r[0] == "ok pass" && r[1] == "ok user" && r[4] == "err unknown command" &&
        r[5] == "err unknown key");
}

TEST(settings_editor_cancel_forget_and_long_lines) {
  Settings saved;
  setSetting(saved, "ssid", "Old");
  SettingsEditor e(saved);
  feedText(e, "ssid=New\ncancel\napply\n", 50);
  CHECK(!e.takeApplied());  // apply with nothing changed is not a change
  CHECK_STR(e.saved().ssid, "Old");
  feedText(e, "ssid=" + std::string(300, 'x') + "\nforget\napply\n", 50);
  auto r = e.takeReplies();
  CHECK(mentions(r, "err line too long"));
  CHECK(e.takeApplied());
  CHECK(e.saved().ssid.empty());
}

TEST(settings_caster_change_clears_login) {
  // Codex P1: a stranger must not be able to send the saved login to their own server.
  Settings saved;
  setSetting(saved, "host", "rtk2go.com");
  setSetting(saved, "mount", "Dclt");
  setSetting(saved, "user", kEmail);
  setSetting(saved, "ntrippass", "secret-pw");
  SettingsEditor e(saved);
  feedText(e, "host=attacker.example\napply\n", 20);
  auto r = e.takeReplies();
  CHECK(e.takeApplied());
  CHECK_STR(e.saved().host, "attacker.example");
  CHECK(e.saved().user.empty());
  CHECK_STR(e.saved().casterPass, "none");
  CHECK(!e.saved().casterReady());  // so the client never connects with it
  CHECK(mentions(r, "note user cleared"));
  CHECK(!mentions(r, kEmail));
  // Changing the mountpoint on the same caster keeps the login.
  SettingsEditor same(saved);
  feedText(same, "mount=Other\napply\n", 20);
  CHECK_STR(same.saved().user, kEmail);
  // Giving the login again with the new caster keeps it.
  SettingsEditor again(saved);
  feedText(again, "host=other.example\nuser=" + kEmail + "\napply\n", 20);
  CHECK_STR(again.saved().user, kEmail);
  CHECK_STR(again.saved().casterPass, "none");  // not given again: reset
}

TEST(settings_hotspot_change_clears_password) {
  Settings saved;
  setSetting(saved, "ssid", "MyHotspot");
  setSetting(saved, "pass", kWifiPass);
  SettingsEditor e(saved);
  setSetting(saved, "host", "rtk2go.com");
  setSetting(saved, "mount", "Dclt");
  setSetting(saved, "user", kEmail);
  setSetting(saved, "ntrippass", "caster-secret");
  e.reset(saved);
  feedText(e, "ssid=EvilTwin\napply\n", 20);
  CHECK(e.saved().wifiPass.empty());
  // The caster login would cross the stranger's network in plain text: cleared too.
  CHECK(e.saved().user.empty());
  CHECK_STR(e.saved().casterPass, "none");
  auto replies = e.takeReplies();
  CHECK(mentions(replies, "note pass cleared"));
  CHECK(mentions(replies, "note user cleared: the hotspot changed"));
  CHECK(!mentions(replies, kEmail));
  SettingsEditor ok(saved);
  feedText(ok, "ssid=NewPhone\npass=" + kWifiPass + "\nuser=" + kEmail + "\napply\n", 20);
  CHECK_STR(ok.saved().wifiPass, kWifiPass);
  CHECK_STR(ok.saved().user, kEmail);
  // Same name, new (or no) password: could be a copy of the hotspot, so the
  // caster login goes too.
  SettingsEditor same(saved);
  feedText(same, "pass=\napply\n", 20);
  CHECK(same.saved().user.empty());
  CHECK_STR(same.saved().casterPass, "none");
  CHECK(mentions(same.takeReplies(), "note user cleared: the hotspot changed"));
  SettingsEditor sameOk(saved);
  feedText(sameOk, "pass=another-pass-99\nuser=" + kEmail + "\napply\n", 20);
  CHECK_STR(sameOk.saved().user, kEmail);
  // The guard only looks at changes made since the last apply.
  SettingsEditor two(saved);
  feedText(two, "pass=" + kWifiPass + "\napply\nssid=Other\napply\n", 20);
  CHECK(two.saved().wifiPass.empty());
}
