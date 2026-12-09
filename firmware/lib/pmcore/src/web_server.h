// A small web server for the phone page, the /rover WebSocket and the setup
// page. Single threaded: call loop() often. It speaks exactly what pmsim's
// WebSocket server speaks (sim/pmsim/ws_server.py), so a page that works with
// the simulator works with the rover:
//
//   GET  /              the page (index.html, served from flash, gzipped)
//   GET  /<file>        other page files
//   WS   /rover         NMEA text frames and Status binary frames out; RTCM binary frames in
//   WS   /corrections   opens, then closes at once: the rover fetches its own corrections
//   GET  /setup         setup form (hotspot and caster); POST /setup saves it
//   GET  /status.json   Wi-Fi, NTRIP and fix state, and the rover's address. No secrets
//
// WebSocket upgrades and form posts from another site's page (an Origin header
// that does not match Host) are refused, so a page the phone happens to open
// cannot drive the rover.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "net.h"
#include "websocket.h"

namespace pm {

struct WebAsset {
  const char* path;         // "/index.html"
  const char* contentType;  // "text/html; charset=utf-8"
  const uint8_t* data;
  size_t len;
  bool gzip;                // data is gzip, send Content-Encoding: gzip
};

class WebServer {
 public:
  struct Hooks {
    std::function<const WebAsset*(const std::string& path)> asset;
    std::function<void(const uint8_t*, size_t)> rtcm;  // binary frames from /rover clients
    std::function<std::string()> setupPage;
    std::function<std::string(const std::map<std::string, std::string>& form)> setupPost;
    std::function<std::string()> statusJson;
    std::function<void(const std::string&)> log;
    // While the setup network is on, any unknown page (a phone checking for a
    // captive portal, or a typed address) is sent here. Empty: plain 404.
    std::function<std::string()> notFoundRedirect;
  };

  static constexpr size_t kMaxClients = 6;
  static constexpr size_t kMaxHead = 4096;
  static constexpr size_t kMaxBody = 2048;
  static constexpr size_t kMaxQueued = 16384;  // per WebSocket client (about 6 s of NMEA); more: dropped
  static constexpr uint32_t kHeadTimeoutMs = 10000;
  static constexpr uint32_t kPingEveryMs = 10000;
  static constexpr uint32_t kIdleMs = 30000;
  static constexpr uint32_t kCloseGraceMs = 5000;  // time to finish sending before a hard close
  static constexpr const char* kCorrectionsCloseReason = "the rover gets corrections itself over Wi-Fi";

  explicit WebServer(Hooks hooks) : hooks_(std::move(hooks)) {}
  ~WebServer() { stop(); }

  bool begin(uint16_t port);  // 0 picks a free port (tests)
  uint16_t port() const { return port_; }
  void stop();
  void loop(uint32_t nowMs);

  size_t roverClients() const;
  void sendText(const std::string& text);              // to every /rover client
  void sendBinary(const uint8_t* data, size_t len);    // to every /rover client
  uint32_t droppedSlowClients() const { return droppedSlow_; }

 private:
  enum class Kind { Http, Rover, Closing };
  struct Client {
    net::Sock sock = net::kNone;
    Kind kind = Kind::Http;
    std::string in;
    std::string out;
    uint32_t since = 0;
    uint32_t lastIn = 0;
    uint32_t lastPing = 0;
    uint32_t closeAt = 0;  // when Closing: give up sending after this
    const uint8_t* body = nullptr;  // a page file sent from flash after `out`, not copied
    size_t bodyLen = 0;
    size_t bodyOff = 0;
    WsReader ws;
  };

  void handleHttp(Client& c, uint32_t now);
  void respond(Client& c, int code, const char* status, const char* type, const std::string& body,
               bool gzip = false, const std::string& extraHeaders = std::string());
  void closeSoon(Client& c);
  void handleWs(Client& c, uint32_t now);
  void queueAll(const std::string& frame);
  void log(const std::string& m) { if (hooks_.log) hooks_.log(m); }

  Hooks hooks_;
  net::Sock listener_ = net::kNone;
  uint16_t port_ = 0;
  std::vector<Client> clients_;
  uint32_t droppedSlow_ = 0;
  uint32_t now_ = 0;
};

}  // namespace pm
