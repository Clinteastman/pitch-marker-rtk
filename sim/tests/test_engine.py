import math

from pmsim import nmea, paths, rtcm
from pmsim.engine import Rover
from pmsim.geo import Origin

O = Origin(52.0, -2.0, 50)


def positions(rover, seconds, dt=0.1, now0=1000.0):
    out = []
    for i in range(int(seconds / dt)):
        t = i * dt
        text, status = rover.step(t, now=now0 + t)
        out.append((t, text, status))
    return out


def gga_of(text):
    line = [ln for ln in text.splitlines() if "GGA" in ln][0]
    return nmea.parse(line)


def test_fixed_mode_stays_within_a_few_cm_of_the_path():
    p = paths.rectangle()
    r = Rover(p, origin=O, mode="fixed", seed=1)
    worst = 0
    for t, text, status in positions(r, 120):
        f = gga_of(text)
        assert f[6] == "4" and status.fix == 4
        lat, lon = nmea.parse_latlon(f[2], f[3]), nmea.parse_latlon(f[4], f[5])
        e, n = O.to_local(lat, lon)
        x, y, _ = p.at(1.3 * t)
        worst = max(worst, math.hypot(e - x, n - y))
    assert 0.003 < worst < 0.06   # noisy, but only by a few cm


def test_every_sentence_is_valid():
    r = Rover(paths.pitch(), origin=O, mode="lose-fix", seed=2)
    for _, text, _ in positions(r, 45):
        lines = [ln for ln in text.split("\r\n") if ln]
        assert [nmea.parse(ln)[0] for ln in lines] == ["GNGGA", "GNRMC", "GNGST"]


def test_lose_fix_cycle():
    r = Rover(paths.line(), origin=O, mode="lose-fix", seed=3)
    q = {t: r.quality_at(t, 0) for t in (1, 24, 26, 32, 34, 37, 39, 41)}
    assert q == {1: 4, 24: 4, 26: 5, 32: 5, 34: 1, 37: 1, 39: 0, 41: 4}


def test_float_mode_is_decimetres_off():
    p = paths.line()
    r = Rover(p, origin=O, mode="float", seed=4)
    errs = []
    for t, text, _ in positions(r, 60):
        f = gga_of(text)
        assert f[6] == "5"
        e, n = O.to_local(nmea.parse_latlon(f[2], f[3]), nmea.parse_latlon(f[4], f[5]))
        x, y, _ = p.at(1.3 * t)
        errs.append(math.hypot(e - x, n - y))
    assert max(errs) > 0.1


def test_dropouts_go_quiet_for_a_moment():
    r = Rover(paths.line(), origin=O, mode="dropouts", seed=5)
    quiet = [t for t, text, _ in positions(r, 30) if text is None]
    assert quiet and all(t % 15 >= 13.5 for t in quiet)
    assert 20 <= len(quiet) <= 32   # about 1.5 s in every 15 s


def test_realistic_mode_needs_corrections():
    r = Rover(paths.line(), origin=O, mode="realistic", seed=6)
    assert r.quality_at(0, 100.0) == nmea.GPS          # nothing yet
    for s in range(12):                                # 12 s of corrections
        r.receive_rtcm(rtcm.fake_epoch(s), now=100.0 + s)
    assert r.quality_at(0, 104.0) == nmea.RTK_FLOAT   # still converging
    assert r.quality_at(0, 111.5) == nmea.RTK_FIXED
    assert r.quality_at(0, 118.0) == nmea.RTK_FLOAT   # corrections stopped 7 s ago
    assert r.quality_at(0, 125.0) == nmea.GPS          # and now 14 s ago
    assert r.parser.frames > 12 and r.parser.bad_crc == 0


def test_status_reports_corrections(tmp_path):
    log = tmp_path / "rtcm.bin"
    r = Rover(paths.line(), origin=O, mode="realistic", rtcm_log=log, mtu=185)
    data = rtcm.fake_epoch(0)
    r.receive_rtcm(data, now=50.0)
    _, status = r.step(0.0, now=50.5)
    assert status.rtcm_bytes == len(data) and status.flags & 1 and status.mtu == 185
    assert abs(status.corr_age - 0.5) < 1e-9
    r.close()
    assert log.read_bytes() == data


def test_realistic_mode_ignores_empty_and_corrupt_writes():
    r = Rover(paths.line(), origin=O, mode="realistic", seed=8)
    bad = bytearray(rtcm.frame(1077, bytes(100)))
    bad[20] ^= 0xFF
    for s in range(12):
        r.receive_rtcm(b"", now=200.0 + s)
        r.receive_rtcm(bytes(bad), now=200.0 + s)
    assert r.quality_at(0, 212.0) == nmea.GPS
    assert r.corr_age(212.0) is None
    assert r.parser.frames == 0 and r.parser.bytes == 12 * len(bad)
