// HTTP parsing, WebSocket framing, the setup page and the web server over real sockets.
#include <chrono>
#include <cstring>
#include <functional>

#include "helpers.h"
#include "net.h"
#include "settings.h"
#include "setup_page.h"
#include "test.h"
#include "web_server.h"
#include "websocket.h"

using namespace pm;

namespace {
const std::string kEmail = "someone@example.com";
const std::string kWifiPass = "hotspot-secret-123";
const std::string kCasterPass = "caster-secret-456";

std::string hex(const uint8_t* d, size_t n) {
  static const char* k = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; i++) {
    s += k[d[i] >> 4];
    s += k[d[i] & 15];
  }
  return s;
}

std::string sha1Hex(const std::string& s) {
  uint8_t out[20];
  sha1(reinterpret_cast<const uint8_t*>(s.data()), s.size(), out);
  return hex(out, 20);
}

// A frame as a browser sends it: always masked.
std::string clientFrame(WsOp op, const std::string& payload, bool fin = true) {
  std::string f;
  f += static_cast<char>((fin ? 0x80 : 0) | static_cast<uint8_t>(op));
  size_t n = payload.size();
  if (n < 126) {
    f += static_cast<char>(0x80 | n);
  } else if (n < 65536) {
    f += static_cast<char>(0x80 | 126);
    f += static_cast<char>(n >> 8);
    f += static_cast<char>(n & 0xFF);
  } else {
    f += static_cast<char>(0x80 | 127);
    for (int i = 7; i >= 0; i--) f += static_cast<char>((n >> (8 * i)) & 0xFF);
  }
  const uint8_t mask[4] = {0x12, 0x34, 0x56, 0x78};
  f.append(reinterpret_cast<const char*>(mask), 4);
  for (size_t i = 0; i < n; i++) f += static_cast<char>(payload[i] ^ mask[i % 4]);
  return f;
}

bool feedAll(WsReader& r, const std::string& bytes, size_t step, std::vector<WsReader::Message>& out) {
  for (size_t i = 0; i < bytes.size(); i += step) {
    size_t n = std::min(step, bytes.size() - i);
    if (!r.feed(reinterpret_cast<const uint8_t*>(bytes.data() + i), n, out)) return false;
  }
  return true;
}

bool hasText(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

bool anyHas(const std::vector<std::string>& v, const std::string& needle) {
  for (auto& s : v) {
    if (hasText(s, needle)) return true;
  }
  return false;
}

Settings fullSettings() {
  Settings s;
  s.ssid = "Chris phone";
  s.wifiPass = kWifiPass;
  s.host = "rtk2go.com";
  s.port = 2101;
  s.mount = "Dclt";
  s.user = kEmail;
  s.casterPass = kCasterPass;
  return s;
}
}  // namespace

// ---- SHA-1, handshake, request parsing ------------------------------------

TEST(web_sha1_vectors) {
  CHECK_STR(sha1Hex(""), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  CHECK_STR(sha1Hex("abc"), "a9993e364706816aba3e25717850c26c9cd0d89d");
  CHECK_STR(sha1Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
            "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
  CHECK_STR(sha1Hex(std::string(1000, 'a')), "291e9a6c66994949b57ba5e650361e98fc36b1ba");
}

TEST(web_accept_key_rfc6455_example) {
  CHECK_STR(wsAcceptKey("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

TEST(web_parse_request_head) {
  HttpRequest r;
  CHECK(parseRequestHead("GET /rover?x=1 HTTP/1.1\r\nHost: rover.local\r\nUpgrade: WebSocket\r\n"
                         "Connection: keep-alive, Upgrade\r\nSec-WebSocket-Key: abc\r\n", r));
  CHECK_STR(r.method, "GET");
  CHECK_STR(r.path, "/rover");
  CHECK_STR(r.query, "x=1");
  CHECK_STR(r.headers["host"], "rover.local");
  CHECK(r.isWebSocket());

  HttpRequest plain;
  CHECK(parseRequestHead("GET / HTTP/1.0\r\nHost: x", plain));
  CHECK(!plain.isWebSocket());

  HttpRequest bad;
  CHECK(!parseRequestHead("GET /../secret HTTP/1.1", bad));
  CHECK(!parseRequestHead("GET / HTTP/2.0", bad));
  CHECK(!parseRequestHead("GET nopath HTTP/1.1", bad));
  CHECK(!parseRequestHead("", bad));
  CHECK(!parseRequestHead("GARBAGE", bad));
}

TEST(web_parse_form_and_escape) {
  auto f = parseForm("ssid=Chris%27s+phone&pass=a%26b%3Dc&empty=&flag");
  CHECK_STR(f["ssid"], "Chris's phone");
  CHECK_STR(f["pass"], "a&b=c");
  CHECK_STR(f["empty"], "");
  CHECK(f.count("flag") == 1);
  CHECK_STR(htmlEscape("<b a=\"x\">'&'</b>"), "&lt;b a=&quot;x&quot;&gt;&#39;&amp;&#39;&lt;/b&gt;");
}

// ---- WebSocket frames -----------------------------------------------------

TEST(web_server_frames_use_the_right_length_form) {
  CHECK_EQ(wsFrame(WsOp::Text, std::string(125, 'a')).size(), size_t(2 + 125));
  std::string mid = wsFrame(WsOp::Binary, std::string(126, 'a'));
  CHECK_EQ(mid.size(), size_t(4 + 126));
  CHECK_EQ(static_cast<uint8_t>(mid[0]), uint8_t(0x82));
  CHECK_EQ(static_cast<uint8_t>(mid[1]), uint8_t(126));
  std::string big = wsFrame(WsOp::Binary, std::string(70000, 'a'));
  CHECK_EQ(big.size(), size_t(10 + 70000));
  CHECK_EQ(static_cast<uint8_t>(big[1]), uint8_t(127));
}

TEST(web_reader_joins_fragments_byte_by_byte) {
  WsReader r;
  std::vector<WsReader::Message> out;
  std::string bytes = clientFrame(WsOp::Text, "hello") +
                      clientFrame(WsOp::Binary, "ab", false) +
                      clientFrame(WsOp::Ping, "p") +  // control frames may come between fragments
                      clientFrame(WsOp::Continuation, "cd", false) +
                      clientFrame(WsOp::Continuation, "e", true) +
                      clientFrame(WsOp::Binary, std::string(300, 'x'));
  CHECK(feedAll(r, bytes, 1, out));
  CHECK_EQ(out.size(), size_t(4));
  if (out.size() == 4) {
    CHECK(out[0].op == WsOp::Text);
    CHECK_STR(out[0].data, "hello");
    CHECK(out[1].op == WsOp::Ping);
    CHECK(out[2].op == WsOp::Binary);
    CHECK_STR(out[2].data, "abcde");
    CHECK_EQ(out[3].data.size(), size_t(300));
  }
}

TEST(web_reader_refuses_bad_frames) {
  {
    WsReader r;
    std::vector<WsReader::Message> out;
    std::string unmasked = wsFrame(WsOp::Text, "hi");  // a server frame: not masked
    CHECK(!feedAll(r, unmasked, 64, out));
  }
  {
    WsReader r;
    std::vector<WsReader::Message> out;
    CHECK(!feedAll(r, clientFrame(WsOp::Binary, std::string(WsReader::kMaxMessage + 1, 'x')), 4096, out));
  }
  {
    WsReader r;
    std::vector<WsReader::Message> out;
    CHECK(!feedAll(r, clientFrame(WsOp::Ping, std::string(126, 'x')), 64, out));  // control > 125
  }
  {
    WsReader r;
    std::vector<WsReader::Message> out;
    CHECK(!feedAll(r, clientFrame(WsOp::Continuation, "x"), 64, out));  // nothing to continue
  }
  {
    WsReader r;
    std::vector<WsReader::Message> out;
    CHECK(!feedAll(r, clientFrame(static_cast<WsOp>(3), "x"), 64, out));  // reserved opcode
  }
}

// ---- Setup form and page --------------------------------------------------

TEST(setup_form_keeps_saved_secrets_when_left_empty) {
  Settings saved = fullSettings();
  auto r = applySetupForm(saved, {{"ssid", "Chris phone"}, {"host", "rtk2go.com"}, {"port", "2101"},
                                  {"mount", "Other"}, {"pass", ""}, {"user", ""}, {"ntrippass", ""}});
  CHECK(r.ok);
  CHECK_STR(r.settings.mount, "Other");
  CHECK_STR(r.settings.wifiPass, kWifiPass);
  CHECK_STR(r.settings.user, kEmail);
  CHECK_STR(r.settings.casterPass, kCasterPass);
}

TEST(setup_form_new_caster_needs_login_again) {
  Settings saved = fullSettings();
  auto r = applySetupForm(saved, {{"host", "caster.example.com"}});
  CHECK(r.ok);
  CHECK_STR(r.settings.host, "caster.example.com");
  CHECK_STR(r.settings.user, "");
  CHECK_STR(r.settings.casterPass, "none");
  CHECK(anyHas(r.messages, "user cleared"));
  CHECK(!anyHas(r.messages, kEmail));

  auto keep = applySetupForm(saved, {{"host", "caster.example.com"}, {"user", "other@example.com"}});
  CHECK(keep.ok);
  CHECK_STR(keep.settings.user, "other@example.com");
}

TEST(setup_form_new_hotspot_needs_password_again) {
  Settings saved = fullSettings();
  auto r = applySetupForm(saved, {{"ssid", "Ian phone"}});
  CHECK(r.ok);
  CHECK_STR(r.settings.wifiPass, "");
  CHECK_STR(r.settings.user, "");  // the login would cross a new network in plain text
  CHECK(anyHas(r.messages, "pass cleared"));
  CHECK(anyHas(r.messages, "user cleared"));

  auto open = applySetupForm(saved, {{"ssid", "Open net"}, {"open", "1"}, {"pass", "ignored-pass"}});
  CHECK(open.ok);
  CHECK_STR(open.settings.wifiPass, "");
  CHECK(!anyHas(open.messages, "pass cleared"));
}

TEST(setup_form_errors_change_nothing_and_hide_values) {
  Settings saved = fullSettings();
  auto r = applySetupForm(saved, {{"mount", "Good"}, {"port", "99999"}, {"pass", "short"}});
  CHECK(!r.ok);
  CHECK(r.messages.size() >= 2);
  CHECK(!anyHas(r.messages, "99999"));
  CHECK(!anyHas(r.messages, "short"));
}

TEST(setup_form_ntrip_version_and_gga_box) {
  Settings saved = fullSettings();
  saved.sendGga = true;
  auto off = applySetupForm(saved, {{"ntrip", "2"}});  // box unticked: not in the form
  CHECK(off.ok);
  CHECK_EQ(off.settings.ntripVersion, uint8_t(2));
  CHECK(!off.settings.sendGga);
  auto keep = applySetupForm(saved, {{"mount", "X"}});  // not the full form: gga untouched
  CHECK(keep.ok && keep.settings.sendGga);
}

TEST(setup_page_never_shows_secrets_and_escapes_names) {
  Settings s = fullSettings();
  s.ssid = "<script>alert(1)</script>";
  std::string page = setupPageHtml(s, {"note <b>"}, true);
  CHECK(!hasText(page, kWifiPass));
  CHECK(!hasText(page, kEmail));
  CHECK(!hasText(page, kCasterPass));
  CHECK(!hasText(page, "<script>alert"));
  CHECK(hasText(page, "&lt;script&gt;alert(1)"));
  CHECK(hasText(page, "note &lt;b&gt;"));
  CHECK(hasText(page, "Dclt"));
}

TEST(setup_status_json_is_escaped) {
  WebStatus st;
  st.wifi = WifiState::Connected;
  st.ssid = "a\"b\\c\n";
  st.ip = "192.168.43.20";
  st.hostname = "rover.local";
  st.ntrip = NtripState::Streaming;
  st.ntripResult = NtripResult::Ok;
  st.fix = 4;
  st.sats = 21;
  st.rtcmBytes = 1234;
  std::string j = statusJson(st);
  CHECK(hasText(j, "\"ssid\":\"a\\\"b\\\\c\\u000a\""));
  CHECK(hasText(j, "\"ip\":\"192.168.43.20\""));
  CHECK(hasText(j, "\"wifi\":\"connected\""));
  CHECK(hasText(j, "\"ntrip\":\"streaming\""));
  CHECK(hasText(j, "\"fix\":4"));
  CHECK(hasText(j, "\"rtcm_bytes\":1234"));
}

// ---- The server over real sockets -----------------------------------------

namespace {
uint32_t nowMs() {
  using namespace std::chrono;
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// Runs the server and reads from the client until done() or 2 s pass.
bool pump(WebServer& srv, net::Sock c, std::string& got, const std::function<bool()>& done) {
  uint32_t start = nowMs();
  uint8_t buf[4096];
  while (nowMs() - start < 2000) {
    srv.loop(nowMs());
    for (;;) {
      int n = net::recvSome(c, buf, sizeof(buf));
      if (n <= 0) break;
      got.append(reinterpret_cast<char*>(buf), static_cast<size_t>(n));
    }
    if (done()) return true;
  }
  return false;
}

void sendStr(net::Sock c, const std::string& s) {
  size_t off = 0;
  uint32_t start = nowMs();
  while (off < s.size() && nowMs() - start < 2000) {
    int n = net::sendSome(c, reinterpret_cast<const uint8_t*>(s.data() + off), s.size() - off);
    if (n < 0) return;
    off += static_cast<size_t>(n);
  }
}

const uint8_t kPage[] = {'h', 'i'};
const WebAsset kAsset = {"/index.html", "text/html", kPage, sizeof(kPage), true};
}  // namespace

TEST(web_server_end_to_end) {
  CHECK(net::startup());
  std::string rtcmIn;
  std::map<std::string, std::string> posted;
  WebServer::Hooks h;
  h.asset = [](const std::string& p) -> const WebAsset* { return p == "/index.html" ? &kAsset : nullptr; };
  h.rtcm = [&](const uint8_t* d, size_t n) { rtcmIn.append(reinterpret_cast<const char*>(d), n); };
  h.setupPage = [] { return std::string("<form>setup</form>"); };
  h.setupPost = [&](const std::map<std::string, std::string>& f) {
    posted = f;
    return std::string("saved");
  };
  h.statusJson = [] { return std::string("{\"wifi\":\"connected\"}"); };
  WebServer srv(h);
  CHECK(srv.begin(0));
  CHECK(srv.port() != 0);

  // The page, gzipped.
  {
    net::Sock c = net::connectLocal(srv.port());
    CHECK(c != net::kNone);
    sendStr(c, "GET / HTTP/1.1\r\nHost: x\r\n\r\n");
    std::string got;
    CHECK(pump(srv, c, got, [&] { return hasText(got, "\r\n\r\nhi"); }));
    CHECK(hasText(got, "HTTP/1.1 200 OK"));
    CHECK(hasText(got, "Content-Encoding: gzip"));
    net::closeSock(c);
  }
  // Not found, and not allowed.
  {
    net::Sock c = net::connectLocal(srv.port());
    sendStr(c, "GET /nothing HTTP/1.1\r\n\r\n");
    std::string got;
    CHECK(pump(srv, c, got, [&] { return hasText(got, "\r\n\r\n"); }));
    CHECK(hasText(got, "404"));
    net::closeSock(c);
    c = net::connectLocal(srv.port());
    sendStr(c, "DELETE / HTTP/1.1\r\n\r\n");
    got.clear();
    CHECK(pump(srv, c, got, [&] { return hasText(got, "\r\n\r\n"); }));
    CHECK(hasText(got, "405"));
    net::closeSock(c);
  }
  // The setup form post, sent in two pieces.
  {
    net::Sock c = net::connectLocal(srv.port());
    std::string body = "ssid=Chris+phone&mount=Dclt";
    sendStr(c, "POST /setup HTTP/1.1\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: " +
                   std::to_string(body.size()) + "\r\n\r\nssid=Chris");
    std::string got;
    pump(srv, c, got, [] { return false; });
    sendStr(c, body.substr(10));
    CHECK(pump(srv, c, got, [&] { return hasText(got, "saved"); }));
    CHECK_STR(posted["ssid"], "Chris phone");
    CHECK_STR(posted["mount"], "Dclt");
    net::closeSock(c);
  }
  // status.json
  {
    net::Sock c = net::connectLocal(srv.port());
    sendStr(c, "GET /status.json HTTP/1.1\r\n\r\n");
    std::string got;
    CHECK(pump(srv, c, got, [&] { return hasText(got, "connected"); }));
    CHECK(hasText(got, "application/json"));
    net::closeSock(c);
  }
  // /corrections: opens, then a normal close with the reason.
  {
    net::Sock c = net::connectLocal(srv.port());
    sendStr(c, "GET /corrections HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n");
    std::string got;
    CHECK(pump(srv, c, got, [&] { return hasText(got, WebServer::kCorrectionsCloseReason); }));
    CHECK(hasText(got, "101 Switching Protocols"));
    size_t at = got.find("\r\n\r\n") + 4;
    CHECK(at + 4 <= got.size());
    if (at + 4 <= got.size()) {
      CHECK_EQ(static_cast<uint8_t>(got[at]), uint8_t(0x88));  // close frame
      CHECK_EQ(static_cast<uint8_t>(got[at + 2]), uint8_t(0x03));
      CHECK_EQ(static_cast<uint8_t>(got[at + 3]), uint8_t(0xE8));  // 1000
    }
    net::closeSock(c);
  }
  // /rover: NMEA and Status out, RTCM in, ping answered.
  {
    net::Sock c = net::connectLocal(srv.port());
    sendStr(c, "GET /rover HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n");
    std::string got;
    CHECK(pump(srv, c, got, [&] { return hasText(got, "\r\n\r\n"); }));
    CHECK(hasText(got, "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));
    CHECK_EQ(srv.roverClients(), size_t(1));
    got.clear();
    std::string gga = nmeaLine("GNGGA,120000.00,5130.0,N,00010.0,W,4,20,0.6,50.0,M,47.0,M,1.0,0000");
    srv.sendText(gga);
    const uint8_t status[3] = {2, 1, 4};
    srv.sendBinary(status, 3);
    CHECK(pump(srv, c, got, [&] { return got.size() >= 2 + gga.size() + 2 + 3; }));
    CHECK(got == wsFrame(WsOp::Text, gga) + wsFrame(WsOp::Binary, status, 3));

    auto rtcm = rtcmFrame(1005, pattern(19, 3));
    std::string rtcmStr(rtcm.begin(), rtcm.end());
    sendStr(c, clientFrame(WsOp::Binary, rtcmStr) + clientFrame(WsOp::Ping, "hb"));
    got.clear();
    CHECK(pump(srv, c, got, [&] { return rtcmIn == rtcmStr && got == wsFrame(WsOp::Pong, "hb"); }));

    // An unmasked frame is a protocol error: the server closes with 1002.
    sendStr(c, wsFrame(WsOp::Binary, "bad"));
    got.clear();
    CHECK(pump(srv, c, got, [&] { return got.size() >= 4; }));
    CHECK_EQ(static_cast<uint8_t>(got[0]), uint8_t(0x88));
    CHECK_EQ(static_cast<uint8_t>(got[3]), uint8_t(0xEA));
    net::closeSock(c);
    pump(srv, net::kNone, got, [&] { return srv.roverClients() == 0; });
    CHECK_EQ(srv.roverClients(), size_t(0));
  }
  srv.stop();
}

TEST(web_server_refuses_other_sites_and_bad_requests) {
  CHECK(net::startup());
  int posts = 0;
  std::string rtcmIn;
  WebServer::Hooks h;
  h.asset = [](const std::string& p) -> const WebAsset* { return p == "/index.html" ? &kAsset : nullptr; };
  h.setupPost = [&](const std::map<std::string, std::string>&) {
    posts++;
    return std::string("saved");
  };
  h.rtcm = [&](const uint8_t* d, size_t n) { rtcmIn.append(reinterpret_cast<const char*>(d), n); };
  WebServer srv(h);
  CHECK(srv.begin(0));
  auto ask = [&](const std::string& req, const std::string& until) {
    net::Sock c = net::connectLocal(srv.port());
    sendStr(c, req);
    std::string got;
    pump(srv, c, got, [&] { return hasText(got, until); });
    net::closeSock(c);
    return got;
  };
  const std::string form = "ssid=x";
  const std::string post = "POST /setup HTTP/1.1\r\nHost: rover.local\r\nContent-Length: 6\r\n";
  // Another site's page posting the form, or opening the WebSocket: refused.
  CHECK(hasText(ask(post + "Origin: http://evil.example\r\n\r\n" + form, "\r\n\r\n"), "403"));
  CHECK(hasText(ask(post + "Origin: null\r\n\r\n" + form, "\r\n\r\n"), "403"));
  CHECK(hasText(ask("GET /rover HTTP/1.1\r\nHost: rover.local\r\nOrigin: http://evil.example\r\n"
                    "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: a\r\n\r\n", "\r\n\r\n"),
                "403"));
  CHECK_EQ(posts, 0);
  // The rover's own page: fine, whatever the case of the name.
  CHECK(hasText(ask(post + "Origin: http://Rover.local\r\n\r\n" + form, "saved"), "200 OK"));
  CHECK_EQ(posts, 1);
  // Bad Content-Length, and a head that is too big even though it is complete.
  CHECK(hasText(ask("POST /setup HTTP/1.1\r\nContent-Length: -1\r\n\r\n", "\r\n\r\n"), "400"));
  CHECK(hasText(ask("POST /setup HTTP/1.1\r\nContent-Length: 6x\r\n\r\n", "\r\n\r\n"), "400"));
  CHECK(hasText(ask("GET / HTTP/1.1\r\nCookie: " + std::string(5000, 'c') + "\r\n\r\n", "\r\n\r\n"), "431"));
  CHECK_EQ(posts, 1);

  // A request followed at once by the client's end of the connection still gets its answer.
  {
    net::Sock c = net::connectLocal(srv.port());
    sendStr(c, "GET / HTTP/1.0\r\n\r\n");
    net::shutdownSend(c);
    std::string got;
    CHECK(pump(srv, c, got, [&] { return hasText(got, "\r\n\r\nhi"); }));
    CHECK(hasText(got, "Content-Length: 2\r\n"));
    net::closeSock(c);
  }
  // A frame sent in the same packet as the upgrade is not lost.
  {
    net::Sock c = net::connectLocal(srv.port());
    sendStr(c, "GET /rover HTTP/1.1\r\nHost: rover.local\r\nOrigin: http://rover.local\r\nUpgrade: websocket\r\n"
               "Connection: Upgrade\r\nSec-WebSocket-Key: a\r\n\r\n" + clientFrame(WsOp::Binary, "rtcm!"));
    std::string got;
    CHECK(pump(srv, c, got, [&] { return rtcmIn == "rtcm!"; }));
    net::closeSock(c);
  }
  srv.stop();
}

TEST(web_server_redirects_unknown_pages_while_setting_up) {
  CHECK(net::startup());
  bool settingUp = true;
  WebServer::Hooks h;
  h.notFoundRedirect = [&] { return settingUp ? std::string("http://192.168.4.1/setup") : std::string(); };
  WebServer srv(h);
  CHECK(srv.begin(0));
  for (int round = 0; round < 2; round++) {
    net::Sock c = net::connectLocal(srv.port());
    sendStr(c, "GET /generate_204 HTTP/1.1\r\nHost: connectivitycheck.gstatic.com\r\n\r\n");
    std::string got;
    CHECK(pump(srv, c, got, [&] { return hasText(got, "\r\n\r\n"); }));
    if (round == 0) {
      CHECK(hasText(got, "HTTP/1.1 302 Found"));
      CHECK(hasText(got, "Location: http://192.168.4.1/setup\r\n"));
    } else {
      CHECK(hasText(got, "HTTP/1.1 404"));
    }
    net::closeSock(c);
    settingUp = false;
  }
  srv.stop();
}

TEST(web_server_drops_a_client_that_pings_but_never_reads) {
  CHECK(net::startup());
  WebServer srv(WebServer::Hooks{});
  CHECK(srv.begin(0));
  net::Sock c = net::connectLocal(srv.port());
  sendStr(c, "GET /rover HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: a\r\n\r\n");
  std::string got;
  pump(srv, c, got, [&] { return srv.roverClients() == 1; });
  std::string ping = clientFrame(WsOp::Ping, std::string(125, 'p'));
  std::string burst;
  for (int i = 0; i < 40; i++) burst += ping;
  uint32_t start = nowMs();
  while (srv.droppedSlowClients() == 0 && nowMs() - start < 5000) {
    net::sendSome(c, reinterpret_cast<const uint8_t*>(burst.data()), burst.size());
    srv.loop(nowMs());
  }
  CHECK_EQ(srv.droppedSlowClients(), uint32_t(1));
  CHECK_EQ(srv.roverClients(), size_t(0));
  net::closeSock(c);
  srv.stop();
}

TEST(web_server_drops_a_client_that_never_reads) {
  CHECK(net::startup());
  WebServer srv(WebServer::Hooks{});
  CHECK(srv.begin(0));
  net::Sock c = net::connectLocal(srv.port());
  sendStr(c, "GET /rover HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: a\r\n\r\n");
  std::string got;
  pump(srv, c, got, [&] { return srv.roverClients() == 1; });
  CHECK_EQ(srv.roverClients(), size_t(1));
  // Fill the socket buffers and the queue without reading.
  std::string line(1000, 'x');
  uint32_t start = nowMs();
  while (srv.droppedSlowClients() == 0 && nowMs() - start < 5000) {
    srv.sendText(line);
    srv.loop(nowMs());
  }
  CHECK_EQ(srv.droppedSlowClients(), uint32_t(1));
  CHECK_EQ(srv.roverClients(), size_t(0));
  net::closeSock(c);
  srv.stop();
}
