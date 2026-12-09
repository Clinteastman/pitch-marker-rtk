// NTRIP client: logs in to a caster, reads RTCM3, and hands the bytes on.
// Plain C++ with no Arduino calls, so the same code runs on the ESP32 and in the
// PC build. The network sits behind TcpLink.
//
// Rules that keep the caster happy (RTK2go bans addresses that annoy it):
// - one connection at a time, and never two attempts closer than 5 s;
// - a failed attempt waits longer each time (5 s doubling to 5 min);
// - a refusal (wrong login, unknown mountpoint, banned) waits 2 min doubling to 30 min;
// - settings are checked before use, so the request is always well formed;
// - the user and passwords are never logged.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "settings.h"
#include "status.h"

namespace pm {

// The network connection. connect() may block for up to timeoutMs.
class TcpLink {
 public:
  virtual ~TcpLink() = default;
  virtual bool connect(const char* host, uint16_t port, uint32_t timeoutMs) = 0;
  // Bytes read (> 0), 0 if nothing is waiting, -1 if closed or broken.
  virtual int read(uint8_t* buf, size_t max) = 0;
  virtual bool write(const uint8_t* data, size_t len) = 0;
  virtual void close() = 0;
};

std::string base64(const std::string& in);

// Builds the request. version 1 or 2. gga is an NMEA GGA line or empty.
std::string ntripRequest(const Settings& s, const std::string& gga);

// What the first reply line means.
enum class ReplyKind { Incomplete, IcyOk, HttpOk, SourceTable, Unauthorized, NotFound, Refused };
ReplyKind classifyReply(const std::string& firstLine);

// Wait times between attempts.
class Backoff {
 public:
  static constexpr uint32_t kMinGapMs = 5000;
  static constexpr uint32_t kFailFirstMs = 5000, kFailMaxMs = 300000;
  static constexpr uint32_t kRefuseFirstMs = 120000, kRefuseMaxMs = 1800000;

  // Delay before the next attempt after this result.
  uint32_t next(NtripResult r);
  void reset() { fails_ = refusals_ = 0; }

 private:
  uint8_t fails_ = 0;
  uint8_t refusals_ = 0;
};

// Decodes HTTP chunked transfer encoding (NTRIP v2 streams use it).
class ChunkedDecoder {
 public:
  // Appends decoded bytes to out. Returns false on a malformed stream.
  bool feed(const uint8_t* data, size_t len, std::string& out);
  bool finished() const { return state_ == State::Done; }
  void reset() { state_ = State::Size; size_ = 0; digits_ = 0; }

 private:
  enum class State { Size, SizeExt, SizeLf, Data, DataCr, DataLf, Done };
  State state_ = State::Size;
  size_t size_ = 0;
  int digits_ = 0;
};

class NtripClient {
 public:
  using RtcmSink = std::function<void(const uint8_t*, size_t)>;
  using GgaSource = std::function<bool(std::string&)>;  // latest GGA line with a position
  using Logger = std::function<void(const std::string&)>;

  static constexpr uint32_t kConnectTimeoutMs = 10000;
  static constexpr uint32_t kReplyTimeoutMs = 10000;
  static constexpr uint32_t kDataTimeoutMs = 30000;
  static constexpr uint32_t kGgaEveryMs = 10000;
  static constexpr uint32_t kHealthyMs = 60000;  // a stream this long resets the backoff

  NtripClient(TcpLink& link, RtcmSink sink, GgaSource gga = nullptr, Logger log = nullptr);

  // New settings. If the caster details changed, any connection is closed and
  // the backoff starts again (still no sooner than 5 s after the last attempt).
  void configure(const Settings& s, uint32_t nowMs);
  // Whether Wi-Fi has an address. When it goes down the connection is closed.
  void setNetworkUp(bool up, uint32_t nowMs);
  // Call often (every 10 ms or so).
  void loop(uint32_t nowMs);
  void stop();

  NtripState state() const;
  NtripResult lastResult() const { return result_; }
  uint16_t connects() const { return connects_; }
  uint32_t bytes() const { return bytes_; }
  uint32_t nextAttemptInMs(uint32_t nowMs) const;

 private:
  enum class Phase { Idle, Reply, Stream };

  void attempt(uint32_t now);
  void fail(NtripResult r, uint32_t now, const std::string& why);
  void handleReply(uint32_t now);
  void deliver(const uint8_t* data, size_t len, uint32_t now);
  void log(const std::string& msg) { if (log_) log_(msg); }

  TcpLink& link_;
  RtcmSink sink_;
  GgaSource gga_;
  Logger log_;
  Settings cfg_;
  bool configured_ = false;
  bool networkUp_ = false;
  Phase phase_ = Phase::Idle;
  Backoff backoff_;
  uint32_t nextAttempt_ = 0;
  uint32_t lastAttempt_ = 0;
  bool attempted_ = false;
  uint32_t phaseStart_ = 0;
  uint32_t lastData_ = 0;
  uint32_t lastGga_ = 0;
  bool chunked_ = false;
  bool skipLeadingNewlines_ = false;
  ChunkedDecoder chunks_;
  std::string reply_;
  std::string decoded_;
  NtripResult result_ = NtripResult::None;
  uint16_t connects_ = 0;
  uint32_t bytes_ = 0;
};

}  // namespace pm
