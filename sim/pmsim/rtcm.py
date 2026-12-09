"""RTCM3 framing: CRC, a stream parser that counts message types, and fake frames.

An RTCM3 frame is:
    0xD3 | 6 reserved bits (0) + 10-bit length | payload (length bytes) | CRC-24Q (3 bytes)
The first 12 bits of the payload are the message type (1005, 1077 and so on).
"""

import os
import time
from collections import Counter

PREAMBLE = 0xD3
MAX_PAYLOAD = 1023


def _crc_table():
    table = []
    for i in range(256):
        crc = i << 16
        for _ in range(8):
            crc <<= 1
            if crc & 0x1000000:
                crc ^= 0x1864CFB
        table.append(crc & 0xFFFFFF)
    return table


_TABLE = _crc_table()


def crc24q(data):
    crc = 0
    for b in data:
        crc = ((crc << 8) & 0xFFFFFF) ^ _TABLE[(crc >> 16) ^ b]
    return crc


def frame(msg_type, body=b""):
    """Build one RTCM3 frame: the 12-bit message type, 4 zero bits, then body.

    Only the framing is real. The content is whatever you pass in.
    """
    if not 0 <= msg_type < 4096:
        raise ValueError("message type must fit in 12 bits")
    payload = bytes([msg_type >> 4, (msg_type & 0x0F) << 4]) + bytes(body)
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload too long for one RTCM3 frame")
    head = bytes([PREAMBLE, (len(payload) >> 8) & 0x03, len(payload) & 0xFF])
    return head + payload + crc24q(head + payload).to_bytes(3, "big")


def message_type(payload):
    return (payload[0] << 4) | (payload[1] >> 4) if len(payload) >= 2 else None


class Parser:
    """Feed it bytes in any size of chunk. It finds whole frames and counts them."""

    def __init__(self):
        self.buf = bytearray()
        self.types = Counter()
        self.frames = 0
        self.bad_crc = 0
        self.skipped = 0  # bytes thrown away hunting for a frame start
        self.bytes = 0

    def feed(self, data):
        """Returns the list of (message_type, frame_bytes) completed by this chunk."""
        self.bytes += len(data)
        self.buf += data
        out = []
        while True:
            start = self.buf.find(PREAMBLE)
            if start < 0:
                self.skipped += len(self.buf)
                self.buf.clear()
                break
            if start:
                self.skipped += start
                del self.buf[:start]
            if len(self.buf) < 3:
                break
            if self.buf[1] & 0xFC:  # reserved bits must be zero
                self.skipped += 1
                del self.buf[0]
                continue
            length = ((self.buf[1] & 0x03) << 8) | self.buf[2]
            total = 3 + length + 3
            if len(self.buf) < total:
                break
            whole = bytes(self.buf[:total])
            if crc24q(whole[:-3]) != int.from_bytes(whole[-3:], "big"):
                self.bad_crc += 1
                self.skipped += 1
                del self.buf[0]
                continue
            mt = message_type(whole[3:-3])
            self.types[mt] += 1
            self.frames += 1
            out.append((mt, whole))
            del self.buf[:total]
        return out


# Message types a typical 4-constellation base sends, with how often (seconds).
FAKE_SCHEDULE = [(1005, 10), (1077, 1), (1087, 1), (1097, 1), (1127, 1), (1230, 30)]
# Rough payload sizes in bytes, so the data rate is close to a real base (about 1.4 KB/s).
FAKE_SIZE = {1005: 19, 1077: 420, 1087: 300, 1097: 360, 1127: 330, 1230: 8}


def fake_epoch(second):
    """Fake frames for one second of a base station's output. Valid framing, random content."""
    out = b""
    for mt, every in FAKE_SCHEDULE:
        if second % every == 0:
            out += frame(mt, os.urandom(FAKE_SIZE[mt]))
    return out


class RateMeter:
    """Message types and how often each arrives, for the corrections check report."""

    def __init__(self):
        self.first = {}
        self.last = {}
        self.count = Counter()
        self.started = time.monotonic()

    def add(self, mt, now=None):
        now = time.monotonic() if now is None else now
        self.first.setdefault(mt, now)
        self.last[mt] = now
        self.count[mt] += 1

    def interval(self, mt):
        """Average seconds between messages of this type, or None if seen once."""
        n = self.count[mt]
        if n < 2:
            return None
        return (self.last[mt] - self.first[mt]) / (n - 1)
