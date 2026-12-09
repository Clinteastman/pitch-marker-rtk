#include "web_server.h"

#include <cstdlib>

namespace pm {

bool WebServer::begin(uint16_t port) {
  stop();
  listener_ = net::listenTcp(port);
  if (listener_ == net::kNone) return false;
  port_ = net::boundPort(listener_);
  return true;
}

void WebServer::stop() {
  for (auto& c : clients_) net::closeSock(c.sock);
  clients_.clear();
  net::closeSock(listener_);
  listener_ = net::kNone;
}

size_t WebServer::roverClients() const {
  size_t n = 0;
  for (auto& c : clients_) {
    if (c.kind == Kind::Rover) n++;
  }
  return n;
}

void WebServer::queueAll(const std::string& frame) {
  for (auto& c : clients_) {
    if (c.kind != Kind::Rover) continue;
    if (c.out.size() + frame.size() > kMaxQueued) {
      // The phone is not keeping up (or has gone without saying). Old positions
      // are useless, so drop the client rather than queue without limit.
      droppedSlow_++;
      log("web: dropping a slow /rover client");
      c.out.clear();
      c.kind = Kind::Closing;
      continue;
    }
    c.out += frame;
  }
}

void WebServer::sendText(const std::string& text) {
  if (roverClients()) queueAll(wsFrame(WsOp::Text, text));
}

void WebServer::sendBinary(const uint8_t* data, size_t len) {
  if (roverClients()) queueAll(wsFrame(WsOp::Binary, data, len));
}

void WebServer::respond(Client& c, int code, const char* status, const char* type, const std::string& body,
                        bool gzip, const std::string& extraHeaders) {
  c.out += "HTTP/1.1 " + std::to_string(code) + " " + status + "\r\n";
  c.out += std::string("Content-Type: ") + type + "\r\n";
  c.out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  if (gzip) c.out += "Content-Encoding: gzip\r\n";
  c.out += extraHeaders;
  c.out += "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
  c.out += body;
  c.kind = Kind::Closing;
}

void WebServer::handleHttp(Client& c, uint32_t now) {
  size_t end = c.in.find("\r\n\r\n");
  if (end == std::string::npos) {
    if (c.in.size() > kMaxHead) respond(c, 431, "Request Header Fields Too Large", "text/plain", "too big\n");
    else if (now - c.since > kHeadTimeoutMs) c.kind = Kind::Closing;
    return;
  }
  HttpRequest req;
  if (!parseRequestHead(c.in.substr(0, end), req)) {
    respond(c, 400, "Bad Request", "text/plain", "bad request\n");
    return;
  }
  std::string body;
  if (req.method == "POST") {
    auto cl = req.headers.find("content-length");
    size_t need = cl == req.headers.end() ? 0 : static_cast<size_t>(strtoul(cl->second.c_str(), nullptr, 10));
    if (need > kMaxBody) {
      respond(c, 413, "Payload Too Large", "text/plain", "too big\n");
      return;
    }
    if (c.in.size() < end + 4 + need) {
      if (now - c.since > kHeadTimeoutMs) c.kind = Kind::Closing;
      return;  // wait for the rest of the body
    }
    body = c.in.substr(end + 4, need);
  }
  c.in.clear();

  if (req.isWebSocket()) {
    if (req.path != "/rover" && req.path != "/corrections") {
      respond(c, 404, "Not Found", "text/plain", "not found\n");
      return;
    }
    c.out += "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n";
    c.out += "Sec-WebSocket-Accept: " + wsAcceptKey(req.headers["sec-websocket-key"]) + "\r\n\r\n";
    c.lastIn = c.lastPing = now;
    if (req.path == "/rover") {
      c.kind = Kind::Rover;
      log("web: /rover client connected (" + std::to_string(roverClients()) + " now)");
    } else {
      // The simulator relays corrections to the page here. The rover fetches its
      // own, so say so and close: 1000 is a normal close.
      std::string reason = std::string("\x03\xE8", 2) + kCorrectionsCloseReason;
      c.out += wsFrame(WsOp::Close, reason);
      c.kind = Kind::Closing;
    }
    return;
  }

  if (req.path == "/setup" && req.method == "POST" && hooks_.setupPost) {
    respond(c, 200, "OK", "text/html; charset=utf-8", hooks_.setupPost(parseForm(body)));
    return;
  }
  if (req.method != "GET") {
    respond(c, 405, "Method Not Allowed", "text/plain", "method not allowed\n");
    return;
  }
  if (req.path == "/setup" && hooks_.setupPage) {
    respond(c, 200, "OK", "text/html; charset=utf-8", hooks_.setupPage());
    return;
  }
  if (req.path == "/status.json" && hooks_.statusJson) {
    respond(c, 200, "OK", "application/json", hooks_.statusJson());
    return;
  }
  std::string path = req.path == "/" ? "/index.html" : req.path;
  const WebAsset* a = hooks_.asset ? hooks_.asset(path) : nullptr;
  if (!a) {
    std::string to = hooks_.notFoundRedirect ? hooks_.notFoundRedirect() : std::string();
    if (!to.empty()) respond(c, 302, "Found", "text/plain", "", false, "Location: " + to + "\r\n");
    else respond(c, 404, "Not Found", "text/plain", "not found\n");
    return;
  }
  respond(c, 200, "OK", a->contentType, std::string(reinterpret_cast<const char*>(a->data), a->len), a->gzip);
}

void WebServer::handleWs(Client& c, uint32_t now) {
  if (c.in.empty()) return;
  std::vector<WsReader::Message> msgs;
  bool ok = c.ws.feed(reinterpret_cast<const uint8_t*>(c.in.data()), c.in.size(), msgs);
  c.in.clear();
  for (auto& m : msgs) {
    switch (m.op) {
      case WsOp::Binary:
        if (hooks_.rtcm && !m.data.empty()) {
          hooks_.rtcm(reinterpret_cast<const uint8_t*>(m.data.data()), m.data.size());
        }
        break;
      case WsOp::Ping:
        c.out += wsFrame(WsOp::Pong, m.data);
        break;
      case WsOp::Close:
        c.out += wsFrame(WsOp::Close, m.data.substr(0, 2));
        c.kind = Kind::Closing;
        return;
      default:
        break;  // text from the page and pongs are ignored
    }
  }
  if (!ok) {
    c.out += wsFrame(WsOp::Close, std::string("\x03\xEA", 2));  // 1002 protocol error
    c.kind = Kind::Closing;
  }
  (void)now;
}

void WebServer::loop(uint32_t now) {
  if (listener_ == net::kNone) return;
  for (;;) {
    net::Sock s = net::acceptClient(listener_);
    if (s == net::kNone) break;
    if (clients_.size() >= kMaxClients) {
      static const char busy[] = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
      net::sendSome(s, reinterpret_cast<const uint8_t*>(busy), sizeof(busy) - 1);
      net::closeSock(s);
      continue;
    }
    Client c;
    c.sock = s;
    c.since = c.lastIn = now;
    clients_.push_back(std::move(c));
  }

  uint8_t buf[1024];
  for (auto& c : clients_) {
    bool closed = false;
    for (int i = 0; i < 8; i++) {
      int n = net::recvSome(c.sock, buf, sizeof(buf));
      if (n == 0) break;
      if (n < 0) {
        closed = true;
        break;
      }
      c.lastIn = now;
      if (c.kind != Kind::Closing) c.in.append(reinterpret_cast<char*>(buf), static_cast<size_t>(n));
      if (c.in.size() > kMaxHead + kMaxBody + WsReader::kMaxMessage) break;
    }
    if (closed) {
      if (c.kind == Kind::Rover) log("web: /rover client left");
      net::closeSock(c.sock);
      c.sock = net::kNone;
      continue;
    }
    if (c.kind == Kind::Http) handleHttp(c, now);
    else if (c.kind == Kind::Rover) handleWs(c, now);

    if (c.kind == Kind::Rover) {
      if (now - c.lastIn > kIdleMs) {
        log("web: /rover client silent for 30 s, closing");
        c.kind = Kind::Closing;
      } else if (now - c.lastPing >= kPingEveryMs) {
        c.out += wsFrame(WsOp::Ping, std::string());
        c.lastPing = now;
      }
    }
    while (!c.out.empty()) {
      int n = net::sendSome(c.sock, reinterpret_cast<const uint8_t*>(c.out.data()), c.out.size());
      if (n < 0) {
        c.out.clear();
        net::closeSock(c.sock);
        c.sock = net::kNone;
        break;
      }
      if (n == 0) break;
      c.out.erase(0, static_cast<size_t>(n));
    }
    if (c.sock != net::kNone && c.kind == Kind::Closing && (c.out.empty() || now - c.lastIn > kIdleMs)) {
      net::closeSock(c.sock);
      c.sock = net::kNone;
    }
  }
  for (size_t i = clients_.size(); i-- > 0;) {
    if (clients_[i].sock == net::kNone) clients_.erase(clients_.begin() + static_cast<long>(i));
  }
}

}  // namespace pm
