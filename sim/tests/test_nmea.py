import random
from datetime import datetime, timezone

import pytest

from pmsim import nmea

T = datetime(2026, 12, 8, 12, 45, 1, 200000, tzinfo=timezone.utc)


def test_checksum_matches_textbook_example():
    # The standard GGA example used in NMEA references, checksum 47.
    body = "GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,"
    assert nmea.checksum(body) == "47"
    assert nmea.parse(f"${body}*47")[0] == "GPGGA"


def test_bad_checksum_is_rejected():
    with pytest.raises(nmea.ChecksumError):
        nmea.parse("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*48")


@pytest.mark.parametrize("lat,text,hemi", [
    (52.5, "5230.0000000", "N"),
    (-33.25, "3315.0000000", "S"),
    (0.0, "0000.0000000", "N"),
    (5.0 + 1e-7 / 60, "0500.0000001", "N"),
    (51.99999999999, "5200.0000000", "N"),   # rounds up into the next degree
])
def test_format_lat(lat, text, hemi):
    assert nmea.format_lat(lat) == (text, hemi)


@pytest.mark.parametrize("lon,text,hemi", [
    (-2.25, "00215.0000000", "W"),
    (151.5, "15130.0000000", "E"),
    (-0.000001, "00000.0000600", "W"),
])
def test_format_lon(lon, text, hemi):
    assert nmea.format_lon(lon) == (text, hemi)


def test_latlon_round_trip_is_sub_millimetre():
    rng = random.Random(1)
    for _ in range(1000):
        lat = rng.uniform(-89, 89)
        lon = rng.uniform(-179.9, 179.9)
        a, ns = nmea.format_lat(lat)
        b, ew = nmea.format_lon(lon)
        # 1e-7 minutes is 0.19 mm; allow half a step either way
        assert abs(nmea.parse_latlon(a, ns) - lat) < 1e-7 / 60
        assert abs(nmea.parse_latlon(b, ew) - lon) < 1e-7 / 60


def fix(**kw):
    base = dict(time=T, lat=52.0000001800, lon=-2.0000031050, alt=52.14, quality=nmea.RTK_FIXED,
                sats=28, corr_age=1.2, speed_ms=1.3, course=90.0)
    base.update(kw)
    return nmea.Fix(**base)


def test_gga_fields():
    s = nmea.gga(fix())
    assert s.endswith("\r\n")
    f = nmea.parse(s)
    assert f[0] == "GNGGA"
    assert f[1] == "124501.20"
    assert f[2:6] == ["5200.0000108", "N", "00200.0001863", "W"]
    assert f[6] == "4" and f[7] == "28"
    assert f[9] == "52.14" and f[13] == "1.2"


def test_gga_no_fix_has_empty_position():
    f = nmea.parse(nmea.gga(fix(quality=nmea.NO_FIX)))
    assert f[2:6] == ["", "", "", ""] and f[6] == "0"


@pytest.mark.parametrize("q,mode", [(4, "R"), (5, "F"), (1, "A"), (2, "D")])
def test_rmc_mode_letter(q, mode):
    f = nmea.parse(nmea.rmc(fix(quality=q)))
    assert f[0] == "GNRMC" and f[2] == "A" and f[12] == mode
    assert f[9] == "081226"
    assert abs(float(f[7]) - 1.3 * nmea.KNOTS_PER_MS) < 0.01


def test_rmc_no_fix_is_void():
    f = nmea.parse(nmea.rmc(fix(quality=nmea.NO_FIX)))
    assert f[2] == "V" and f[12] == "N"


def test_gst_parses():
    f = nmea.parse(nmea.gst(fix(sd_lat=0.012, sd_lon=0.010)))
    assert f[0] == "GNGST" and f[6] == "0.012" and f[7] == "0.010"


def test_line_splitter_joins_any_chunking():
    text = (nmea.gga(fix()) + nmea.rmc(fix()) + nmea.gst(fix())) * 5
    rng = random.Random(2)
    for size in (1, 7, 20, 61, 244, 1000):
        sp, out, i = nmea.LineSplitter(), [], 0
        while i < len(text):
            n = rng.randint(1, size)
            out += sp.feed(text[i:i + n])
            i += n
        assert len(out) == 15
        assert all(nmea.parse(x) for x in out)


def test_examples_in_protocol_doc_have_real_checksums():
    from pathlib import Path
    doc = Path(__file__).resolve().parents[2] / "docs" / "ble-protocol.md"
    examples = [ln.strip() for ln in doc.read_text(encoding="utf-8").splitlines() if ln.startswith("$GN")]
    assert len(examples) == 3
    for ln in examples:
        nmea.parse(ln)
