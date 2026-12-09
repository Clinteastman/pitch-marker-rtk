// A thin wrapper over BSD sockets: Winsock on the PC, POSIX on Linux, and lwIP
// on the ESP32 (which has the same calls). Everything is non-blocking.
#pragma once

#include <cstddef>
#include <cstdint>

namespace pm {
namespace net {

using Sock = intptr_t;
constexpr Sock kNone = -1;

bool startup();                          // WSAStartup on Windows, nothing elsewhere
Sock listenTcp(uint16_t port);           // on all addresses; kNone if it fails
Sock acceptClient(Sock listener);        // kNone if nobody is waiting
int recvSome(Sock s, uint8_t* buf, size_t max);        // > 0 bytes, 0 nothing yet, -1 closed
int sendSome(Sock s, const uint8_t* data, size_t len);  // bytes sent (0 = try later), -1 broken
void closeSock(Sock s);
uint16_t boundPort(Sock s);              // the port actually bound (for port 0)
Sock connectLocal(uint16_t port);        // to 127.0.0.1, waits for the connect (tests only)
void shutdownSend(Sock s);               // send FIN, keep reading (tests only)

}  // namespace net
}  // namespace pm
