#include "websocket.h"

#include <cstring>

#include "ntrip.h"  // base64

namespace pm {

namespace {

uint32_t rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

std::string lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t')) a++;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
  return s.substr(a, b - a);
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string urlDecode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    char c = s[i];
    if (c == '+') {
      out += ' ';
    } else if (c == '%' && i + 2 < s.size() && hexValue(s[i + 1]) >= 0 && hexValue(s[i + 2]) >= 0) {
      out += static_cast<char>(hexValue(s[i + 1]) * 16 + hexValue(s[i + 2]));
      i += 2;
    } else {
      out += c;
    }
  }
  return out;
}

}  // namespace

void sha1(const uint8_t* data, size_t len, uint8_t out[20]) {
  uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  std::vector<uint8_t> m(data, data + len);
  uint64_t bits = static_cast<uint64_t>(len) * 8;
  m.push_back(0x80);
  while (m.size() % 64 != 56) m.push_back(0);
  for (int i = 7; i >= 0; i--) m.push_back(static_cast<uint8_t>(bits >> (8 * i)));
  for (size_t off = 0; off < m.size(); off += 64) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) {
      w[i] = (static_cast<uint32_t>(m[off + 4 * i]) << 24) | (static_cast<uint32_t>(m[off + 4 * i + 1]) << 16) |
             (static_cast<uint32_t>(m[off + 4 * i + 2]) << 8) | m[off + 4 * i + 3];
    }
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
      uint32_t f, k;
      if (i < 20) {
        f = (b & c) | (~b & d);
        k = 0x5A827999;
      } else if (i < 40) {
        f = b ^ c ^ d;
        k = 0x6ED9EBA1;
      } else if (i < 60) {
        f = (b & c) | (b & d) | (c & d);
        k = 0x8F1BBCDC;
      } else {
        f = b ^ c ^ d;
        k = 0xCA62C1D6;
      }
      uint32_t t = rol(a, 5) + f + e + k + w[i];
      e = d;
      d = c;
      c = rol(b, 30);
      b = a;
      a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
  }
  for (int i = 0; i < 5; i++) {
    for (int j = 0; j < 4; j++) out[4 * i + j] = static_cast<uint8_t>(h[i] >> (24 - 8 * j));
  }
}

std::string wsAcceptKey(const std::string& clientKey) {
  std::string s = clientKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  uint8_t d[20];
  sha1(reinterpret_cast<const uint8_t*>(s.data()), s.size(), d);
  return base64(std::string(reinterpret_cast<char*>(d), 20));
}

bool HttpRequest::isWebSocket() const {
  auto up = headers.find("upgrade");
  auto key = headers.find("sec-websocket-key");
  return method == "GET" && up != headers.end() && lower(up->second) == "websocket" && key != headers.end() &&
         !key->second.empty();
}

bool parseRequestHead(const std::string& head, HttpRequest& out) {
  HttpRequest r;
  size_t eol = head.find('\n');
  std::string first = trim(head.substr(0, eol));
  size_t s1 = first.find(' ');
  size_t s2 = first.rfind(' ');
  if (s1 == std::string::npos || s2 == s1) return false;
  r.method = first.substr(0, s1);
  std::string target = first.substr(s1 + 1, s2 - s1 - 1);
  std::string version = first.substr(s2 + 1);
  if (version != "HTTP/1.1" && version != "HTTP/1.0") return false;
  if (target.empty() || target[0] != '/') return false;
  size_t q = target.find('?');
  r.path = target.substr(0, q);
  if (q != std::string::npos) r.query = target.substr(q + 1);
  if (r.path.find("..") != std::string::npos) return false;
  size_t pos = eol == std::string::npos ? head.size() : eol + 1;
  while (pos < head.size()) {
    size_t e = head.find('\n', pos);
    std::string line = trim(head.substr(pos, e == std::string::npos ? std::string::npos : e - pos));
    pos = e == std::string::npos ? head.size() : e + 1;
    if (line.empty()) break;
    size_t c = line.find(':');
    if (c == std::string::npos || c == 0) return false;
    r.headers[lower(trim(line.substr(0, c)))] = trim(line.substr(c + 1));
  }
  out = r;
  return true;
}

std::map<std::string, std::string> parseForm(const std::string& body) {
  std::map<std::string, std::string> out;
  size_t pos = 0;
  while (pos <= body.size()) {
    size_t amp = body.find('&', pos);
    std::string pair = body.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
    if (!pair.empty()) {
      size_t eq = pair.find('=');
      std::string k = urlDecode(pair.substr(0, eq));
      std::string v = eq == std::string::npos ? "" : urlDecode(pair.substr(eq + 1));
      out[k] = v;
    }
    if (amp == std::string::npos) break;
    pos = amp + 1;
  }
  return out;
}

std::string htmlEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out += c;
    }
  }
  return out;
}

std::string wsFrame(WsOp op, const uint8_t* data, size_t len) {
  std::string f;
  f += static_cast<char>(0x80 | static_cast<uint8_t>(op));
  if (len < 126) {
    f += static_cast<char>(len);
  } else if (len < 65536) {
    f += static_cast<char>(126);
    f += static_cast<char>(len >> 8);
    f += static_cast<char>(len & 0xFF);
  } else {
    f += static_cast<char>(127);
    for (int i = 7; i >= 0; i--) f += static_cast<char>((static_cast<uint64_t>(len) >> (8 * i)) & 0xFF);
  }
  f.append(reinterpret_cast<const char*>(data), len);
  return f;
}

bool WsReader::feed(const uint8_t* data, size_t len, std::vector<Message>& out) {
  buf_.append(reinterpret_cast<const char*>(data), len);
  for (;;) {
    if (buf_.size() < 2) return true;
    uint8_t b0 = static_cast<uint8_t>(buf_[0]), b1 = static_cast<uint8_t>(buf_[1]);
    bool fin = b0 & 0x80;
    uint8_t opcode = b0 & 0x0F;
    if (b0 & 0x70) return false;       // no extensions agreed
    if (!(b1 & 0x80)) return false;    // browsers must mask
    uint64_t plen = b1 & 0x7F;
    size_t at = 2;
    if (plen == 126) {
      if (buf_.size() < 4) return true;
      plen = (static_cast<uint8_t>(buf_[2]) << 8) | static_cast<uint8_t>(buf_[3]);
      at = 4;
    } else if (plen == 127) {
      if (buf_.size() < 10) return true;
      plen = 0;
      for (int i = 0; i < 8; i++) plen = (plen << 8) | static_cast<uint8_t>(buf_[2 + i]);
      at = 10;
    }
    if (plen > kMaxMessage) return false;
    if (buf_.size() < at + 4 + plen) return true;
    const uint8_t* mask = reinterpret_cast<const uint8_t*>(buf_.data() + at);
    std::string payload = buf_.substr(at + 4, static_cast<size_t>(plen));
    for (size_t i = 0; i < payload.size(); i++) payload[i] = static_cast<char>(payload[i] ^ mask[i % 4]);
    buf_.erase(0, at + 4 + static_cast<size_t>(plen));

    switch (opcode) {
      case 0x8:
      case 0x9:
      case 0xA:
        if (!fin || plen > 125) return false;  // control frames are short and whole
        out.push_back({static_cast<WsOp>(opcode), payload});
        break;
      case 0x1:
      case 0x2:
        if (inMessage_) return false;
        if (fin) {
          out.push_back({static_cast<WsOp>(opcode), payload});
        } else {
          inMessage_ = true;
          messageOp_ = static_cast<WsOp>(opcode);
          message_ = payload;
        }
        break;
      case 0x0:
        if (!inMessage_) return false;
        message_ += payload;
        if (message_.size() > kMaxMessage) return false;
        if (fin) {
          out.push_back({messageOp_, message_});
          message_.clear();
          inMessage_ = false;
        }
        break;
      default:
        return false;
    }
  }
}

}  // namespace pm
