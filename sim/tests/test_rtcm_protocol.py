import os
import random

import pytest

from pmsim import protocol, rtcm


def test_crc24q_check_value():
    # Standard check value for CRC-24Q (CRC-24/LTE-A) over "123456789"
    assert rtcm.crc24q(b"123456789") == 0xCDE703


def test_frame_layout():
    f = rtcm.frame(1005, bytes(17))
    assert f[0] == 0xD3
    assert ((f[1] & 3) << 8 | f[2]) == 19
    assert rtcm.message_type(f[3:-3]) == 1005
    assert len(f) == 3 + 19 + 3


def test_parser_handles_any_chunking_and_garbage():
    frames = [rtcm.frame(mt, os.urandom(n)) for mt, n in [(1005, 19), (1077, 400), (1230, 8), (1127, 330)]]
    stream = b"\x00garbage\xd3\xff" + b"".join(frames) + b"\x01\x02"
    rng = random.Random(3)
    for size in (1, 20, 244, 4096):
        p, i, got = rtcm.Parser(), 0, []
        while i < len(stream):
            n = rng.randint(1, size)
            got += [mt for mt, _ in p.feed(stream[i:i + n])]
            i += n
        assert got == [1005, 1077, 1230, 1127]
        assert p.bad_crc == 0 or p.frames == 4


def test_parser_rejects_bad_crc():
    f = bytearray(rtcm.frame(1077, os.urandom(50)))
    f[10] ^= 0xFF
    p = rtcm.Parser()
    assert p.feed(bytes(f)) == []
    assert p.bad_crc == 1


def test_fake_feed_rate_is_like_a_real_base():
    total = sum(len(rtcm.fake_epoch(s)) for s in range(60))
    assert 1000 < total / 60 < 2000   # bytes per second
    p = rtcm.Parser()
    p.feed(b"".join(rtcm.fake_epoch(s) for s in range(30)))
    assert p.types[1077] == 30 and p.types[1005] == 3 and p.bad_crc == 0


def test_status_round_trip():
    s = protocol.Status(fix=4, sats=28, flags=3, corr_age=1.2, rtcm_bytes=123456, mtu=247, battery_mv=3900)
    b = s.pack()
    assert len(b) == protocol.STATUS_SIZE == 14
    assert b[0] == 1 and b[1] == 4
    back = protocol.Status.unpack(b)
    assert back == s


def test_status_no_corrections_yet():
    b = protocol.Status(fix=1).pack()
    assert b[4:6] == b"\xff\xff"
    assert protocol.Status.unpack(b).corr_age is None


def test_chunks_fit_mtu():
    data = os.urandom(1000)
    parts = protocol.chunks(data, 23)
    assert all(len(p) <= 20 for p in parts) and b"".join(parts) == data
    assert protocol.chunks(data, 0) == [data]
    assert protocol.chunks(b"", 23) == []
    with pytest.raises(ValueError):
        protocol.chunks(data, 3)
