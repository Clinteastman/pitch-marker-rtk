// The rover firmware's core running on a PC, for the integration run.
//
//   receiver UART  -> TCP to `python -m pmsim receiver` (a fake LG290P)
//   Wi-Fi NTRIP    -> real TCP to a caster (`python -m pmsim caster`, or RTK2go)
//   Bluetooth      -> a fake phone in this process that joins notifications of
//                     MTU - 3 bytes back into sentences and checks every one
//   Settings       -> fed through the real Settings line parser in 20-byte writes
//   Wi-Fi page     -> with --http PORT, the real web server serves the phone page,
//                     /rover (NMEA and Status out, RTCM in) and /setup, as the ESP32 does
//
// The user name can come from an environment variable (--user-env) so it never
// sits on the command line. Nothing secret is ever printed.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define CLOSESOCK closesocket
#define BADSOCK INVALID_SOCKET
static bool wouldBlock() { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
static void setNonBlocking(sock_t s, bool on) { u_long m = on ? 1 : 0; ioctlsocket(s, FIONBIO, &m); }
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define CLOSESOCK ::close
#define BADSOCK (-1)
static bool wouldBlock() { return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS; }
static void setNonBlocking(sock_t s, bool on) {
  int f = fcntl(s, F_GETFL, 0);
  fcntl(s, F_SETFL, on ? (f | O_NONBLOCK) : (f & ~O_NONBLOCK));
}
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "chunker.h"
#include "nmea.h"
#include "ntrip.h"
#include "rover_core.h"
#include "settings.h"
#include "setup_page.h"
#include "status.h"
#include "web_assets.h"  // generated from sim/web by tools/embed_web.py
#include "web_server.h"

using namespace pm;

namespace {

uint32_t millisNow() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - start).count());
}

sock_t openTcp(const char* host, uint16_t port, uint32_t timeoutMs) {
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  if (getaddrinfo(host, std::to_string(port).c_str(), &hints, &res) != 0 || !res) return BADSOCK;
  sock_t s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
  if (s == BADSOCK) {
    freeaddrinfo(res);
    return BADSOCK;
  }
  setNonBlocking(s, true);
  int rc = ::connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen));
  freeaddrinfo(res);
  if (rc != 0 && !wouldBlock()) {
    CLOSESOCK(s);
    return BADSOCK;
  }
  if (rc != 0) {
    fd_set w, e;
    FD_ZERO(&w);
    FD_ZERO(&e);
    FD_SET(s, &w);
    FD_SET(s, &e);
    timeval tv{static_cast<long>(timeoutMs / 1000), static_cast<long>((timeoutMs % 1000) * 1000)};
    if (select(static_cast<int>(s + 1), nullptr, &w, &e, &tv) <= 0 || FD_ISSET(s, &e)) {
      CLOSESOCK(s);
      return BADSOCK;
    }
    int err = 0;
    socklen_t len = sizeof(err);
    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len);
    if (err) {
      CLOSESOCK(s);
      return BADSOCK;
    }
  }
  int one = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
  return s;
}

// >0 bytes, 0 nothing waiting, -1 closed.
int readSome(sock_t s, uint8_t* buf, size_t max) {
  int n = recv(s, reinterpret_cast<char*>(buf), static_cast<int>(max), 0);
  if (n > 0) return n;
  if (n < 0 && wouldBlock()) return 0;
  return -1;
}

bool writeAll(sock_t s, const uint8_t* d, size_t len) {
  while (len) {
    int n = send(s, reinterpret_cast<const char*>(d), static_cast<int>(len), 0);
    if (n > 0) {
      d += n;
      len -= static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && wouldBlock()) {
      fd_set w;
      FD_ZERO(&w);
      FD_SET(s, &w);
      timeval tv{1, 0};
      select(static_cast<int>(s + 1), nullptr, &w, nullptr, &tv);
      continue;
    }
    return false;
  }
  return true;
}

class SocketLink : public TcpLink {
 public:
  bool connect(const char* host, uint16_t port, uint32_t timeoutMs) override {
    close();
    s_ = openTcp(host, port, timeoutMs);
    return s_ != BADSOCK;
  }
  int read(uint8_t* buf, size_t max) override { return s_ == BADSOCK ? -1 : readSome(s_, buf, max); }
  bool write(const uint8_t* d, size_t n) override { return s_ != BADSOCK && writeAll(s_, d, n); }
  void close() override {
    if (s_ != BADSOCK) CLOSESOCK(s_);
    s_ = BADSOCK;
  }
  ~SocketLink() override { close(); }

 private:
  sock_t s_ = BADSOCK;
};

// The phone end of the Position characteristic: joins notifications, splits on
// '\n', checks each sentence.
struct FakePhone {
  std::string buf;
  uint32_t notifications = 0, lines = 0, badLines = 0, ggas = 0;
  size_t biggest = 0;
  GgaInfo lastGga;
  void notify(const uint8_t* d, size_t n) {
    notifications++;
    if (n > biggest) biggest = n;
    buf.append(reinterpret_cast<const char*>(d), n);
    size_t eol;
    while ((eol = buf.find('\n')) != std::string::npos) {
      std::string line = buf.substr(0, eol + 1);
      buf.erase(0, eol + 1);
      lines++;
      if (!nmeaChecksumOk(line.data(), line.size())) {
        badLines++;
        continue;
      }
      GgaInfo g;
      if (parseGga(line.data(), line.size(), g)) {
        ggas++;
        lastGga = g;
      }
    }
  }
};

const char* wifiName(WifiState w) {
  switch (w) {
    case WifiState::Connected: return "up";
    case WifiState::Connecting: return "connecting";
    default: return "not set";
  }
}

const char* ntripName(NtripState s) {
  switch (s) {
    case NtripState::Waiting: return "waiting";
    case NtripState::Connecting: return "connecting";
    case NtripState::Streaming: return "streaming";
    default: return "not set";
  }
}

bool splitHostPort(const std::string& v, std::string& host, uint16_t& port) {
  size_t c = v.rfind(':');
  if (c == std::string::npos) return false;
  host = v.substr(0, c);
  port = static_cast<uint16_t>(atoi(v.c_str() + c + 1));
  return !host.empty() && port;
}

void usage() {
  std::puts(
      "pmrover_host: the rover firmware core on a PC.\n"
      "  --receiver HOST:PORT   fake LG290P from `python -m pmsim receiver` (default 127.0.0.1:5600)\n"
      "  --set KEY=VALUE        a settings line, as the phone would write it (repeat)\n"
      "  --user-env NAME        take the caster user from this environment variable\n"
      "  --seconds N            how long to run (default 60)\n"
      "  --mtu N                negotiated Bluetooth MTU for the fake phone (default 185)\n"
      "  --wifi-down A-B        pretend Wi-Fi is down from A to B seconds (repeatable)\n"
      "  --summary-every N      seconds between progress lines (default 5)\n"
      "  --http PORT            serve the phone page, /rover and /setup on this port");
}

struct Window {
  double from, to;
};

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
  setvbuf(stdout, nullptr, _IONBF, 0);
  std::string recvHost = "127.0.0.1";
  uint16_t recvPort = 5600;
  std::vector<std::string> setLines;
  std::string userEnv;
  double seconds = 60, summaryEvery = 5;
  uint16_t mtu = 185;
  std::vector<Window> wifiDown;
  uint16_t httpPort = 0;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        usage();
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--receiver") {
      if (!splitHostPort(next(), recvHost, recvPort)) return 2;
    } else if (a == "--set") {
      setLines.push_back(next());
    } else if (a == "--user-env") {
      userEnv = next();
    } else if (a == "--seconds") {
      seconds = atof(next().c_str());
    } else if (a == "--mtu") {
      mtu = static_cast<uint16_t>(atoi(next().c_str()));
    } else if (a == "--summary-every") {
      summaryEvery = atof(next().c_str());
    } else if (a == "--http") {
      httpPort = static_cast<uint16_t>(atoi(next().c_str()));
    } else if (a == "--wifi-down") {
      std::string v = next();
      size_t d = v.find('-');
      if (d == std::string::npos) return 2;
      wifiDown.push_back({atof(v.substr(0, d).c_str()), atof(v.substr(d + 1).c_str())});
    } else {
      usage();
      return a == "--help" || a == "-h" ? 0 : 2;
    }
  }

  // Settings go through the same parser as Bluetooth writes, in 20-byte pieces.
  std::string script;
  for (auto& l : setLines) script += l + "\n";
  if (!userEnv.empty()) {
    const char* u = std::getenv(userEnv.c_str());
    if (!u || !*u) {
      std::printf("environment variable %s is not set\n", userEnv.c_str());
      return 2;
    }
    script += std::string("user=") + u + "\n";
  }
  script += "apply\n";
  SettingsEditor editor;
  for (size_t i = 0; i < script.size(); i += 20) {
    editor.feed(reinterpret_cast<const uint8_t*>(script.data() + i), std::min<size_t>(20, script.size() - i));
  }
  for (auto& r : editor.takeReplies()) std::printf("settings: %s\n", r.c_str());
  Settings settings = editor.saved();
  std::printf("settings now:\n%s", describeSettings(settings).c_str());

  sock_t uart = openTcp(recvHost.c_str(), recvPort, 5000);
  if (uart == BADSOCK) {
    std::printf("could not reach the fake receiver at %s:%u (run `python -m pmsim receiver` first)\n",
                recvHost.c_str(), recvPort);
    return 3;
  }
  std::printf("receiver UART: connected to %s:%u\n", recvHost.c_str(), recvPort);

  RoverCore core;
  FakePhone phone;
  SocketLink link;
  uint32_t uartWriteFails = 0;
  uint32_t wifiRtcm = 0;
  NtripClient ntrip(
      link,
      [&](const uint8_t* d, size_t n) {
        uint32_t now = millisNow();
        wifiRtcm += static_cast<uint32_t>(n);
        if (core.onRtcm(d, n, true, now) && !writeAll(uart, d, n)) uartWriteFails++;
      },
      [&](std::string& out) { return core.latestGga(out, millisNow()); },
      [](const std::string& m) { std::printf("%s\n", m.c_str()); });
  uint32_t start = millisNow();
  ntrip.configure(settings, start);

  bool wifiUp = false;
  uint32_t lastStatus = start, lastSummary = start, lastWifiChange = start;
  uint32_t statusSent = 0;
  StatusRecord st;
  uint8_t packed[kStatusSize];
  uint8_t buf[4096];
  bool receiverClosed = false;

  // The phone page over Wi-Fi, exactly as the ESP32 serves it.
  uint32_t wsRtcm = 0, setupSaves = 0;
  size_t webClientsMax = 0;
  WebServer::Hooks hooks;
  hooks.asset = [](const std::string& path) -> const WebAsset* {
    for (size_t i = 0; i < pm_web::kAssetCount; i++) {
      if (path == pm_web::kAssets[i].path) return &pm_web::kAssets[i];
    }
    return nullptr;
  };
  hooks.rtcm = [&](const uint8_t* d, size_t n) {
    wsRtcm += static_cast<uint32_t>(n);
    if (core.onRtcm(d, n, false, millisNow()) && !writeAll(uart, d, n)) uartWriteFails++;
  };
  hooks.setupPage = [&] { return setupPageHtml(settings, {}, false); };
  hooks.setupPost = [&](const std::map<std::string, std::string>& form) {
    SetupResult r = applySetupForm(settings, form);
    if (r.ok) {
      settings = r.settings;
      setupSaves++;
      ntrip.configure(settings, millisNow());
      std::printf("[%6.1f s] setup page saved new settings\n", (millisNow() - start) / 1000.0);
    }
    return setupPageHtml(settings, r.messages, r.ok);
  };
  hooks.statusJson = [&] {
    WebStatus ws;
    ws.wifi = st.wifi;
    ws.ssid = settings.ssid;
    ws.ip = "127.0.0.1";
    ws.hostname = "localhost";
    ws.ntrip = st.ntrip;
    ws.ntripResult = st.ntripResult;
    ws.fix = st.fix;
    ws.sats = st.sats;
    ws.rtcmBytes = st.rtcmBytes;
    return statusJson(ws);
  };
  hooks.log = [](const std::string& m) { std::printf("%s\n", m.c_str()); };
  WebServer web(hooks);
  if (httpPort) {
    if (!web.begin(httpPort)) {
      std::printf("could not listen on port %u\n", httpPort);
      return 3;
    }
    std::printf("phone page: http://localhost:%u/ (setup: /setup)\n", web.port());
  }
  // NMEA for WebSocket clients: whole sentences in one text frame, as pmsim sends.
  auto sendToWeb = [&]() {
    Chunker& q = core.webOutbox();
    if (!q.pending()) return;
    std::string text(q.pending(), ' ');
    size_t n = q.take(reinterpret_cast<uint8_t*>(&text[0]), text.size());
    text.resize(n);
    if (web.roverClients()) web.sendText(text);  // nobody listening: dropped, never queued
  };

  // Bluetooth notifications to the fake phone.
  auto sendToPhone = [&]() {
    size_t max = notifyPayload(mtu);
    while (core.outbox().pending()) {
      uint8_t chunk[520];
      size_t n = core.outbox().take(chunk, max);
      phone.notify(chunk, n);
    }
  };

  for (;;) {
    uint32_t now = millisNow();
    double t = (now - start) / 1000.0;
    if (t >= seconds) break;

    // Wi-Fi: up when an SSID is set and we are not inside a --wifi-down window.
    bool down = false;
    for (auto& w : wifiDown) down = down || (t >= w.from && t < w.to);
    bool up = settings.wifiReady() && !down;
    if (up != wifiUp && (now - lastWifiChange >= 500 || !up)) {
      wifiUp = up;
      lastWifiChange = now;
      std::printf("[%6.1f s] Wi-Fi %s\n", t, up ? "up" : "down");
      ntrip.setNetworkUp(up, now);
    }

    // Receiver UART in.
    for (int i = 0; i < 8; i++) {
      int n = readSome(uart, buf, sizeof(buf));
      if (n == 0) break;
      if (n < 0) {
        receiverClosed = true;
        break;
      }
      core.onUart(buf, static_cast<size_t>(n), now);
      sendToPhone();  // drain as we go, as the ESP32 loop does
      sendToWeb();
    }
    if (receiverClosed) {
      std::printf("fake receiver closed the UART link\n");
      break;
    }

    ntrip.loop(now);
    if (httpPort) {
      web.loop(now);
      if (web.roverClients() > webClientsMax) webClientsMax = web.roverClients();
    }

    // Status once a second.
    if (now - lastStatus >= 1000) {
      lastStatus = now;
      core.fillStatus(st, now);
      st.mtu = mtu;
      st.wifi = !settings.wifiReady() ? WifiState::NotSet : wifiUp ? WifiState::Connected : WifiState::Connecting;
      st.ntrip = ntrip.state();
      st.ntripResult = ntrip.lastResult();
      st.ntripVersion = settings.casterReady() ? settings.ntripVersion : 0;
      st.ntripConnects = ntrip.connects();
      packStatus(st, packed);
      StatusRecord back;
      if (!unpackStatus(packed, sizeof(packed), back) || back.rtcmBytes != st.rtcmBytes) {
        std::printf("status record round trip failed\n");
        return 4;
      }
      statusSent++;
      if (web.roverClients()) {
        StatusRecord wsSt = st;
        wsSt.mtu = 0;  // no Bluetooth limit on a WebSocket
        uint8_t wsPacked[kStatusSize];
        packStatus(wsSt, wsPacked);
        web.sendBinary(wsPacked, sizeof(wsPacked));
      }
    }

    if (now - lastSummary >= static_cast<uint32_t>(summaryEvery * 1000)) {
      lastSummary = now;
      std::printf(
          "[%6.1f s] fix %u sats %u | Wi-Fi %s, NTRIP %s (tries %u) | RTCM in %u B, %u frames, bad CRC %u"
          " | phone: %u notes, %u lines, %u bad\n",
          t, st.fix, st.sats, wifiName(st.wifi), ntripName(st.ntrip), ntrip.connects(), core.rtcm().bytes(),
          core.rtcm().frames(), core.rtcm().badCrc(), phone.notifications, phone.lines, phone.badLines);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }

  double elapsed = (millisNow() - start) / 1000.0;
  ntrip.stop();
  web.stop();
  CLOSESOCK(uart);
  std::printf(
      "\nRESULT {\"seconds\": %.1f, \"ntrip_bytes\": %u, \"ntrip_bytes_per_s\": %.0f, \"frames\": %u,"
      " \"bad_crc\": %u, \"skipped\": %u, \"connects\": %u, \"ntrip_state\": \"%s\", \"uart_write_fails\": %u,"
      " \"sentences\": %u, \"dropped_sentences\": %u, \"notifications\": %u, \"phone_lines\": %u,"
      " \"phone_bad_lines\": %u, \"phone_ggas\": %u, \"biggest_note\": %zu, \"note_limit\": %zu,"
      " \"last_fix\": %u, \"status_sent\": %u, \"web_clients_max\": %zu, \"ws_rtcm_bytes\": %u,"
      " \"setup_saves\": %u, \"web_dropped_slow\": %u}\n",
      elapsed, wifiRtcm, wifiRtcm / (elapsed > 0 ? elapsed : 1), core.rtcm().frames(), core.rtcm().badCrc(),
      core.rtcm().skipped(), ntrip.connects(), ntripName(ntrip.state()), uartWriteFails, core.sentences(),
      core.droppedSentences(), phone.notifications, phone.lines, phone.badLines, phone.ggas, phone.biggest,
      notifyPayload(mtu), phone.lastGga.quality, statusSent, webClientsMax, wsRtcm, setupSaves,
      web.droppedSlowClients());
  return 0;
}
