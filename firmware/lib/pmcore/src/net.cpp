#include "net.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace pm {
namespace net {

namespace {

#ifdef _WIN32
bool wouldBlock() {
  int e = WSAGetLastError();
  return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}
void nonBlocking(Sock s) {
  u_long m = 1;
  ioctlsocket(static_cast<SOCKET>(s), FIONBIO, &m);
}
SOCKET raw(Sock s) { return static_cast<SOCKET>(s); }
#else
bool wouldBlock() { return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS; }
void nonBlocking(Sock s) {
  int f = fcntl(static_cast<int>(s), F_GETFL, 0);
  fcntl(static_cast<int>(s), F_SETFL, f | O_NONBLOCK);
}
int raw(Sock s) { return static_cast<int>(s); }
#endif

}  // namespace

bool startup() {
#ifdef _WIN32
  WSADATA wsa;
  return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#else
  return true;
#endif
}

Sock listenTcp(uint16_t port) {
  auto s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#ifdef _WIN32
  if (s == INVALID_SOCKET) return kNone;
#else
  if (s < 0) return kNone;
#endif
  Sock h = static_cast<Sock>(s);
  int one = 1;
  setsockopt(raw(h), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(raw(h), reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || listen(raw(h), 4) != 0) {
    closeSock(h);
    return kNone;
  }
  nonBlocking(h);
  return h;
}

Sock acceptClient(Sock listener) {
  auto c = accept(raw(listener), nullptr, nullptr);
#ifdef _WIN32
  if (c == INVALID_SOCKET) return kNone;
#else
  if (c < 0) return kNone;
#endif
  Sock h = static_cast<Sock>(c);
  nonBlocking(h);
  int one = 1;
  setsockopt(raw(h), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
  return h;
}

int recvSome(Sock s, uint8_t* buf, size_t max) {
  int n = static_cast<int>(recv(raw(s), reinterpret_cast<char*>(buf), static_cast<int>(max), 0));
  if (n > 0) return n;
  if (n < 0 && wouldBlock()) return 0;
  return -1;
}

int sendSome(Sock s, const uint8_t* data, size_t len) {
#ifdef MSG_NOSIGNAL
  int flags = MSG_NOSIGNAL;
#else
  int flags = 0;
#endif
  int n = static_cast<int>(send(raw(s), reinterpret_cast<const char*>(data), static_cast<int>(len), flags));
  if (n >= 0) return n;
  return wouldBlock() ? 0 : -1;
}

void closeSock(Sock s) {
  if (s == kNone) return;
#ifdef _WIN32
  closesocket(raw(s));
#else
  close(raw(s));
#endif
}

uint16_t boundPort(Sock s) {
  sockaddr_in a{};
#ifdef _WIN32
  int len = sizeof(a);
#else
  socklen_t len = sizeof(a);
#endif
  if (getsockname(raw(s), reinterpret_cast<sockaddr*>(&a), &len) != 0) return 0;
  return ntohs(a.sin_port);
}

void shutdownSend(Sock s) {
#ifdef _WIN32
  shutdown(raw(s), SD_SEND);
#else
  shutdown(raw(s), SHUT_WR);
#endif
}

Sock connectLocal(uint16_t port) {
  auto s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#ifdef _WIN32
  if (s == INVALID_SOCKET) return kNone;
#else
  if (s < 0) return kNone;
#endif
  Sock h = static_cast<Sock>(s);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(raw(h), reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
    closeSock(h);
    return kNone;
  }
  nonBlocking(h);
  return h;
}

}  // namespace net
}  // namespace pm
