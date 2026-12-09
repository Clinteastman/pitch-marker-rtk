// RTCM3 framing and CRC-24Q, NMEA framing and GGA, notification chunking, Status.
#include <cstring>

#include "chunker.h"
#include "helpers.h"
#include "nmea.h"
#include "rtcm.h"
#include "status.h"
#include "test.h"

using namespace pm;

TEST(crc24q_check_value) {
  const char* s = "123456789";
  CHECK_EQ(crc24q(reinterpret_cast<const uint8_t*>(s), 9), 0xCDE703u);  // the CRC-24Q check value
}

TEST(rtcm_whole_frames_any_chunking) {
  std::vector<uint8_t> stream;
  for (int i = 0; i < 20; i++) {
    auto f = rtcmFrame(1077 + (i % 3) * 10, pattern(50 + i * 17, static_cast<uint8_t>(i)));
    stream.insert(stream.end(), f.begin(), f.end());
  }
  for (size_t step : {1u, 2u, 7u, 182u, 514u, 5000u}) {
    RtcmCounter c;
    size_t got = 0;
    for (size_t i = 0; i < stream.size(); i += step) {
      size_t n = std::min(step, stream.size() - i);
      got += c.feed(stream.data() + i, n);
    }
    CHECK_EQ(got, 20u);
    CHECK_EQ(c.frames(), 20u);
    CHECK_EQ(c.badCrc(), 0u);
    CHECK_EQ(c.skipped(), 0u);
    CHECK_EQ(c.bytes(), static_cast<uint32_t>(stream.size()));
  }
}

TEST(rtcm_max_length_frame) {
  auto f = rtcmFrame(1127, pattern(1021, 9));  // 2 type bytes + 1021 = 1023 payload
  CHECK_EQ(f.size(), 1029u);
  RtcmCounter c;
  CHECK_EQ(c.feed(f.data(), f.size()), 1u);
  CHECK_EQ(c.lastType(), 1127);
}

TEST(rtcm_bad_crc_then_resync) {
  auto a = rtcmFrame(1005, pattern(19, 1));
  auto b = rtcmFrame(1077, pattern(300, 2));
  a[10] ^= 0x55;  // corrupt the first frame
  std::vector<uint8_t> s = {0x00, 0x41, 0x42};  // stray bytes
  s.insert(s.end(), a.begin(), a.end());
  s.insert(s.end(), b.begin(), b.end());
  RtcmCounter c;
  c.feed(s.data(), s.size());
  CHECK_EQ(c.frames(), 1u);
  CHECK_EQ(c.badCrc(), 1u);
  CHECK(c.skipped() >= 3u);
  CHECK_EQ(c.lastType(), 1077);
}

TEST(nmea_checksum) {
  CHECK(nmeaChecksumOk(kGgaFixed.data(), kGgaFixed.size()));
  std::string bad = kGgaFixed;
  bad[10] = '9';
  CHECK(!nmeaChecksumOk(bad.data(), bad.size()));
  CHECK(!nmeaChecksumOk("$GNGGA,1", 8));
  CHECK(nmeaIs(kRmc.data(), kRmc.size(), "RMC"));
  CHECK(!nmeaIs(kRmc.data(), kRmc.size(), "GGA"));
}

TEST(nmea_gga_fields) {
  GgaInfo g;
  CHECK(parseGga(kGgaFixed.data(), kGgaFixed.size(), g));
  CHECK_EQ(g.quality, 4);
  CHECK_EQ(g.sats, 28);
  CHECK_EQ(g.ageTenths, 12);
  CHECK(g.hasPosition);
  CHECK(parseGga(kGgaNoFix.data(), kGgaNoFix.size(), g));
  CHECK_EQ(g.quality, 0);
  CHECK_EQ(g.ageTenths, 0xFFFF);
  CHECK(!g.hasPosition);
  CHECK(!parseGga(kRmc.data(), kRmc.size(), g));
}

TEST(nmea_framer_lines_and_junk) {
  std::string in = std::string("\x00\xD3\x01junk", 7) + kGgaFixed + kRmc;
  in += "$GNGSA,cut off line";      // no end, then a new sentence starts
  in += kGst.substr(0, kGst.size() - 2) + "\n";  // LF only: framer adds CR
  in += "$GNGGA,bin\x01ary*00\r\n";  // control byte: dropped
  in += "$" + std::string(400, 'A') + "\r\n";  // too long: dropped
  in += kGgaNoFix;
  NmeaFramer f;
  std::vector<std::string> lines;
  for (unsigned char c : in) {
    if (f.push(c)) lines.emplace_back(f.line(), f.length());
  }
  CHECK_EQ(lines.size(), 4u);
  if (lines.size() == 4) {
    CHECK_STR(lines[0], kGgaFixed);
    CHECK_STR(lines[1], kRmc);
    CHECK_STR(lines[2], kGst);
    CHECK_STR(lines[3], kGgaNoFix);
  }
  CHECK(f.dropped() >= 3u);
}

TEST(chunk_payload_sizes) {
  CHECK_EQ(notifyPayload(0), 20u);
  CHECK_EQ(notifyPayload(23), 20u);
  CHECK_EQ(notifyPayload(185), 182u);
  CHECK_EQ(notifyPayload(247), 244u);
  CHECK_EQ(notifyPayload(517), 514u);
  CHECK_EQ(notifyPayload(1000), 514u);
}

TEST(chunker_reassembles_exactly) {
  std::string all;
  Chunker c;
  for (int epoch = 0; epoch < 10; epoch++) {
    for (const std::string* s : {&kGgaFixed, &kRmc, &kGst}) {
      CHECK(c.push(s->data(), s->size()));
      all += *s;
    }
  }
  for (uint16_t mtu : {23, 185, 517}) {
    Chunker k;
    k.push(all.data(), all.size());
    std::string out;
    uint8_t buf[600];
    size_t max = notifyPayload(mtu);
    while (k.pending()) {
      size_t n = k.take(buf, max);
      CHECK(n > 0 && n <= max);
      out.append(reinterpret_cast<char*>(buf), n);
    }
    CHECK(out == all);
  }
}

TEST(chunker_overflow_drops_whole_lines) {
  Chunker c;
  size_t pushed = 0;
  while (c.push(kGgaFixed.data(), kGgaFixed.size())) pushed++;
  CHECK_EQ(c.droppedLines(), 1u);
  CHECK_EQ(c.pending(), pushed * kGgaFixed.size());
  uint8_t buf[600];
  std::string first;
  first.append(reinterpret_cast<char*>(buf), c.take(buf, kGgaFixed.size()));
  CHECK_STR(first, kGgaFixed);
}

TEST(chunker_peek_then_drop) {
  Chunker c;
  c.push(kGgaFixed.data(), kGgaFixed.size());
  uint8_t a[30], b[30];
  size_t n = c.peek(a, 20);
  CHECK_EQ(n, 20u);
  CHECK_EQ(c.pending(), kGgaFixed.size());  // a failed send loses nothing
  CHECK_EQ(c.peek(b, 20), 20u);
  CHECK(memcmp(a, b, 20) == 0);
  c.drop(20);
  CHECK_EQ(c.pending(), kGgaFixed.size() - 20);
  CHECK_EQ(c.take(b, 30), 30u);
  CHECK(memcmp(b, kGgaFixed.data() + 20, 30) == 0);
}

TEST(status_v2_layout) {
  StatusRecord s;
  s.fix = 4;
  s.sats = 28;
  s.flags = kFlagRtcmRecent | kFlagUartAlive | kFlagRtcmFromWifi;
  s.corrAgeTenths = 12;
  s.rtcmBytes = 0x01020304;
  s.mtu = 517;
  s.batteryMv = 0;
  s.wifi = WifiState::Connected;
  s.ntrip = NtripState::Streaming;
  s.ntripResult = NtripResult::Ok;
  s.ntripVersion = 1;
  s.ntripConnects = 3;
  uint8_t b[kStatusSize];
  packStatus(s, b);
  const uint8_t want[20] = {2, 4, 28, 7, 12, 0, 4, 3, 2, 1, 0x05, 0x02, 0, 0, 2, 3, 1, 1, 3, 0};
  CHECK(memcmp(b, want, 20) == 0);
  StatusRecord r;
  uint8_t v = 0;
  CHECK(unpackStatus(b, sizeof(b), r, &v));
  CHECK_EQ(v, 2);
  CHECK_EQ(r.rtcmBytes, 0x01020304u);
  CHECK(r.ntrip == NtripState::Streaming);
  CHECK_EQ(r.ntripConnects, 3);
}

TEST(status_reads_v1_record) {
  const uint8_t v1[14] = {1, 5, 20, 2, 0xFF, 0xFF, 10, 0, 0, 0, 185, 0, 0, 0};
  StatusRecord r;
  uint8_t v = 0;
  CHECK(unpackStatus(v1, 14, r, &v));
  CHECK_EQ(v, 1);
  CHECK_EQ(r.fix, 5);
  CHECK_EQ(r.corrAgeTenths, 0xFFFF);
  CHECK_EQ(r.mtu, 185);
  CHECK(r.wifi == WifiState::NotSet);
  CHECK(!unpackStatus(v1, 13, r));
}
