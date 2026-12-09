// HTTP request heads, form decoding and WebSocket framing (RFC 6455), for the
// small web server in web_server.h. Plain C++ so it is tested on the PC.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace pm {

// SHA-1, only for the WebSocket handshake.
void sha1(const uint8_t* data, size_t len, uint8_t out[20]);

// Sec-WebSocket-Accept for a Sec-WebSocket-Key.
std::string wsAcceptKey(const std::string& clientKey);

struct HttpRequest {
  std::string method;
  std::string path;   // without the query
  std::string query;
  std::map<std::string, std::string> headers;  // names in lower case
  bool isWebSocket() const;
};

// Parses "GET /path?q HTTP/1.1\r\nHeader: v\r\n..." up to (not including) the
// blank line. False if it is not a sane request.
bool parseRequestHead(const std::string& head, HttpRequest& out);

// application/x-www-form-urlencoded: "a=1&b=x+y%21" -> {a: "1", b: "x y!"}
std::map<std::string, std::string> parseForm(const std::string& body);

// Text that is safe inside HTML, including attribute values.
std::string htmlEscape(const std::string& s);

enum class WsOp : uint8_t { Continuation = 0, Text = 1, Binary = 2, Close = 8, Ping = 9, Pong = 10 };

// A frame from the server: never masked.
std::string wsFrame(WsOp op, const uint8_t* data, size_t len);
inline std::string wsFrame(WsOp op, const std::string& s) {
  return wsFrame(op, reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

// Reads frames from a browser (always masked) in any chunk size, joins
// fragmented messages, and reports whole messages and control frames.
class WsReader {
 public:
  static constexpr size_t kMaxMessage = 16384;

  struct Message {
    WsOp op;  // Text, Binary, Close, Ping or Pong
    std::string data;
  };

  // False on a protocol error (unmasked frame, too big, bad opcode): close the socket.
  bool feed(const uint8_t* data, size_t len, std::vector<Message>& out);

 private:
  std::string buf_;
  std::string message_;
  WsOp messageOp_ = WsOp::Continuation;
  bool inMessage_ = false;
};

}  // namespace pm
