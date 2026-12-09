#include "ntrip.h"

#include <cstring>

namespace pm {

namespace {

const char* kUserAgent = "NTRIP pitch-marker-rtk/0.1";

// Wrap-safe "a is at or after b" for millisecond clocks.
bool reached(uint32_t now, uint32_t when) { return static_cast<int32_t>(now - when) >= 0; }
uint32_t later(uint32_t a, uint32_t b) { return reached(a, b) ? a : b; }

bool startsWith(const std::string& s, const char* prefix) {
  return s.compare(0, strlen(prefix), prefix) == 0;
}

std::string lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

// The caster's first reply line is safe to log, but keep it short and printable.
std::string printable(const std::string& s, size_t max = 60) {
  std::string out;
  for (char c : s) {
    if (out.size() >= max) break;
    if (c >= 0x20 && c < 0x7F) out += c;
  }
  return out;
}

const char* resultText(NtripResult r) {
  switch (r) {
    case NtripResult::ConnectFailed: return "could not connect";
    case NtripResult::Unauthorized: return "login refused";
    case NtripResult::NoMountpoint: return "mountpoint unknown or offline";
    case NtripResult::Refused: return "refused";
    case NtripResult::Timeout: return "timed out";
    case NtripResult::Closed: return "connection closed";
    default: return "ok";
  }
}

}  // namespace

std::string base64(const std::string& in) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    uint32_t v = (static_cast<uint8_t>(in[i]) << 16) | (static_cast<uint8_t>(in[i + 1]) << 8) |
                 static_cast<uint8_t>(in[i + 2]);
    out += t[(v >> 18) & 63];
    out += t[(v >> 12) & 63];
    out += t[(v >> 6) & 63];
    out += t[v & 63];
  }
  size_t rest = in.size() - i;
  if (rest == 1) {
    uint32_t v = static_cast<uint8_t>(in[i]) << 16;
    out += t[(v >> 18) & 63];
    out += t[(v >> 12) & 63];
    out += "==";
  } else if (rest == 2) {
    uint32_t v = (static_cast<uint8_t>(in[i]) << 16) | (static_cast<uint8_t>(in[i + 1]) << 8);
    out += t[(v >> 18) & 63];
    out += t[(v >> 12) & 63];
    out += t[(v >> 6) & 63];
    out += '=';
  }
  return out;
}

std::string ntripRequest(const Settings& s, const std::string& gga) {
  std::string auth = "Authorization: Basic " + base64(s.user + ":" + s.casterPass) + "\r\n";
  std::string r;
  if (s.ntripVersion == 2) {
    r = "GET /" + s.mount + " HTTP/1.1\r\n";
    r += "Host: " + s.host + ":" + std::to_string(s.port) + "\r\n";
    r += "Ntrip-Version: Ntrip/2.0\r\n";
    r += std::string("User-Agent: ") + kUserAgent + "\r\n";
    r += "Accept: */*\r\n";
    r += "Connection: close\r\n";
    r += auth;
    if (!gga.empty()) {
      std::string line = gga;
      while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
      r += "Ntrip-GGA: " + line + "\r\n";
    }
  } else {
    // The same request pmsim's NTRIP check used against RTK2go on 8 Dec 2026.
    r = "GET /" + s.mount + " HTTP/1.0\r\n";
    r += "Host: " + s.host + "\r\n";
    r += std::string("User-Agent: ") + kUserAgent + "\r\n";
    r += "Accept: */*\r\n";
    r += auth;
  }
  r += "\r\n";
  return r;
}

ReplyKind classifyReply(const std::string& firstLine) {
  std::string l = firstLine;
  while (!l.empty() && (l.back() == '\r' || l.back() == '\n')) l.pop_back();
  if (startsWith(l, "ICY 200")) return ReplyKind::IcyOk;
  if (startsWith(l, "HTTP/1.0 200") || startsWith(l, "HTTP/1.1 200")) return ReplyKind::HttpOk;
  if (startsWith(l, "SOURCETABLE 200")) return ReplyKind::SourceTable;
  if (startsWith(l, "HTTP/1.0 401") || startsWith(l, "HTTP/1.1 401")) return ReplyKind::Unauthorized;
  if (startsWith(l, "HTTP/1.0 404") || startsWith(l, "HTTP/1.1 404")) return ReplyKind::NotFound;
  return ReplyKind::Refused;
}

uint32_t Backoff::next(NtripResult r) {
  bool refusal = r == NtripResult::Unauthorized || r == NtripResult::NoMountpoint ||
                 r == NtripResult::Refused;
  if (refusal) {
    uint32_t d = kRefuseFirstMs << (refusals_ < 4 ? refusals_ : 4);
    if (refusals_ < 30) refusals_++;
    return d > kRefuseMaxMs ? kRefuseMaxMs : d;
  }
  uint32_t d = kFailFirstMs << (fails_ < 6 ? fails_ : 6);
  if (fails_ < 30) fails_++;
  return d > kFailMaxMs ? kFailMaxMs : d;
}

bool ChunkedDecoder::feed(const uint8_t* data, size_t len, std::string& out) {
  size_t i = 0;
  while (i < len) {
    uint8_t c = data[i];
    switch (state_) {
      case State::Size: {
        int v = -1;
        if (c >= '0' && c <= '9') v = c - '0';
        else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
        if (v >= 0) {
          if (++digits_ > 6) return false;  // over 16 MB: not a real chunk
          size_ = size_ * 16 + static_cast<size_t>(v);
        } else if (digits_ == 0) {
          return false;
        } else if (c == ';' || c == ' ') {
          state_ = State::SizeExt;
        } else if (c == '\r') {
          state_ = State::SizeLf;
        } else if (c == '\n') {
          state_ = size_ ? State::Data : State::Done;
          digits_ = 0;
        } else {
          return false;
        }
        i++;
        break;
      }
      case State::SizeExt:
        if (c == '\r') state_ = State::SizeLf;
        else if (c == '\n') { state_ = size_ ? State::Data : State::Done; digits_ = 0; }
        i++;
        break;
      case State::SizeLf:
        if (c != '\n') return false;
        state_ = size_ ? State::Data : State::Done;
        digits_ = 0;
        i++;
        break;
      case State::Data: {
        size_t n = len - i < size_ ? len - i : size_;
        out.append(reinterpret_cast<const char*>(data + i), n);
        size_ -= n;
        i += n;
        if (size_ == 0) state_ = State::DataCr;
        break;
      }
      case State::DataCr:
        if (c == '\r') state_ = State::DataLf;
        else if (c == '\n') state_ = State::Size;
        else return false;
        i++;
        break;
      case State::DataLf:
        if (c != '\n') return false;
        state_ = State::Size;
        i++;
        break;
      case State::Done:
        return true;  // trailers after the last chunk are ignored
    }
  }
  return true;
}

NtripClient::NtripClient(TcpLink& link, RtcmSink sink, GgaSource gga, Logger log)
    : link_(link), sink_(std::move(sink)), gga_(std::move(gga)), log_(std::move(log)) {}

void NtripClient::configure(const Settings& s, uint32_t now) {
  bool ready = s.casterReady();
  bool same = ready == configured_ && s.host == cfg_.host && s.port == cfg_.port &&
              s.mount == cfg_.mount && s.user == cfg_.user && s.casterPass == cfg_.casterPass &&
              s.ntripVersion == cfg_.ntripVersion && s.sendGga == cfg_.sendGga;
  if (same) return;
  if (phase_ != Phase::Idle) {
    link_.close();
    phase_ = Phase::Idle;
  }
  cfg_ = s;
  configured_ = ready;
  backoff_.reset();
  result_ = NtripResult::None;
  nextAttempt_ = attempted_ ? later(now, lastAttempt_ + Backoff::kMinGapMs) : now;
  if (ready) {
    log("NTRIP: caster set to " + cfg_.host + ":" + std::to_string(cfg_.port) + "/" + cfg_.mount +
        " (v" + std::to_string(cfg_.ntripVersion) + ")");
  } else {
    log("NTRIP: caster not set");
  }
}

void NtripClient::setNetworkUp(bool up, uint32_t now) {
  if (up == networkUp_) return;
  networkUp_ = up;
  if (!up) {
    if (phase_ != Phase::Idle) {
      link_.close();
      phase_ = Phase::Idle;
      result_ = NtripResult::Closed;
      log("NTRIP: Wi-Fi down, connection closed");
    }
  } else {
    // Give DHCP and DNS a moment, but never cut a backoff short.
    nextAttempt_ = later(nextAttempt_, now + 1000);
    if (attempted_) nextAttempt_ = later(nextAttempt_, lastAttempt_ + Backoff::kMinGapMs);
  }
}

void NtripClient::stop() {
  if (phase_ != Phase::Idle) link_.close();
  phase_ = Phase::Idle;
}

NtripState NtripClient::state() const {
  if (!configured_) return NtripState::NotSet;
  switch (phase_) {
    case Phase::Reply: return NtripState::Connecting;
    case Phase::Stream: return NtripState::Streaming;
    default: return NtripState::Waiting;
  }
}

uint32_t NtripClient::nextAttemptInMs(uint32_t now) const {
  if (!configured_ || phase_ != Phase::Idle || reached(now, nextAttempt_)) return 0;
  return nextAttempt_ - now;
}

void NtripClient::fail(NtripResult r, uint32_t now, const std::string& why) {
  link_.close();
  phase_ = Phase::Idle;
  result_ = r;
  uint32_t delay = backoff_.next(r);
  nextAttempt_ = now + delay;
  log("NTRIP: " + std::string(resultText(r)) + (why.empty() ? "" : " (" + why + ")") +
      ". Next try in " + std::to_string(delay / 1000) + " s");
}

void NtripClient::attempt(uint32_t now) {
  std::string gga;
  if (cfg_.sendGga && !(gga_ && gga_(gga))) {
    // This caster wants our position first. Wait for the receiver to have one.
    nextAttempt_ = now + 1000;
    return;
  }
  attempted_ = true;
  lastAttempt_ = now;
  connects_++;
  log("NTRIP: connecting to " + cfg_.host + ":" + std::to_string(cfg_.port) + "/" + cfg_.mount +
      " (v" + std::to_string(cfg_.ntripVersion) + ", try " + std::to_string(connects_) + ")");
  if (!link_.connect(cfg_.host.c_str(), cfg_.port, kConnectTimeoutMs)) {
    fail(NtripResult::ConnectFailed, now, "");
    return;
  }
  std::string req = ntripRequest(cfg_, cfg_.ntripVersion == 2 ? gga : std::string());
  bool ok = link_.write(reinterpret_cast<const uint8_t*>(req.data()), req.size());
  if (ok && cfg_.ntripVersion == 1 && !gga.empty()) {
    ok = link_.write(reinterpret_cast<const uint8_t*>(gga.data()), gga.size());
  }
  if (!ok) {
    fail(NtripResult::ConnectFailed, now, "send failed");
    return;
  }
  lastGga_ = now;
  phase_ = Phase::Reply;
  phaseStart_ = now;
  lastData_ = now;
  reply_.clear();
  chunked_ = false;
  chunks_.reset();
}

void NtripClient::handleReply(uint32_t now) {
  size_t eol = reply_.find('\n');
  if (eol == std::string::npos) {
    if (reply_.size() > 1024) fail(NtripResult::Refused, now, "reply too long");
    return;
  }
  std::string first = reply_.substr(0, eol);
  ReplyKind kind = classifyReply(first);
  std::string shown = printable(first);
  switch (kind) {
    case ReplyKind::IcyOk: {
      std::string rest = reply_.substr(eol + 1);
      reply_.clear();
      phase_ = Phase::Stream;
      phaseStart_ = now;
      result_ = NtripResult::Ok;
      skipLeadingNewlines_ = true;
      log("NTRIP: caster replied " + shown);
      deliver(reinterpret_cast<const uint8_t*>(rest.data()), rest.size(), now);
      return;
    }
    case ReplyKind::HttpOk: {
      size_t end = reply_.find("\r\n\r\n");
      size_t skip = 4;
      if (end == std::string::npos) {
        end = reply_.find("\n\n");
        skip = 2;
      }
      if (end == std::string::npos) {
        if (reply_.size() > 4096) fail(NtripResult::Refused, now, "headers too long");
        return;
      }
      std::string headers = lower(reply_.substr(0, end));
      if (headers.find("gnss/sourcetable") != std::string::npos) {
        // NTRIP v2 answers an unknown mountpoint with "200 OK" and the sourcetable.
        fail(NtripResult::NoMountpoint, now, shown + ", sourcetable");
        return;
      }
      size_t te = headers.find("transfer-encoding:");
      chunked_ = te != std::string::npos && headers.find("chunked", te) != std::string::npos;
      std::string rest = reply_.substr(end + skip);
      reply_.clear();
      phase_ = Phase::Stream;
      phaseStart_ = now;
      result_ = NtripResult::Ok;
      skipLeadingNewlines_ = false;
      log("NTRIP: caster replied " + shown + (chunked_ ? " (chunked)" : ""));
      deliver(reinterpret_cast<const uint8_t*>(rest.data()), rest.size(), now);
      return;
    }
    case ReplyKind::SourceTable:
      fail(NtripResult::NoMountpoint, now, shown);
      return;
    case ReplyKind::NotFound:
      fail(NtripResult::NoMountpoint, now, shown);
      return;
    case ReplyKind::Unauthorized:
      fail(NtripResult::Unauthorized, now, shown);
      return;
    default:
      fail(NtripResult::Refused, now, shown);
      return;
  }
}

void NtripClient::deliver(const uint8_t* data, size_t len, uint32_t now) {
  if (chunked_) {
    decoded_.clear();
    if (!chunks_.feed(data, len, decoded_)) {
      fail(NtripResult::Refused, now, "bad chunked stream");
      return;
    }
    data = reinterpret_cast<const uint8_t*>(decoded_.data());
    len = decoded_.size();
  }
  if (skipLeadingNewlines_) {
    // NTRIP v1 casters may send a blank line after "ICY 200 OK". RTCM starts
    // with 0xD3, so leading CR/LF bytes are never corrections.
    while (len && (*data == '\r' || *data == '\n')) {
      data++;
      len--;
    }
    if (len) skipLeadingNewlines_ = false;
  }
  if (len) {
    bytes_ += static_cast<uint32_t>(len);
    if (sink_) sink_(data, len);
  }
  if (chunked_ && chunks_.finished()) fail(NtripResult::Closed, now, "stream ended");
}

void NtripClient::loop(uint32_t now) {
  if (!configured_ || !networkUp_) return;
  if (phase_ == Phase::Idle) {
    if (reached(now, nextAttempt_)) attempt(now);
    return;
  }
  uint8_t buf[512];
  for (int i = 0; i < 16 && phase_ != Phase::Idle; i++) {
    int n = link_.read(buf, sizeof(buf));
    if (n == 0) break;
    if (n < 0) {
      if (phase_ == Phase::Reply) {
        // A refusal is often sent just before the caster hangs up, sometimes
        // without a line end. Judge whatever arrived.
        if (!reply_.empty() && reply_.find('\n') == std::string::npos) reply_ += '\n';
        handleReply(now);
        if (phase_ == Phase::Reply) fail(NtripResult::Closed, now, "no reply");
      } else {
        fail(NtripResult::Closed, now, "");
      }
      return;
    }
    lastData_ = now;
    if (phase_ == Phase::Reply) {
      reply_.append(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
      handleReply(now);
    } else {
      deliver(buf, static_cast<size_t>(n), now);
    }
  }
  if (phase_ == Phase::Reply && reached(now, phaseStart_ + kReplyTimeoutMs)) {
    fail(NtripResult::Timeout, now, "no reply");
    return;
  }
  if (phase_ == Phase::Stream) {
    if (reached(now, lastData_ + kDataTimeoutMs)) {
      fail(NtripResult::Timeout, now, "no data");
      return;
    }
    if (reached(now, phaseStart_ + kHealthyMs)) backoff_.reset();
    // Both versions: v2 sends the first position in the Ntrip-GGA header, then
    // plain GGA lines on the connection like v1, so moving rovers stay served.
    if (cfg_.sendGga && gga_ && reached(now, lastGga_ + kGgaEveryMs)) {
      std::string gga;
      if (gga_(gga)) link_.write(reinterpret_cast<const uint8_t*>(gga.data()), gga.size());
      lastGga_ = now;
    }
  }
}

}  // namespace pm
