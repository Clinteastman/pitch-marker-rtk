// NTRIP request and reply parsing, backoff, chunked decoding, and the client's
// state machine against a scripted fake network.
#include <deque>

#include "helpers.h"
#include "ntrip.h"
#include "rover_core.h"
#include "test.h"

using namespace pm;

namespace {

const std::string kEmail = "someone@example.com";

Settings caster(uint8_t version = 1, bool gga = false) {
  Settings s;
  s.host = "caster.test";
  s.port = 2101;
  s.mount = "Dclt";
  s.user = kEmail;
  s.casterPass = "none";
  s.ntripVersion = version;
  s.sendGga = gga;
  return s;
}

// A scripted network. Each connect() pops the next Behaviour.
struct FakeLink : TcpLink {
  struct Behaviour {
    bool connectOk = true;
    std::string reply;        // sent as soon as the request arrives
    bool closeAfterReply = false;
  };
  std::deque<Behaviour> script;
  Behaviour current;
  bool open = false;
  std::string incoming;       // waiting to be read
  std::string written;        // everything the client sent on this connection
  std::vector<std::string> requests;
  int connects = 0;
  bool closeWhenEmpty = false;

  bool connect(const char*, uint16_t, uint32_t) override {
    connects++;
    current = script.empty() ? Behaviour{false, "", false} : script.front();
    if (!script.empty()) script.pop_front();
    if (!current.connectOk) return false;
    open = true;
    incoming.clear();
    written.clear();
    closeWhenEmpty = current.closeAfterReply;
    return true;
  }
  int read(uint8_t* buf, size_t max) override {
    if (!open) return -1;
    if (incoming.empty()) return closeWhenEmpty ? -1 : 0;
    size_t n = std::min(max, incoming.size());
    memcpy(buf, incoming.data(), n);
    incoming.erase(0, n);
    return static_cast<int>(n);
  }
  bool write(const uint8_t* d, size_t n) override {
    if (!open) return false;
    bool first = written.empty();
    written.append(reinterpret_cast<const char*>(d), n);
    if (first) {
      requests.push_back(written);
      incoming += current.reply;
    }
    return true;
  }
  void close() override { open = false; }
  void push(const std::vector<uint8_t>& d) { incoming.append(d.begin(), d.end()); }
};

struct Rig {
  FakeLink link;
  std::string got;
  std::vector<std::string> logs;
  std::string gga;
  NtripClient client{link, [this](const uint8_t* d, size_t n) { got.append(reinterpret_cast<const char*>(d), n); },
                     [this](std::string& out) {
                       if (gga.empty()) return false;
                       out = gga;
                       return true;
                     },
                     [this](const std::string& m) { logs.push_back(m); }};

  // Runs the loop every 10 ms from `from` to `to`.
  void run(uint32_t from, uint32_t to) {
    for (uint32_t t = from; t <= to; t += 10) client.loop(t);
  }
  bool logsClean() const {
    for (auto& l : logs) {
      if (l.find(kEmail) != std::string::npos || l.find(base64(kEmail + ":none")) != std::string::npos)
        return false;
    }
    return true;
  }
};

std::string frames(int n) {
  std::string s;
  for (int i = 0; i < n; i++) {
    auto f = rtcmFrame(1077, pattern(100, static_cast<uint8_t>(i)));
    s.append(f.begin(), f.end());
  }
  return s;
}

}  // namespace

TEST(base64_vectors) {
  CHECK_STR(base64(""), "");
  CHECK_STR(base64("f"), "Zg==");
  CHECK_STR(base64("fo"), "Zm8=");
  CHECK_STR(base64("foo"), "Zm9v");
  CHECK_STR(base64("foob"), "Zm9vYg==");
  CHECK_STR(base64("someone@example.com:none"), "c29tZW9uZUBleGFtcGxlLmNvbTpub25l");
}

TEST(request_v1_matches_proven_request) {
  // Same lines as sim/pmsim/ntrip.py request_bytes(), which RTK2go accepted.
  std::string want =
      "GET /Dclt HTTP/1.0\r\nHost: caster.test\r\nUser-Agent: NTRIP pitch-marker-rtk/0.1\r\n"
      "Accept: */*\r\nAuthorization: Basic c29tZW9uZUBleGFtcGxlLmNvbTpub25l\r\n\r\n";
  CHECK_STR(ntripRequest(caster(1), ""), want);
}

TEST(request_v2_has_version_and_gga) {
  std::string r = ntripRequest(caster(2), kGgaFixed);
  CHECK(r.rfind("GET /Dclt HTTP/1.1\r\n", 0) == 0);
  CHECK(r.find("Host: caster.test:2101\r\n") != std::string::npos);
  CHECK(r.find("Ntrip-Version: Ntrip/2.0\r\n") != std::string::npos);
  std::string ggaLine = kGgaFixed.substr(0, kGgaFixed.size() - 2);
  CHECK(r.find("Ntrip-GGA: " + ggaLine + "\r\n") != std::string::npos);
  CHECK(r.size() > 4 && r.compare(r.size() - 4, 4, "\r\n\r\n") == 0);
}

TEST(reply_kinds) {
  CHECK(classifyReply("ICY 200 OK\r") == ReplyKind::IcyOk);
  CHECK(classifyReply("HTTP/1.1 200 OK") == ReplyKind::HttpOk);
  CHECK(classifyReply("HTTP/1.0 200 OK") == ReplyKind::HttpOk);
  CHECK(classifyReply("SOURCETABLE 200 OK") == ReplyKind::SourceTable);
  CHECK(classifyReply("HTTP/1.1 401 Unauthorized") == ReplyKind::Unauthorized);
  CHECK(classifyReply("HTTP/1.1 404 Not Found") == ReplyKind::NotFound);
  CHECK(classifyReply("HTTP/1.1 403 Forbidden") == ReplyKind::Refused);
  CHECK(classifyReply("You have just sent nonsense") == ReplyKind::Refused);
}

TEST(backoff_sequences) {
  Backoff b;
  const uint32_t fails[] = {5000, 10000, 20000, 40000, 80000, 160000, 300000, 300000};
  for (uint32_t w : fails) CHECK_EQ(b.next(NtripResult::Timeout), w);
  b.reset();
  const uint32_t refusals[] = {120000, 240000, 480000, 960000, 1800000, 1800000};
  for (uint32_t w : refusals) CHECK_EQ(b.next(NtripResult::Unauthorized), w);
}

TEST(chunked_decoder_any_split) {
  std::string body = frames(3);
  std::string enc;
  char head[16];
  snprintf(head, sizeof(head), "%zx\r\n", body.size() - 50);
  enc += head + body.substr(0, body.size() - 50) + "\r\n";
  snprintf(head, sizeof(head), "%X;ext=1\r\n", 50);
  enc += head + body.substr(body.size() - 50) + "\r\n0\r\n\r\n";
  for (size_t step : {1u, 3u, 64u, 4096u}) {
    ChunkedDecoder d;
    std::string out;
    bool ok = true;
    for (size_t i = 0; i < enc.size(); i += step) {
      size_t n = std::min(step, enc.size() - i);
      ok = ok && d.feed(reinterpret_cast<const uint8_t*>(enc.data() + i), n, out);
    }
    CHECK(ok);
    CHECK(out == body);
    CHECK(d.finished());
  }
  ChunkedDecoder bad;
  std::string out;
  CHECK(!bad.feed(reinterpret_cast<const uint8_t*>("zz\r\n"), 4, out));
}

TEST(client_waits_for_settings_and_network) {
  Rig r;
  r.run(0, 20000);
  CHECK_EQ(r.link.connects, 0);
  CHECK(r.client.state() == NtripState::NotSet);
  r.client.configure(caster(), 20000);
  r.run(20000, 40000);
  CHECK_EQ(r.link.connects, 0);  // no Wi-Fi yet
  CHECK(r.client.state() == NtripState::Waiting);
}

TEST(client_v1_streams_rtcm) {
  Rig r;
  r.link.script.push_back({true, "ICY 200 OK\r\n\r\n", false});
  r.client.configure(caster(), 0);
  r.client.setNetworkUp(true, 0);
  r.run(0, 2000);
  CHECK_EQ(r.link.connects, 1);
  CHECK(r.client.state() == NtripState::Streaming);
  CHECK(r.client.lastResult() == NtripResult::Ok);
  CHECK(r.link.requests.size() == 1 && r.link.requests[0] == ntripRequest(caster(), ""));
  std::string want = frames(5);
  r.link.incoming += want;
  r.run(2000, 3000);
  CHECK(r.got == want);  // the blank line after ICY 200 OK is not passed on
  CHECK_EQ(r.client.bytes(), static_cast<uint32_t>(want.size()));
  CHECK(r.logsClean());
}

TEST(client_v2_chunked_stream) {
  Rig r;
  std::string body = frames(4);
  char head[16];
  snprintf(head, sizeof(head), "%zx\r\n", body.size());
  std::string reply = "HTTP/1.1 200 OK\r\nNtrip-Version: Ntrip/2.0\r\nTransfer-Encoding: chunked\r\n\r\n" +
                      std::string(head) + body + "\r\n";
  r.link.script.push_back({true, reply, false});
  r.client.configure(caster(2), 0);
  r.client.setNetworkUp(true, 0);
  r.run(0, 2000);
  CHECK(r.client.state() == NtripState::Streaming);
  CHECK(r.got == body);
  CHECK(r.link.requests.size() == 1 && r.link.requests[0].find("Ntrip-Version: Ntrip/2.0") != std::string::npos);
}

TEST(client_v2_sourcetable_is_a_refusal) {
  Rig r;
  r.link.script.push_back({true,
                           "HTTP/1.1 200 OK\r\nNtrip-Version: Ntrip/2.0\r\nContent-Type: gnss/sourcetable\r\n"
                           "Content-Length: 30\r\n\r\nSTR;TEST;\r\nENDSOURCETABLE\r\n",
                           true});
  r.client.configure(caster(2), 0);
  r.client.setNetworkUp(true, 0);
  r.run(0, 2000);
  CHECK(r.client.lastResult() == NtripResult::NoMountpoint);
  CHECK(r.got.empty());  // the table never reaches the receiver
  CHECK_EQ(r.client.nextAttemptInMs(2000), 121010u - 2000u);
}

TEST(client_refusals_back_off_long) {
  Rig r;
  r.link.script.push_back({true, "HTTP/1.1 401 Unauthorized\r\n\r\n", true});
  r.link.script.push_back({true, "SOURCETABLE 200 OK\r\nSTR;x\r\nENDSOURCETABLE\r\n", true});
  r.link.script.push_back({true, "You have just sent nonsense to the NTRIP Caster", true});
  r.client.configure(caster(), 0);
  r.client.setNetworkUp(true, 0);  // first try 1 s after Wi-Fi comes up
  r.run(0, 2000);
  CHECK(r.client.lastResult() == NtripResult::Unauthorized);
  CHECK_EQ(r.client.nextAttemptInMs(2000), 121010u - 2000u);
  r.run(2000, 121000);
  CHECK_EQ(r.link.connects, 1);  // nothing for 2 minutes
  r.run(121010, 122000);
  CHECK_EQ(r.link.connects, 2);
  CHECK(r.client.lastResult() == NtripResult::NoMountpoint);
  r.run(122000, 361010);
  CHECK_EQ(r.link.connects, 2);  // then 4 minutes
  r.run(361020, 362000);
  CHECK_EQ(r.link.connects, 3);
  CHECK(r.client.lastResult() == NtripResult::Refused);
  CHECK(r.logsClean());
}

TEST(client_connect_failures_never_hammer) {
  Rig r;  // empty script: every connect fails
  r.client.configure(caster(), 0);
  r.client.setNetworkUp(true, 0);
  r.run(0, 3600000);  // one hour
  // 0, 5, 15, 35, 75, 155, 315 s, then every 300 s: 7 + 10 = 17 tries in an hour.
  CHECK_EQ(r.link.connects, 17);
  CHECK(r.client.lastResult() == NtripResult::ConnectFailed);
}

TEST(client_reconnects_after_drop) {
  Rig r;
  for (int i = 0; i < 3; i++) r.link.script.push_back({true, "ICY 200 OK\r\n", false});
  r.client.configure(caster(), 0);
  r.client.setNetworkUp(true, 0);
  // stream for 2 minutes with data every second
  for (uint32_t t = 0; t <= 120000; t += 10) {
    if (t % 1000 == 500) r.link.incoming += frames(1);
    r.client.loop(t);
  }
  CHECK(r.client.state() == NtripState::Streaming);
  r.link.closeWhenEmpty = true;  // caster drops us
  r.run(120010, 120100);
  CHECK(r.client.lastResult() == NtripResult::Closed);
  CHECK_EQ(r.client.nextAttemptInMs(120100), 5000u - 90u);  // healthy stream: back to 5 s
  r.run(120100, 126000);
  CHECK_EQ(r.link.connects, 2);
  CHECK(r.client.state() == NtripState::Streaming);
  // now silence: after 30 s with no data it gives up and tries again
  r.run(126000, 157000);
  CHECK(r.client.lastResult() == NtripResult::Timeout);
  CHECK_EQ(r.link.connects, 2);
  r.run(157000, 165010);
  CHECK_EQ(r.link.connects, 2);  // that stream was short, so 10 s this time
  r.run(165020, 166000);
  CHECK_EQ(r.link.connects, 3);
}

TEST(client_settings_change_reconnects_politely) {
  Rig r;
  r.link.script.push_back({true, "ICY 200 OK\r\n", false});
  r.link.script.push_back({true, "ICY 200 OK\r\n", false});
  r.client.configure(caster(), 0);
  r.client.setNetworkUp(true, 0);
  r.run(0, 1000);  // tries at 1 s
  CHECK_EQ(r.link.connects, 1);
  Settings s = caster();
  s.mount = "Other";
  r.client.configure(s, 1000);
  CHECK(!r.link.open);
  r.run(1000, 5990);
  CHECK_EQ(r.link.connects, 1);  // at least 5 s between attempts
  r.run(6000, 6100);
  CHECK_EQ(r.link.connects, 2);
  CHECK(r.link.requests.back().rfind("GET /Other ", 0) == 0);
  r.client.configure(s, 7000);  // same settings: no reconnect
  r.run(7000, 8000);
  CHECK_EQ(r.link.connects, 2);
}

TEST(client_gga_upstream) {
  Rig r;
  r.link.script.push_back({true, "ICY 200 OK\r\n", false});
  r.client.configure(caster(1, true), 0);
  r.client.setNetworkUp(true, 0);
  r.run(0, 5000);
  CHECK_EQ(r.link.connects, 0);  // wants a position first
  r.gga = kGgaFixed;
  r.run(5000, 7000);
  CHECK_EQ(r.link.connects, 1);
  CHECK(r.link.written == ntripRequest(caster(1, true), "") + kGgaFixed);
  for (uint32_t t = 7000; t <= 40000; t += 10) {
    if (t % 1000 == 0) r.link.incoming += frames(1);
    r.client.loop(t);
  }
  size_t count = 0, at = 0;
  while ((at = r.link.written.find("$GNGGA", at)) != std::string::npos) {
    count++;
    at++;
  }
  CHECK_EQ(count, 4u);  // at connect, then every 10 s
}

TEST(client_gga_upstream_v2) {
  Rig r;
  r.gga = kGgaFixed;
  r.link.script.push_back({true, "HTTP/1.1 200 OK\r\nNtrip-Version: Ntrip/2.0\r\n\r\n", false});
  r.client.configure(caster(2, true), 0);
  r.client.setNetworkUp(true, 0);
  for (uint32_t t = 0; t <= 40000; t += 10) {
    if (t % 1000 == 0) r.link.incoming += frames(1);
    r.client.loop(t);
  }
  CHECK(r.client.state() == NtripState::Streaming);
  CHECK_EQ(r.link.connects, 1);
  // The first position goes in the request header, then one line every 10 s.
  CHECK(r.link.requests.size() == 1 && r.link.requests[0].find("Ntrip-GGA: $GNGGA") != std::string::npos);
  std::string after = r.link.written.substr(r.link.requests[0].size());
  size_t count = 0, at = 0;
  while ((at = after.find("$GNGGA", at)) != std::string::npos) {
    count++;
    at++;
  }
  CHECK(count >= 3u && count <= 4u);
}

TEST(client_wifi_drop_closes) {
  Rig r;
  r.link.script.push_back({true, "ICY 200 OK\r\n", false});
  r.link.script.push_back({true, "ICY 200 OK\r\n", false});
  r.client.configure(caster(), 0);
  r.client.setNetworkUp(true, 0);
  r.run(0, 1000);
  r.client.setNetworkUp(false, 1000);
  CHECK(!r.link.open);
  CHECK(r.client.state() == NtripState::Waiting);
  r.run(1000, 60000);
  CHECK_EQ(r.link.connects, 1);
  r.client.setNetworkUp(true, 60000);
  r.run(60000, 61500);
  CHECK_EQ(r.link.connects, 2);
}

TEST(core_receiver_to_phone_and_status) {
  RoverCore core;
  std::string epoch = kGgaFixed + kRmc + kGst;
  for (size_t i = 0; i < epoch.size(); i += 13) {
    core.onUart(reinterpret_cast<const uint8_t*>(epoch.data() + i), std::min<size_t>(13, epoch.size() - i), 100);
  }
  CHECK_EQ(core.sentences(), 3u);
  CHECK_EQ(core.outbox().pending(), epoch.size());
  StatusRecord s;
  core.fillStatus(s, 200);
  CHECK_EQ(s.fix, 4);
  CHECK_EQ(s.sats, 28);
  CHECK_EQ(s.corrAgeTenths, 12);
  CHECK(s.flags & kFlagUartAlive);
  CHECK(!(s.flags & kFlagRtcmRecent));
  std::string gga;
  CHECK(core.latestGga(gga, 200) && gga == kGgaFixed);
  CHECK(!core.latestGga(gga, 6000));  // stale
  core.fillStatus(s, 6000);
  CHECK_EQ(s.fix, 0);
  CHECK(!(s.flags & kFlagUartAlive));
}

TEST(core_wifi_corrections_win) {
  RoverCore core;
  auto f = rtcmFrame(1077, pattern(200, 1));
  CHECK(core.onRtcm(f.data(), f.size(), false, 0));  // Bluetooth alone: forwarded
  CHECK(core.onRtcm(f.data(), f.size(), true, 1000));
  CHECK(!core.onRtcm(f.data(), f.size(), false, 1500));  // Wi-Fi active: Bluetooth held back
  CHECK_EQ(core.bluetoothRtcmDropped(), static_cast<uint32_t>(f.size()));
  CHECK(core.onRtcm(f.data(), f.size(), false, 7000));  // Wi-Fi quiet for 6 s: Bluetooth again
  CHECK_EQ(core.rtcm().frames(), 3u);
  StatusRecord s;
  core.fillStatus(s, 7100);
  CHECK(s.flags & kFlagRtcmRecent);
  CHECK(!(s.flags & kFlagRtcmFromWifi));
  CHECK_EQ(s.rtcmBytes, static_cast<uint32_t>(3 * f.size()));
}

TEST(client_wifi_flapping_keeps_min_gap) {
  // Codex P2: Wi-Fi down and up just after a try must not give a try 1 s later.
  Rig r;
  for (int i = 0; i < 20; i++) r.link.script.push_back({true, "", false});
  r.client.configure(caster(), 0);
  r.client.setNetworkUp(true, 0);
  r.run(0, 1000);
  CHECK_EQ(r.link.connects, 1);  // at 1000
  r.client.setNetworkUp(false, 1010);
  r.client.setNetworkUp(true, 1020);
  r.run(1020, 5990);
  CHECK_EQ(r.link.connects, 1);
  r.run(6000, 6100);
  CHECK_EQ(r.link.connects, 2);
  // Flapping every 100 ms for a minute: never two tries within 5 s.
  uint32_t last = 6000;
  int before = r.link.connects;
  for (uint32_t t = 6100; t < 66100; t += 10) {
    if (t % 100 == 0) r.client.setNetworkUp((t / 100) % 2 == 0, t);
    int c = r.link.connects;
    r.client.loop(t);
    if (r.link.connects != c) {
      CHECK(t - last >= 5000);
      last = t;
    }
  }
  CHECK(r.link.connects - before <= 12);
}
